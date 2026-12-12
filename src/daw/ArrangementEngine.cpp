#include "ArrangementEngine.h"

#include <chrono>

#include <algorithm>
#include <cmath>

namespace daw
{
namespace
{
constexpr float pi = 3.14159265358979f;

float fadeGain(const ArrangementEngine::ClipRender& clip, juce::int64 local) noexcept
{
    // Every edge gets at least a short declick ramp, so cuts never pop.
    const auto declick = std::min<juce::int64>(64, clip.length / 4);
    const auto in = std::max(clip.fadeIn, declick);
    const auto out = std::max(clip.fadeOut, declick);
    float gain = 1.0f;
    if (local < in && in > 0)
        gain *= std::sin(0.5f * pi * static_cast<float>(local + 1) / static_cast<float>(in + 1));
    if (const auto remaining = clip.length - local; remaining <= out && out > 0)
        gain *= std::sin(0.5f * pi * static_cast<float>(remaining) / static_cast<float>(out + 1));
    return gain;
}

// Adds [position, position + length) of a clip into left/right (indices relative to position).
void renderClip(const ArrangementEngine::ClipRender& clip, juce::int64 position, int length, float* left, float* right) noexcept
{
    const auto from = std::max(position, clip.start);
    const auto to = std::min(position + length, clip.start + clip.length);
    if (from >= to || clip.original == nullptr)
        return;

    const auto* source = clip.stretched != nullptr ? clip.stretched : clip.original;
    const auto* sourceLeft = source->samples.getReadPointer(0);
    const auto* sourceRight = source->samples.getReadPointer(source->numChannels() > 1 ? 1 : 0);
    const auto sourceLength = source->length();

    for (auto t = from; t < to; ++t)
    {
        const auto local = t - clip.start;
        const auto gain = clip.gain * fadeGain(clip, local);
        float l = 0.0f, r = 0.0f;
        if (clip.stretched != nullptr || std::abs(clip.ratio - 1.0) < 1.0e-9)
        {
            const auto base = clip.stretched != nullptr ? std::llround(clip.offset * clip.ratio) : std::llround(clip.offset);
            const auto index = base + local;
            if (index < 0 || index >= sourceLength)
                continue;
            l = sourceLeft[index];
            r = sourceRight[index];
        }
        else
        {
            // Rubber Band render still pending: varispeed preview.
            const auto read = clip.offset + static_cast<double>(local) / clip.ratio;
            const auto index = static_cast<juce::int64>(read);
            if (index < 0 || index + 1 >= sourceLength)
                continue;
            const auto fraction = static_cast<float>(read - static_cast<double>(index));
            l = sourceLeft[index] + fraction * (sourceLeft[index + 1] - sourceLeft[index]);
            r = sourceRight[index] + fraction * (sourceRight[index + 1] - sourceRight[index]);
        }
        left[t - position] += l * gain;
        right[t - position] += r * gain;
    }
}

void renderTrackClips(const ArrangementEngine::TrackRender& track, juce::int64 position, int length, float* left, float* right) noexcept
{
    const auto first = std::lower_bound(track.clips.begin(), track.clips.end(), position,
        [](const ArrangementEngine::ClipRender& clip, juce::int64 value) { return clip.start + clip.length <= value; });
    for (auto clip = first; clip != track.clips.end() && clip->start < position + length; ++clip)
        renderClip(*clip, position, length, left, right);
}

std::pair<float, float> balanceGains(const TrackMixer& mixer) noexcept
{
    if (mixer.muted.load(std::memory_order_relaxed))
        return { 0.0f, 0.0f };
    const auto gain = juce::Decibels::decibelsToGain(mixer.volumeDb.load(std::memory_order_relaxed), -60.0f);
    const auto pan = juce::jlimit(-1.0f, 1.0f, mixer.pan.load(std::memory_order_relaxed));
    return { gain * std::min(1.0f, 1.0f - pan), gain * std::min(1.0f, 1.0f + pan) };
}

// Note-ons and note-offs of a MIDI clip inside [position, position + length).
// A note cut by the clip end stops there; one starting before the clip (cut
// off by trimming its start) is left out.
int collectMidiEvents(const ArrangementEngine::ClipRender& clip, double samplesPerBeat, juce::int64 position, int length,
                      DrumEvent* out, int maxEvents) noexcept
{
    int count = 0;
    const auto origin = static_cast<double>(clip.start) - clip.offset; // timeline position of beat 0
    const auto clipEnd = clip.start + clip.length;
    const auto blockEnd = position + length;
    const auto add = [&](juce::int64 at, int note, int velocity)
    {
        if (at >= position && at < blockEnd && count < maxEvents)
            out[count++] = { static_cast<int>(at - position), static_cast<juce::uint8>(note), static_cast<juce::uint8>(velocity) };
    };
    for (const auto& note : *clip.notes)
    {
        const auto on = static_cast<juce::int64>(std::llround(origin + note.start * samplesPerBeat));
        if (on >= blockEnd || on >= clipEnd)
            break; // sorted by start
        if (on < clip.start)
            continue;
        const auto off = std::min(clipEnd, static_cast<juce::int64>(std::llround(origin + note.end() * samplesPerBeat)));
        if (off < position)
            continue;
        add(on, note.pitch, note.velocity);
        add(std::max(off, on + 1), note.pitch, 0);
    }
    return count;
}

int collectTrackEvents(const ArrangementEngine::TrackRender& track, double samplesPerStep, juce::int64 position, int length,
                       DrumEvent* out, int maxEvents) noexcept
{
    int count = 0;
    for (const auto& clip : track.clips)
        if (clip.notes != nullptr && clip.start < position + length && clip.start + clip.length > position)
            count += collectMidiEvents(clip, samplesPerStep * 4.0, position, length, out + count, maxEvents - count);
    if (track.patterns == nullptr)
        return count;
    for (const auto& clip : track.clips)
        if (clip.pattern >= 0 && clip.pattern < static_cast<int>(track.patterns->size())
            && clip.start < position + length && clip.start + clip.length > position)
            count += collectPatternEvents((*track.patterns)[static_cast<size_t>(clip.pattern)], samplesPerStep, clip.start, clip.start + clip.length,
                                          clip.offset, position, length, out + count, maxEvents - count, track.humanise);
    return count;
}

bool anySolo(const ArrangementEngine::Snapshot& snapshot) noexcept
{
    for (const auto& track : snapshot.tracks)
        if (track.mixer->soloed.load(std::memory_order_relaxed))
            return true;
    return false;
}

// Return tracks are solo-safe: soloing a guitar keeps its reverb audible.
bool silencedBySolo(const ArrangementEngine::TrackRender& track, bool solo) noexcept
{
    return solo && track.returnSlot < 0 && ! track.mixer->soloed.load(std::memory_order_relaxed);
}

// Adds left/right, scaled by a send gain ramping from -> to, into a return bus.
void addToReturn(const float* left, const float* right, float* busLeft, float* busRight, int length, float from, float to) noexcept
{
    if (from == 0.0f && to == 0.0f)
        return;
    for (int sample = 0; sample < length; ++sample)
    {
        const auto gain = from + (to - from) * static_cast<float>(sample + 1) / static_cast<float>(length);
        busLeft[sample] += left[sample] * gain;
        busRight[sample] += right[sample] * gain;
    }
}

// Runs a chain over a stereo buffer in pieces no longer than its prepared block size.
void runChain(TrackProcessor& processor, float* left, float* right, float* mono, int length, int block) noexcept
{
    for (int done = 0; done < length;)
    {
        const auto count = std::min(block, length - done);
        processor.processStereo(left + done, right + done, mono, count);
        done += count;
    }
}
} // namespace

ArrangementEngine::ArrangementEngine()
{
    diskThread.startThread();
}

ArrangementEngine::~ArrangementEngine()
{
    stopRecording();
    diskThread.stopThread(2000);
}

std::shared_ptr<const ArrangementEngine::Snapshot> ArrangementEngine::buildSnapshot(const ArrangementState& state, const std::set<juce::Uuid>* detachedFx,
                                                                                    ArmedTracks armed)
{
    auto snapshot = std::make_shared<Snapshot>();
    snapshot->tracks.reserve(state.tracks.size());
    for (const auto& track : state.tracks)
    {
        TrackRender render;
        render.id = track.id;
        render.mixer = track.mixer.get();
        render.fx = track.fx.get();
        render.returnSlot = track.returnSlot;
        if (track.isReturn() && snapshot->returnTracks[static_cast<size_t>(track.returnSlot)] < 0)
            snapshot->returnTracks[static_cast<size_t>(track.returnSlot)] = static_cast<int>(snapshot->tracks.size());
        snapshot->retainedFx.push_back(track.fx);
        snapshot->retainedMixers.push_back(track.mixer);

        // A frozen track plays its render: no chain, no instrument, no recording.
        // Armed, it is played live where that is needed: to record on it, to listen
        // to its input through the chain, to play its instrument on the keyboards.
        const auto live = track.armed && (armed == ArmedTracks::liveRecording
                                          || (armed == ArmedTracks::liveInput && (track.midi || (track.inputChannel >= 0 && track.monitorInput))));
        if (! track.isReturn() && track.isFrozen(state) && ! live)
        {
            render.frozen = true;
            // Kept, so a change of the device prepares the resting chain and instrument too.
            if (track.fx->processor != nullptr)
            {
                snapshot->retainedProcessors.push_back(track.fx->processor);
                if (detachedFx != nullptr && detachedFx->count(track.id) > 0)
                    snapshot->detachedProcessors.push_back(track.fx->processor.get());
            }
            if (track.hasInstrument() && track.instrument->instrument != nullptr)
                snapshot->retainedInstruments.push_back(track.instrument->instrument);
            if (const auto& data = track.frozen->data; data != nullptr && data->length() > 0)
            {
                ClipRender c;
                c.length = data->length();
                c.original = data.get();
                snapshot->retainedAudio.push_back(data);
                render.clips.push_back(c);
            }
            snapshot->tracks.push_back(std::move(render));
            continue;
        }

        const auto detached = detachedFx != nullptr && detachedFx->count(track.id) > 0;
        render.processor = detached ? nullptr : track.fx->processor.get();
        if (track.fx->processor != nullptr)
        {
            snapshot->retainedProcessors.push_back(track.fx->processor);
            if (detached)
                snapshot->detachedProcessors.push_back(track.fx->processor.get());
        }
        if (track.hasInstrument())
        {
            render.drums = true;
            render.midi = track.midi;
            if (track.drums)
            {
                auto patterns = std::make_shared<const std::vector<DrumPattern>>(track.patterns);
                render.patterns = patterns.get();
                render.humanise = track.humanise;
                snapshot->retainedPatterns.push_back(std::move(patterns));
            }
            if (track.instrument->instrument != nullptr)
            {
                render.instrument = track.instrument->instrument.get();
                snapshot->retainedInstruments.push_back(track.instrument->instrument);
            }
        }
        render.armed = track.armed && ! track.isReturn();
        render.monitorInput = track.monitorInput;
        render.inputChannel = track.inputChannel;
        // A recording rests on what was recorded; thawed, its dry original plays through the chain.
        const auto originals = state.usesOriginals(track);
        render.printed = track.printsCarryChain();
        for (const auto& clip : track.clips)
        {
            if (track.isReturn())
                break;
            if (clip.isMidi() && clip.length > 0)
            {
                ClipRender c;
                c.start = clip.start;
                c.length = clip.length;
                c.offset = clip.offset;
                c.notes = clip.notes.get();
                snapshot->retainedNotes.push_back(clip.notes);
                render.clips.push_back(c);
                continue;
            }
            if (clip.isPattern() && clip.length > 0)
            {
                ClipRender c;
                c.start = clip.start;
                c.length = clip.length;
                c.offset = clip.offset;
                c.pattern = clip.pattern;
                render.clips.push_back(c);
                continue;
            }
            const auto dry = originals && clip.hasOriginal();
            const auto& source = dry ? clip.dry : clip.source;
            if (source == nullptr || clip.length <= 0)
                continue;
            ClipRender c;
            c.start = clip.start;
            c.length = clip.length;
            c.fadeIn = clip.fadeIn;
            c.fadeOut = clip.fadeOut;
            c.offset = clip.offset;
            c.ratio = clip.stretchRatio;
            c.original = source.get();
            const auto& stretched = dry ? clip.dryStretched : clip.stretched;
            c.stretched = clip.needsStretch() && (dry ? clip.hasCurrentDryRender() : clip.hasCurrentRender()) ? stretched.get() : nullptr;
            c.gain = juce::Decibels::decibelsToGain(clip.gainDb, -96.0f);
            snapshot->retainedAudio.push_back(source);
            if (c.stretched != nullptr)
                snapshot->retainedAudio.push_back(stretched);
            render.clips.push_back(c);
        }
        snapshot->tracks.push_back(std::move(render));
    }
    snapshot->samplesPerStep = state.sampleRate * 60.0 / state.bpm / 4.0;
    for (const auto& track : snapshot->tracks)
        snapshot->keyboardTaken = snapshot->keyboardTaken || (track.midi && track.armed);
    // A frozen track would feed its processed render; re-amping needs the dry clips.
    if (const auto* source = state.reampTrack())
        if (const auto index = state.trackIndex(source->id); index >= 0 && ! snapshot->tracks[static_cast<size_t>(index)].frozen)
            snapshot->reampTrack = index;
    return snapshot;
}

void ArrangementEngine::publish(std::shared_ptr<const Snapshot> snapshot)
{
    if (owned != nullptr)
        retired.push_back(owned);
    owned = std::move(snapshot);
    live.store(owned.get());
    releaseRetiredSnapshots();
}

void ArrangementEngine::releaseRetiredSnapshots()
{
    // A callback that started after the store above sees the new snapshot;
    // with none in flight, no callback can still hold a retired pointer.
    if (! retired.empty() && callbacksInFlight.load() == 0)
        retired.clear();
}

void ArrangementEngine::waitForAudioCallbacks() const
{
    // A callback that starts after a publish sees the new snapshot; once none
    // is in flight, nothing can still be using a chain left out of it.
    for (int spin = 0; callbacksInFlight.load() != 0 && spin < 500; ++spin)
        juce::Thread::sleep(1);
}

void ArrangementEngine::setPosition(juce::int64 value) noexcept
{
    playhead.store(value);
    pendingLocate.store(value);
}

void ArrangementEngine::setLoop(bool enabled, juce::int64 start, juce::int64 end) noexcept
{
    loopStart.store(start);
    loopEnd.store(end);
    loopEnabled.store(enabled && end > start);
}

void ArrangementEngine::setPatternAudition(int trackIndex, int patternIndex) noexcept
{
    auditionPatternIndex.store(std::max(0, patternIndex));
    auditionTrackIndex.store(trackIndex);
    auditionGeneration.fetch_add(1);
    if (trackIndex < 0)
        auditionStepNow.store(-1);
}

void ArrangementEngine::setTempo(double newBpm, int newBeatsPerBar, int newBeatUnit) noexcept
{
    bpm.store(juce::jlimit(20.0, 300.0, newBpm));
    beatsPerBar.store(std::max(1, newBeatsPerBar));
    beatUnit.store(std::max(1, newBeatUnit));
}

juce::Result ArrangementEngine::startRecording(const std::vector<RecordTarget>& targets, double rate, juce::int64 punch)
{
    if (recording.load() || slotCount.load() != 0)
        return juce::Result::fail(juce::String(juce::CharPointer_UTF8("Aufnahme l\xc3\xa4uft bereits.")));
    if (targets.size() > slots.size() || rate <= 0.0) // no targets: only MIDI tracks record
        return juce::Result::fail(juce::String(juce::CharPointer_UTF8("Keine g\xc3\xbcltige Aufnahmespur.")));

    juce::WavAudioFormat wav;
    for (size_t index = 0; index < targets.size(); ++index)
    {
        const auto& target = targets[index];
        target.file.getParentDirectory().createDirectory();
        std::unique_ptr<juce::OutputStream> stream(target.file.createOutputStream());
        const auto options = juce::AudioFormatWriterOptions {}
            .withSampleRate(rate)
            .withNumChannels(juce::jlimit(1, 2, target.channels))
            .withBitsPerSample(24);
        auto writer = stream != nullptr ? wav.createWriterFor(stream, options) : nullptr;
        if (writer == nullptr)
        {
            for (size_t created = 0; created < index; ++created)
                slots[created].owner.reset();
            return juce::Result::fail("Aufnahmedatei kann nicht angelegt werden: " + target.file.getFullPathName());
        }
        auto& slot = slots[index];
        slot.owner = std::make_unique<juce::AudioFormatWriter::ThreadedWriter>(writer.release(), diskThread, 1 << 17);
        slot.target = target;
        slot.written.store(0);
        slot.overflowed.store(false);
        slot.writer.store(slot.owner.get());
    }
    slotCount.store(static_cast<int>(targets.size()));
    recordedMidiCount.store(0);
    punchIn.store(punch);
    punchedIn.store(false);
    recording.store(true);
    return juce::Result::ok();
}

std::vector<ArrangementEngine::Take> ArrangementEngine::stopRecording()
{
    const auto count = slotCount.load();
    recording.store(false);
    for (int index = 0; index < count; ++index)
        slots[static_cast<size_t>(index)].writer.store(nullptr);
    // Wait until no callback can still write into a writer we are about to close.
    for (int spin = 0; callbacksInFlight.load() != 0 && spin < 2000; ++spin)
        juce::Thread::sleep(1);

    std::vector<Take> takes;
    const auto start = punchIn.load();
    for (int index = 0; index < count; ++index)
    {
        auto& slot = slots[static_cast<size_t>(index)];
        slot.owner.reset(); // drains the FIFO and finalises the WAV header
        if (start != punchAtNextBlock && slot.written.load() > 0)
            takes.push_back({ slot.target, start, slot.written.load(), slot.overflowed.load() });
    }
    slotCount.store(0);
    return takes;
}

void ArrangementEngine::prepare(double rate, int maximumBlockSize)
{
    maximumBlock = std::max(1, maximumBlockSize);
    trackBuffer.setSize(2, maximumBlock, false, true, false);
    mixBuffer.setSize(2, maximumBlock, false, true, false);
    monoBuffer.setSize(1, maximumBlock, false, true, false);
    instrumentBuffer.setSize(2, maximumBlock, false, true, false);
    returnBuffer.setSize(2 * maximumReturns, maximumBlock, false, true, false);
    reampBuffer.setSize(2, maximumBlock, false, true, false);
    silence.assign(static_cast<size_t>(maximumBlock), 0.0f);
    // The device is stopped here, so the published chains can be re-prepared.
    // A chain in offline use belongs to the render thread until it is
    // reattached; reattachFx() prepares it for the device format then.
    if (owned != nullptr)
    {
        const auto& detached = owned->detachedProcessors;
        for (const auto& processor : owned->retainedProcessors)
            if (std::find(detached.begin(), detached.end(), processor.get()) == detached.end())
                processor->prepare(rate, maximumBlock);
        for (const auto& instrument : owned->retainedInstruments)
            instrument->prepare(rate, maximumBlock);
    }
    currentMaster = juce::Decibels::decibelsToGain(masterDb.load(), -60.0f);
    sampleRate.store(rate);
}

bool ArrangementEngine::takesKeyboard() noexcept
{
    // Counted like process(): publish() frees a retired snapshot only while no
    // callback is in flight, so the pointer must be loaded inside the count.
    callbacksInFlight.fetch_add(1);
    const auto* snapshot = live.load();
    const auto taken = snapshot != nullptr && snapshot->keyboardTaken;
    callbacksInFlight.fetch_sub(1);
    return taken;
}

int ArrangementEngine::keyboardEvents(int inputOffset, int length, DrumEvent* out, int maxEvents) const noexcept
{
    int count = 0;
    if (keyboardInput == nullptr)
        return 0;
    for (const auto metadata : *keyboardInput)
    {
        const auto at = metadata.samplePosition - inputOffset;
        if (at < 0 || at >= length || count >= maxEvents)
            continue;
        const auto message = metadata.getMessage();
        if (message.isNoteOn())
            out[count++] = { at, static_cast<juce::uint8>(message.getNoteNumber()), static_cast<juce::uint8>(std::max(1, static_cast<int>(message.getVelocity()))) };
        else if (message.isNoteOff())
            out[count++] = { at, static_cast<juce::uint8>(message.getNoteNumber()), 0 };
        else if (message.isAllNotesOff() || message.isAllSoundOff())
            out[count++] = { at, allNotesOffNote, 0 };
    }
    return count;
}

void ArrangementEngine::recordKeyboard(juce::int64 position, int inputOffset, int length) noexcept
{
    DrumEvent events[256];
    const auto count = keyboardEvents(inputOffset, length, events, 256);
    for (int index = 0; index < count; ++index)
    {
        const auto at = position + events[index].offset;
        const auto slot = recordedMidiCount.load(std::memory_order_relaxed);
        if (at < punchIn.load() || events[index].note == allNotesOffNote || slot >= maximumRecordedMidi)
            continue;
        recordedMidi[static_cast<size_t>(slot)] = { at, events[index].note, events[index].velocity };
        recordedMidiCount.store(slot + 1, std::memory_order_release);
    }
}

std::vector<edit::RecordedMidiEvent> ArrangementEngine::takeRecordedMidi()
{
    const auto count = recordedMidiCount.exchange(0);
    return { recordedMidi.begin(), recordedMidi.begin() + count };
}

bool ArrangementEngine::renderReampInput(float* mono, int numSamples) noexcept
{
    callbacksInFlight.fetch_add(1); // before the load, see takesKeyboard()
    const auto* snapshot = live.load();
    if (snapshot == nullptr || snapshot->reampTrack < 0 || ! playing.load() || maximumBlock <= 0)
    {
        callbacksInFlight.fetch_sub(1);
        return false;
    }
    const auto& track = snapshot->tracks[static_cast<size_t>(snapshot->reampTrack)];
    // The same positions processChunk() is about to play, loop jumps included.
    auto position = playhead.load(std::memory_order_relaxed);
    if (const auto locate = pendingLocate.load(); locate != std::numeric_limits<juce::int64>::min())
        position = locate;
    const auto looping = loopEnabled.load();
    const auto loopFrom = loopStart.load();
    const auto loopTo = loopEnd.load();
    auto* left = reampBuffer.getWritePointer(0);
    auto* right = reampBuffer.getWritePointer(1);
    for (int done = 0; done < numSamples;)
    {
        auto length = std::min(maximumBlock, numSamples - done);
        const auto wraps = looping && position < loopTo && loopTo > loopFrom;
        if (wraps)
            length = static_cast<int>(std::min<juce::int64>(length, loopTo - position));
        juce::FloatVectorOperations::clear(left, length);
        juce::FloatVectorOperations::clear(right, length);
        renderTrackClips(track, position, length, left, right);
        for (int sample = 0; sample < length; ++sample)
            mono[done + sample] = 0.5f * (left[sample] + right[sample]);
        position += length;
        done += length;
        if (wraps && position >= loopTo)
            position = loopFrom;
    }
    callbacksInFlight.fetch_sub(1);
    return true;
}

void ArrangementEngine::process(const float* const* inputs, int numInputs, const float* rigLeft, const float* rigRight,
                                float* outLeft, float* outRight, int numSamples) noexcept
{
    callbacksInFlight.fetch_add(1);
    trackNanos.fill(0);
    timedTrackCount = 0;
    for (int offset = 0; offset < numSamples && maximumBlock > 0; offset += maximumBlock)
        processChunk(inputs, numInputs, rigLeft, rigRight, outLeft, outRight, offset, std::min(maximumBlock, numSamples - offset));
    callbacksInFlight.fetch_sub(1);
}

void ArrangementEngine::processChunk(const float* const* inputs, int numInputs, const float* rigLeft, const float* rigRight,
                                     float* outLeft, float* outRight, int offset, int numSamples) noexcept
{
    const auto* snapshot = live.load();
    auto position = playhead.load(std::memory_order_relaxed);
    if (const auto locate = pendingLocate.exchange(std::numeric_limits<juce::int64>::min()); locate != std::numeric_limits<juce::int64>::min())
    {
        position = locate;
        flushNotes = true;
    }

    auto* mixLeft = mixBuffer.getWritePointer(0);
    auto* mixRight = mixBuffer.getWritePointer(1);
    juce::FloatVectorOperations::clear(mixLeft, numSamples);
    juce::FloatVectorOperations::clear(mixRight, numSamples);

    const auto isPlaying = playing.load();
    const auto isRecording = recording.load() && isPlaying;
    if (wasPlaying && ! isPlaying)
        flushNotes = true; // stopped: no note may hang
    wasPlaying = isPlaying;
    if (isRecording && punchIn.load() == punchAtNextBlock)
        punchIn.store(position);

    if (snapshot != nullptr && ! isPlaying)
        renderTracks(*snapshot, inputs, numInputs, rigLeft, rigRight, position, offset, 0, numSamples, false, false, mixLeft, mixRight);

    if (isPlaying)
    {
        // The loop also repeats while recording: every pass becomes a take.
        const auto looping = loopEnabled.load();
        const auto loopFrom = loopStart.load();
        const auto loopTo = loopEnd.load();
        for (int done = 0; done < numSamples;)
        {
            auto length = numSamples - done;
            const auto wraps = looping && position < loopTo && loopTo > loopFrom;
            if (wraps)
                length = static_cast<int>(std::min<juce::int64>(length, loopTo - position));
            if (snapshot != nullptr)
                renderTracks(*snapshot, inputs, numInputs, rigLeft, rigRight, position, offset + done, done, length, true, isRecording, mixLeft, mixRight);
            if (isRecording && snapshot != nullptr && snapshot->keyboardTaken)
                recordKeyboard(position, offset + done, length);
            const auto countIn = isRecording && ! punchedIn.load() && position < punchIn.load();
            if (metronome.load() || countIn)
                renderClick(position, mixLeft + done, mixRight + done, length);
            if (isRecording && position + length > punchIn.load())
                punchedIn.store(true); // later loop passes record from their start
            position += length;
            done += length;
            if (wraps && position >= loopTo)
            {
                position = loopFrom;
                flushNotes = true; // notes running over the loop end
            }
        }
    }

    const auto target = juce::Decibels::decibelsToGain(masterDb.load(), -60.0f);
    float peak = 0.0f;
    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto gain = currentMaster + (target - currentMaster) * static_cast<float>(sample + 1) / static_cast<float>(numSamples);
        const auto l = mixLeft[sample] * gain;
        const auto r = mixRight[sample] * gain;
        outLeft[offset + sample] += l;
        outRight[offset + sample] += r;
        peak = std::max(peak, std::max(std::abs(l), std::abs(r)));
    }
    currentMaster = target;
    if (peak > masterMeter.load(std::memory_order_relaxed))
        masterMeter.store(peak, std::memory_order_relaxed);
    playhead.store(position, std::memory_order_relaxed);
}

void ArrangementEngine::renderTracks(const Snapshot& snapshot, const float* const* inputs, int numInputs, const float* rigLeft, const float* rigRight,
                                     juce::int64 position, int inputOffset, int mixOffset, int length, bool playingNow, bool recordingNow,
                                     float* mixLeft, float* mixRight) noexcept
{
    const auto solo = anySolo(snapshot);
    const auto flush = std::exchange(flushNotes, false);
    auto* left = trackBuffer.getWritePointer(0);
    auto* right = trackBuffer.getWritePointer(1);
    auto* mono = monoBuffer.getWritePointer(0);
    const auto audition = auditionTrackIndex.load();
    if (const auto generation = auditionGeneration.load(); generation != auditionSeenGeneration)
    {
        auditionSeenGeneration = generation;
        auditionPosition = 0;
    }
    for (int channel = 0; channel < returnBuffer.getNumChannels(); ++channel)
        juce::FloatVectorOperations::clear(returnBuffer.getWritePointer(channel), length);

    // First every normal track (feeding the sends), then the return tracks.
    for (int pass = 0; pass < 2; ++pass)
        for (size_t trackIndex = 0; trackIndex < snapshot.tracks.size(); ++trackIndex)
        {
            const auto& track = snapshot.tracks[trackIndex];
            const auto isReturn = track.returnSlot >= 0;
            if (isReturn != (pass == 1))
                continue;
            // Diagnostics: what this track costs, added up over the parts of the block.
            struct TrackTimer
            {
                std::uint32_t* total;
                std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
                ~TrackTimer()
                {
                    if (total != nullptr)
                        *total += static_cast<std::uint32_t>(std::min<long long>(0x7fffffff,
                            std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count()));
                }
            } timer { trackIndex < trackNanos.size() ? &trackNanos[trackIndex] : nullptr };
            timedTrackCount = std::max(timedTrackCount, static_cast<int>(std::min(trackIndex + 1, trackNanos.size())));
            auto& mixer = *track.mixer;
            const auto fxOn = track.processor != nullptr && track.fx->enabled.load(std::memory_order_relaxed);
            const auto print = fxOn && ! isReturn && track.fx->printWhileRecording.load(std::memory_order_relaxed);

            juce::FloatVectorOperations::clear(left, length);
            juce::FloatVectorOperations::clear(right, length);
            auto audible = true;
            if (isReturn)
            {
                const auto slot = static_cast<int>(track.returnSlot);
                juce::FloatVectorOperations::copy(left, returnBuffer.getReadPointer(2 * slot), length);
                juce::FloatVectorOperations::copy(right, returnBuffer.getReadPointer(2 * slot + 1), length);
                if (fxOn)
                    track.processor->processStereo(left, right, mono, length); // stereo sends keep their image
            }
            else
            {
                const auto* input = track.inputChannel >= 0 && track.inputChannel < numInputs && inputs[track.inputChannel] != nullptr
                                  ? inputs[track.inputChannel] + inputOffset : nullptr;
                // Armed dry-input tracks listen to their input while recording, and
                // while stopped when monitoring is on; otherwise they play their clips.
                const auto takesInput = track.armed && input != nullptr && (recordingNow || (! playingNow && track.monitorInput));
                if (takesInput)
                {
                    if (fxOn)
                    {
                        juce::FloatVectorOperations::copy(mono, input, length);
                        track.processor->process(mono, left, right, length);
                    }
                    else
                    {
                        juce::FloatVectorOperations::copy(left, input, length);
                        juce::FloatVectorOperations::copy(right, input, length);
                    }
                    if (recordingNow)
                    {
                        // With an original beside it, the recording is what the chain plays
                        // (so it needs no chain afterwards) and the original is the dry input.
                        const auto played = print || recordsOriginal(track.id);
                        recordTrack(track.id, false, played ? left : input, played ? right : input, position, length);
                        recordTrack(track.id, true, input, input, position, length);
                    }
                    audible = track.monitorInput;
                }
                else
                {
                    // The re-amp source is heard through the live rig, not directly.
                    if (playingNow && ! (recordingNow && track.armed) && static_cast<int>(trackIndex) != snapshot.reampTrack)
                    {
                        renderTrackClips(track, position, length, left, right);
                    }
                    else
                        audible = false;
                    if (track.drums && track.instrument != nullptr)
                    {
                        // The instrument always runs, so hits ring out and previews sound.
                        int count = 0;
                        if (flush)
                            events[static_cast<size_t>(count++)] = { 0, allNotesOffNote, 0 };
                        // Like audio, a recording MIDI track does not play what it replaces.
                        if (playingNow && ! (recordingNow && track.armed))
                            count += collectTrackEvents(track, snapshot.samplesPerStep, position, length, events.data() + count, maximumEvents - count);
                        else if (! playingNow && audition == static_cast<int>(trackIndex) && track.patterns != nullptr && ! track.patterns->empty())
                        {
                            const auto& pattern = (*track.patterns)[static_cast<size_t>(std::min(auditionPatternIndex.load(), static_cast<int>(track.patterns->size()) - 1))];
                            count = collectPatternEvents(pattern, snapshot.samplesPerStep, 0, std::numeric_limits<juce::int64>::max() / 2, 0.0,
                                                         auditionPosition, length, events.data(), maximumEvents);
                            auditionPosition += length;
                            const auto step = static_cast<int>(static_cast<double>(auditionPosition) / snapshot.samplesPerStep) % std::max(1, pattern.steps);
                            auditionStepNow.store(step);
                        }
                        if (track.midi && track.armed)
                            count += keyboardEvents(inputOffset, length, events.data() + count, maximumEvents - count);
                        sortEvents(events.data(), count);
                        auto* instrumentLeft = instrumentBuffer.getWritePointer(0);
                        auto* instrumentRight = instrumentBuffer.getWritePointer(1);
                        track.instrument->render(events.data(), count, instrumentLeft, instrumentRight, length);
                        juce::FloatVectorOperations::add(left, instrumentLeft, length);
                        juce::FloatVectorOperations::add(right, instrumentRight, length);
                        audible = true;
                    }
                    // Insert mode: the chain runs on the recorded audio and on the drum
                    // instrument, in stereo.
                    if (fxOn && ! print && audible && ! track.printed)
                        track.processor->processStereo(left, right, mono, length);
                    if (recordingNow && track.armed && track.inputChannel < 0 && ! track.drums)
                    {
                        recordTrack(track.id, false, rigLeft != nullptr ? rigLeft + inputOffset : silence.data(),
                                    rigRight != nullptr ? rigRight + inputOffset : silence.data(), position, length);
                        const auto* dry = rigInput != nullptr ? rigInput + inputOffset : silence.data();
                        recordTrack(track.id, true, dry, dry, position, length);
                    }
                }
            }

            auto [targetLeft, targetRight] = balanceGains(mixer);
            if (silencedBySolo(track, solo) || ! audible)
                targetLeft = targetRight = 0.0f;
            if (! mixer.gainInitialised)
            {
                mixer.currentLeft = targetLeft;
                mixer.currentRight = targetRight;
                mixer.gainInitialised = true;
            }
            float peak = 0.0f;
            for (int sample = 0; sample < length; ++sample)
            {
                const auto amount = static_cast<float>(sample + 1) / static_cast<float>(length);
                left[sample] *= mixer.currentLeft + (targetLeft - mixer.currentLeft) * amount;
                right[sample] *= mixer.currentRight + (targetRight - mixer.currentRight) * amount;
                mixLeft[mixOffset + sample] += left[sample];
                mixRight[mixOffset + sample] += right[sample];
                peak = std::max(peak, std::max(std::abs(left[sample]), std::abs(right[sample])));
            }
            mixer.currentLeft = targetLeft;
            mixer.currentRight = targetRight;
            if (peak > mixer.meter.load(std::memory_order_relaxed))
                mixer.meter.store(peak, std::memory_order_relaxed);

            if (isReturn)
                continue;
            // Post-fader sends: the track as heard, scaled per return.
            for (int slot = 0; slot < maximumReturns; ++slot)
            {
                auto& current = mixer.currentSend[static_cast<size_t>(slot)];
                const auto target = snapshot.returnTracks[static_cast<size_t>(slot)] >= 0
                                  ? mixer.sendGain[static_cast<size_t>(slot)].load(std::memory_order_relaxed) : 0.0f;
                addToReturn(left, right, returnBuffer.getWritePointer(2 * slot), returnBuffer.getWritePointer(2 * slot + 1), length, current, target);
                current = target;
            }
        }
}

bool ArrangementEngine::recordsOriginal(const juce::Uuid& trackId) const noexcept
{
    for (int index = 0; index < slotCount.load(); ++index)
        if (const auto& slot = slots[static_cast<size_t>(index)]; slot.target.original && slot.target.trackId == trackId)
            return slot.writer.load() != nullptr;
    return false;
}

void ArrangementEngine::recordTrack(const juce::Uuid& trackId, bool original, const float* left, const float* right, juce::int64 position, int length) noexcept
{
    const auto punch = punchIn.load();
    const auto started = punchedIn.load();
    if (! started && position + length <= punch)
        return; // still counting in
    const auto skip = started ? 0 : static_cast<int>(std::max<juce::int64>(0, punch - position));
    for (int index = 0; index < slotCount.load(); ++index)
    {
        auto& slot = slots[static_cast<size_t>(index)];
        auto* writer = slot.writer.load();
        if (writer == nullptr || slot.target.trackId != trackId || slot.target.original != original)
            continue;
        const float* channels[2] { left + skip, right + skip };
        if (! writer->write(channels, length - skip))
            slot.overflowed.store(true);
        slot.written.fetch_add(length - skip);
    }
}

void ArrangementEngine::renderClick(juce::int64 position, float* outLeft, float* outRight, int length) const noexcept
{
    const auto rate = sampleRate.load();
    if (rate <= 0.0)
        return;
    const auto beat = rate * 60.0 / bpm.load() * 4.0 / beatUnit.load();
    const auto clickLength = 0.035 * rate;
    for (int sample = 0; sample < length; ++sample)
    {
        const auto at = static_cast<double>(position + sample);
        const auto index = std::floor(at / beat);
        const auto phase = at - index * beat;
        if (phase >= clickLength)
            continue;
        const auto bar = static_cast<juce::int64>(index) % beatsPerBar.load();
        const auto downbeat = bar == 0;
        const auto frequency = downbeat ? 1760.0 : 1100.0;
        const auto value = static_cast<float>((downbeat ? 0.45 : 0.3) * std::exp(-phase / (0.007 * rate))
            * std::sin(2.0 * 3.141592653589793 * frequency * phase / rate));
        outLeft[sample] += value;
        outRight[sample] += value;
    }
}

void ArrangementEngine::renderOffline(const Snapshot& snapshot, juce::int64 start, int numSamples, float* left, float* right,
                                      juce::AudioBuffer<float>& scratch, const OfflineRender& options)
{
    const juce::ScopedNoDenormals noDenormals; // as in the audio callback, so the render sounds the same and stays fast
    juce::FloatVectorOperations::clear(left, numSamples);
    juce::FloatVectorOperations::clear(right, numSamples);
    // 0/1 track, 2/3 instrument, 4 mono for the chains, then one stereo pair per return.
    constexpr int returnChannel = 5;
    scratch.setSize(returnChannel + 2 * maximumReturns, numSamples, false, false, true);
    for (int channel = returnChannel; channel < scratch.getNumChannels(); ++channel)
        juce::FloatVectorOperations::clear(scratch.getWritePointer(channel), numSamples);
    std::vector<DrumEvent> offlineEvents(static_cast<size_t>(maximumEvents) * 4);
    const auto solo = anySolo(snapshot);
    const auto only = options.onlyTrack >= 0 && options.onlyTrack < static_cast<int>(snapshot.tracks.size()) ? options.onlyTrack : -1;
    const auto onlyIsReturn = only >= 0 && snapshot.tracks[static_cast<size_t>(only)].returnSlot >= 0;
    // Sends matter for the full mix and for the stem of a return track.
    const auto withSends = ! options.preFader && (only < 0 || onlyIsReturn);
    auto* trackLeft = scratch.getWritePointer(0);
    auto* trackRight = scratch.getWritePointer(1);

    for (int pass = 0; pass < 2; ++pass)
        for (size_t index = 0; index < snapshot.tracks.size(); ++index)
        {
            const auto& track = snapshot.tracks[index];
            const auto isReturn = track.returnSlot >= 0;
            if (isReturn != (pass == 1))
                continue;
            const auto toOutput = only < 0 || static_cast<int>(index) == only;
            if (! toOutput && ! (onlyIsReturn && ! isReturn))
                continue;

            auto [gainLeft, gainRight] = balanceGains(*track.mixer);
            if (silencedBySolo(track, solo))
                gainLeft = gainRight = 0.0f;
            if (static_cast<int>(index) == only)
            {
                // A single track or stem ignores mute and solo.
                if (options.preFader)
                    gainLeft = gainRight = 1.0f;
                else
                {
                    const auto gain = juce::Decibels::decibelsToGain(track.mixer->volumeDb.load(), -60.0f);
                    const auto pan = juce::jlimit(-1.0f, 1.0f, track.mixer->pan.load());
                    gainLeft = gain * std::min(1.0f, 1.0f - pan);
                    gainRight = gain * std::min(1.0f, 1.0f + pan);
                }
            }
            if (gainLeft == 0.0f && gainRight == 0.0f)
                continue;

            juce::FloatVectorOperations::clear(trackLeft, numSamples);
            juce::FloatVectorOperations::clear(trackRight, numSamples);
            const auto chainOn = options.useProcessors && track.processor != nullptr && track.fx->enabled.load()
                              && (isReturn || ! track.fx->printWhileRecording.load());
            if (isReturn)
            {
                juce::FloatVectorOperations::copy(trackLeft, scratch.getReadPointer(returnChannel + 2 * track.returnSlot), numSamples);
                juce::FloatVectorOperations::copy(trackRight, scratch.getReadPointer(returnChannel + 2 * track.returnSlot + 1), numSamples);
            }
            else
                renderTrackClips(track, start, numSamples, trackLeft, trackRight);
            if (auto* instrument = options.instruments != nullptr && index < options.instruments->size() ? (*options.instruments)[index] : nullptr;
                instrument != nullptr && track.drums)
            {
                // Offline copies are rendered strictly in order, block after block.
                const auto count = collectTrackEvents(track, snapshot.samplesPerStep, start, numSamples, offlineEvents.data(), static_cast<int>(offlineEvents.size()));
                sortEvents(offlineEvents.data(), count);
                instrument->render(offlineEvents.data(), count, scratch.getWritePointer(2), scratch.getWritePointer(3), numSamples);
                juce::FloatVectorOperations::add(trackLeft, scratch.getReadPointer(2), numSamples);
                juce::FloatVectorOperations::add(trackRight, scratch.getReadPointer(3), numSamples);
            }
            // The chain processes clips and drum instrument alike, as in playback.
            if (chainOn)
                runChain(*track.processor, trackLeft, trackRight, scratch.getWritePointer(4), numSamples, std::max(1, options.processorBlock));
            juce::FloatVectorOperations::multiply(trackLeft, gainLeft, numSamples);
            juce::FloatVectorOperations::multiply(trackRight, gainRight, numSamples);
            if (toOutput)
            {
                juce::FloatVectorOperations::add(left, trackLeft, numSamples);
                juce::FloatVectorOperations::add(right, trackRight, numSamples);
            }
            if (withSends && ! isReturn)
                for (int slot = 0; slot < maximumReturns; ++slot)
                    if (snapshot.returnTracks[static_cast<size_t>(slot)] >= 0)
                    {
                        const auto send = track.mixer->sendGain[static_cast<size_t>(slot)].load();
                        if (send > 0.0f)
                        {
                            juce::FloatVectorOperations::addWithMultiply(scratch.getWritePointer(returnChannel + 2 * slot), trackLeft, send, numSamples);
                            juce::FloatVectorOperations::addWithMultiply(scratch.getWritePointer(returnChannel + 2 * slot + 1), trackRight, send, numSamples);
                        }
                    }
        }
}
} // namespace daw
