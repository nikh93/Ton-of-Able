#include "Arrangement.h"
#include "config/AppPaths.h"
#include "Synth.h"
#include "SampleKit.h"

#include <algorithm>
#include <regex>
#include <cmath>

namespace daw
{
namespace
{
constexpr double epsilon = 1.0e-9;

void clampFades(Clip& clip)
{
    clip.fadeIn = juce::jlimit<juce::int64>(0, clip.length, clip.fadeIn);
    clip.fadeOut = juce::jlimit<juce::int64>(0, clip.length - clip.fadeIn, clip.fadeOut);
}

// Moves the left edge to position without moving the audio on the timeline.
void cutFront(Clip& clip, juce::int64 position)
{
    const auto delta = position - clip.start;
    clip.offset = clip.sourcePositionAt(position);
    clip.start = position;
    clip.length -= delta;
    clip.fadeIn = std::max<juce::int64>(0, clip.fadeIn - delta);
    clampFades(clip);
}

Track* trackOf(ArrangementState& state, const juce::Uuid& clipId, Clip*& clip)
{
    int index = -1;
    clip = state.findClip(clipId, &index);
    return clip != nullptr ? &state.tracks[static_cast<size_t>(index)] : nullptr;
}

double clampRatio(double ratio) { return juce::jlimit(edit::minimumRatio, edit::maximumRatio, ratio); }
} // namespace

bool Clip::needsStretch() const noexcept
{
    return std::abs(stretchRatio - 1.0) > epsilon || std::abs(pitchSemitones) > epsilon;
}

bool Clip::hasCurrentRender() const noexcept
{
    return stretched != nullptr && std::abs(renderedRatio - stretchRatio) < epsilon && std::abs(renderedPitch - pitchSemitones) < epsilon;
}

bool Clip::hasCurrentDryRender() const noexcept
{
    return dryStretched != nullptr && std::abs(dryRenderedRatio - stretchRatio) < epsilon && std::abs(dryRenderedPitch - pitchSemitones) < epsilon;
}

juce::int64 Clip::maximumLength() const noexcept
{
    return static_cast<juce::int64>(std::floor((static_cast<double>(sourceSamples) - offset) * stretchRatio));
}

double Clip::sourcePositionAt(juce::int64 timelinePosition) const noexcept
{
    return offset + static_cast<double>(timelinePosition - start) / stretchRatio;
}

juce::int64 ArrangementState::endSample() const noexcept
{
    juce::int64 end = 0;
    for (const auto& track : tracks)
        if (! track.clips.empty())
            end = std::max(end, track.clips.back().end());
    return end;
}

const Track* ArrangementState::reampTrack() const noexcept
{
    const auto* track = reampSource.isNull() ? nullptr : findTrack(reampSource);
    return track != nullptr && ! track->hasInstrument() && ! track->isReturn() ? track : nullptr;
}

std::pair<juce::int64, juce::int64> ArrangementState::exportRange() const noexcept
{
    return hasExportRange() ? std::make_pair(exportStart, exportEnd) : std::make_pair(juce::int64 { 0 }, endSample());
}

bool ArrangementState::isBlank() const noexcept
{
    return chords.empty() && chordSections.empty()
        && std::all_of(tracks.begin(), tracks.end(), [](const Track& track) { return track.clips.empty(); });
}

bool ArrangementState::followsTempo() const noexcept
{
    if (! chords.empty())
        return true;
    for (const auto& track : tracks)
        for (const auto& clip : track.clips)
            if (clip.isGenerated())
                return true;
    return false;
}

juce::int64 ArrangementState::playStart(juce::int64 position) const noexcept
{
    const auto inside = position >= loopStart && position < loopEnd;
    return loopEnabled && loopEnd > loopStart && ! inside ? loopStart : position;
}

Track* ArrangementState::findTrack(const juce::Uuid& id) noexcept
{
    return const_cast<Track*>(std::as_const(*this).findTrack(id));
}

const Track* ArrangementState::findTrack(const juce::Uuid& id) const noexcept
{
    for (const auto& track : tracks)
        if (track.id == id)
            return &track;
    return nullptr;
}

int ArrangementState::trackIndex(const juce::Uuid& id) const noexcept
{
    for (size_t index = 0; index < tracks.size(); ++index)
        if (tracks[index].id == id)
            return static_cast<int>(index);
    return -1;
}

Clip* ArrangementState::findClip(const juce::Uuid& id, int* index) noexcept
{
    return const_cast<Clip*>(std::as_const(*this).findClip(id, index));
}

const Clip* ArrangementState::findClip(const juce::Uuid& id, int* index) const noexcept
{
    for (size_t trackIndex = 0; trackIndex < tracks.size(); ++trackIndex)
        for (const auto& clip : tracks[trackIndex].clips)
            if (clip.id == id)
            {
                if (index != nullptr)
                    *index = static_cast<int>(trackIndex);
                return &clip;
            }
    return nullptr;
}

int ArrangementState::returnTrackIndex(int slot) const noexcept
{
    for (size_t index = 0; index < tracks.size(); ++index)
        if (tracks[index].returnSlot == slot)
            return static_cast<int>(index);
    return -1;
}

int ArrangementState::firstReturnIndex() const noexcept
{
    for (size_t index = 0; index < tracks.size(); ++index)
        if (tracks[index].isReturn())
            return static_cast<int>(index);
    return static_cast<int>(tracks.size());
}

juce::int64 Track::contentEnd() const noexcept
{
    return clips.empty() ? 0 : clips.back().end();
}

bool Track::isFrozen(const ArrangementState& state) const
{
    return frozen != nullptr && frozen->signature == freezeSignature(*this, state);
}

bool Track::playsThroughChain() const
{
    return ! isReturn() && ! hasInstrument() && ! clips.empty()
        && fx->processor != nullptr && fx->enabled.load() && ! fx->printWhileRecording.load()
        && ! printsCarryChain();
}

bool Track::hasOriginals() const noexcept
{
    return std::any_of(clips.begin(), clips.end(), [](const Clip& clip) { return clip.hasOriginal(); });
}

bool Track::playsOriginals() const
{
    if (! hasOriginals() || ! chainMakesSound() || fx->processor == nullptr)
        return false; // nothing that could play them
    if (originals)
        return true;
    // On a dry-input track, recordings and other audio (an imported file) cannot share
    // the chain while only the other audio needs it: then everything plays through it.
    return inputChannel >= 0 && fx->enabled.load() && ! fx->printWhileRecording.load()
        && std::any_of(clips.begin(), clips.end(), [](const Clip& clip) { return ! clip.isGenerated() && ! clip.hasOriginal(); });
}

juce::String freezeSignature(const Track& track, const ArrangementState& state)
{
    juce::String text;
    text << state.sampleRate << '|' << state.bpm << '|' << (track.drums ? 1 : 0) << (track.midi ? 1 : 0);
    const auto originals = track.playsOriginals();
    for (const auto& clip : track.clips)
    {
        text << "|c" << (originals && clip.hasOriginal() ? clip.dryFile : clip.file).getFullPathName() << ',' << clip.start << ',' << clip.length << ',' << clip.offset << ','
             << clip.stretchRatio << ',' << clip.pitchSemitones << ',' << clip.gainDb << ',' << clip.fadeIn << ','
             << clip.fadeOut << ',' << clip.pattern;
        if (clip.isMidi())
            for (const auto& note : *clip.notes)
                text << ";n" << note.start << ',' << note.length << ',' << note.pitch << ',' << note.velocity;
    }
    if (track.drums && track.humanise)
        text << "|h";
    if (track.drums)
        for (const auto& pattern : track.patterns)
            text << "|p" << pattern.toValueTree().toXmlString(juce::XmlElement::TextFormat().singleLine());
    if (track.hasInstrument())
        text << "|i" << track.instrument->settings.toXmlString(juce::XmlElement::TextFormat().singleLine());
    // Only an active insert chain changes the sound; printed effects are in the recording.
    if (track.fx->enabled.load() && ! track.fx->printWhileRecording.load() && track.fx->settings.isValid() && ! track.printsCarryChain())
        text << "|f" << track.fx->settings.toXmlString(juce::XmlElement::TextFormat().singleLine());
    return juce::String::toHexString(text.hashCode64()) + ":" + juce::String(text.length());
}

juce::String returnName(int slot)
{
    return juce::String::charToString(static_cast<juce::juce_wchar>('A' + juce::jlimit(0, maximumReturns - 1, slot)));
}

juce::int64 TimeGrid::snap(juce::int64 position, double divisionInBars) const noexcept
{
    if (divisionInBars <= 0.0)
        return position;
    const auto step = samplesPerBar() * divisionInBars;
    return static_cast<juce::int64>(std::llround(std::round(static_cast<double>(position) / step) * step));
}

juce::String TimeGrid::formatPosition(juce::int64 position) const
{
    const auto bar = std::floor(static_cast<double>(position) / samplesPerBar());
    const auto inBar = static_cast<double>(position) - bar * samplesPerBar();
    const auto beat = std::floor(inBar / samplesPerBeat());
    const auto sixteenth = std::floor((inBar - beat * samplesPerBeat()) / (samplesPerBeat() / 4.0));
    return juce::String(static_cast<int>(bar) + 1) + "." + juce::String(static_cast<int>(beat) + 1) + "." + juce::String(static_cast<int>(sixteenth) + 1);
}

namespace edit
{
Track makeTrack(const ArrangementState& state, const juce::String& name)
{
    static const juce::uint32 palette[] { 0xffe3a447, 0xffc8734a, 0xff8fae5b, 0xff5f9ea8, 0xffb07ac2, 0xffd4c35a, 0xff6b86c9, 0xffcf6a7f };
    Track track;
    track.name = name;
    track.colour = juce::Colour(palette[state.tracks.size() % std::size(palette)]);
    return track;
}

Track makeDrumTrack(const ArrangementState& state, const juce::String& name)
{
    auto track = makeTrack(state, name);
    track.drums = true;
    track.patterns = defaultDrumPatterns();
    track.instrument->settings = SampleKit::settingsFor(SampleKit::defaultKitId()); // real drum samples
    return track;
}

std::optional<Track> makeReturnTrack(const ArrangementState& state)
{
    for (int slot = 0; slot < maximumReturns; ++slot)
        if (state.returnTrackIndex(slot) < 0)
        {
            auto track = makeTrack(state, "Return " + returnName(slot));
            static const juce::uint32 palette[] { 0xff7fb2c9, 0xff9a8fd0, 0xff6fc0a4, 0xffc98fb6 };
            track.colour = juce::Colour(palette[slot]);
            track.returnSlot = slot;
            track.monitorInput = false;
            return track;
        }
    return std::nullopt;
}

int addTrack(ArrangementState& state, Track track)
{
    // Return tracks stay at the bottom, sorted by slot; everything else goes above them.
    auto index = state.firstReturnIndex();
    if (track.isReturn())
        while (index < static_cast<int>(state.tracks.size()) && state.tracks[static_cast<size_t>(index)].returnSlot < track.returnSlot)
            ++index;
    state.tracks.insert(state.tracks.begin() + index, std::move(track));
    return index;
}

Track makeMidiTrack(const ArrangementState& state, const juce::String& name)
{
    auto track = makeTrack(state, name);
    track.midi = true;
    track.instrument->settings = synthInstrumentSettings();
    return track;
}

Clip makeMidiClip(const juce::String& name, juce::int64 start, juce::int64 length, MidiNotes notes)
{
    Clip clip;
    clip.name = name;
    std::stable_sort(notes.begin(), notes.end(), [](const MidiNote& a, const MidiNote& b) { return a.start < b.start; });
    clip.notes = std::make_shared<const MidiNotes>(std::move(notes));
    clip.sourceSamples = Clip::patternSourceSamples;
    clip.start = std::max<juce::int64>(0, start);
    clip.length = std::max<juce::int64>(1, length);
    return clip;
}

bool setNotes(ArrangementState& state, const juce::Uuid& clipId, MidiNotes notes)
{
    auto* clip = state.findClip(clipId);
    if (clip == nullptr || ! clip->isMidi())
        return false;
    for (auto& note : notes)
    {
        note.start = std::max(0.0, note.start);
        note.length = std::max(1.0 / 64.0, note.length);
        note.pitch = juce::jlimit(0, 127, note.pitch);
        note.velocity = juce::jlimit(1, 127, note.velocity);
    }
    std::stable_sort(notes.begin(), notes.end(), [](const MidiNote& a, const MidiNote& b) { return a.start < b.start; });
    clip->notes = std::make_shared<const MidiNotes>(std::move(notes));
    return true;
}

MidiNotes notesFromEvents(const std::vector<RecordedMidiEvent>& events, juce::int64 clipStart, juce::int64 end, double samplesPerBeat)
{
    MidiNotes notes;
    std::array<juce::int64, 128> onAt;
    std::array<int, 128> velocity {};
    onAt.fill(-1);
    const auto toBeats = [&](juce::int64 position) { return static_cast<double>(position - clipStart) / samplesPerBeat; };
    const auto close = [&](int pitch, juce::int64 at)
    {
        if (onAt[static_cast<size_t>(pitch)] < 0)
            return;
        const auto on = onAt[static_cast<size_t>(pitch)];
        const auto start = toBeats(on);
        // A note-off before its note-on came after a loop jump: the note ran to the end.
        notes.push_back({ start, std::max(1.0 / 64.0, toBeats(at > on ? at : end) - start), pitch, velocity[static_cast<size_t>(pitch)] });
        onAt[static_cast<size_t>(pitch)] = -1;
    };
    for (const auto& event : events)
    {
        if (event.note < 0 || event.note > 127 || event.position < clipStart)
            continue;
        close(event.note, event.position); // a repeated note-on ends the previous one
        if (event.velocity > 0)
        {
            onAt[static_cast<size_t>(event.note)] = event.position;
            velocity[static_cast<size_t>(event.note)] = juce::jlimit(1, 127, event.velocity);
        }
    }
    for (int pitch = 0; pitch < 128; ++pitch)
        close(pitch, std::max(end, onAt[static_cast<size_t>(pitch)] + 1));
    std::stable_sort(notes.begin(), notes.end(), [](const MidiNote& a, const MidiNote& b) { return a.start < b.start; });
    return notes;
}

Clip makePatternClip(int patternIndex, const juce::String& name, juce::int64 start, juce::int64 length)
{
    Clip clip;
    clip.name = name;
    clip.pattern = std::max(0, patternIndex);
    clip.sourceSamples = Clip::patternSourceSamples;
    clip.start = std::max<juce::int64>(0, start);
    clip.length = std::max<juce::int64>(1, length);
    return clip;
}

Clip makeClip(const juce::File& file, AudioDataPtr source, juce::int64 start)
{
    Clip clip;
    clip.name = file.getFileNameWithoutExtension();
    clip.file = file;
    clip.sourceSamples = source != nullptr ? source->length() : 0;
    clip.source = std::move(source);
    clip.start = std::max<juce::int64>(0, start);
    clip.length = clip.sourceSamples;
    return clip;
}

void sortClips(Track& track)
{
    std::stable_sort(track.clips.begin(), track.clips.end(), [](const Clip& a, const Clip& b) { return a.start < b.start; });
}

void resolveOverlaps(Track& track, const juce::Uuid& winningClipId)
{
    const auto winner = std::find_if(track.clips.begin(), track.clips.end(), [&](const Clip& c) { return c.id == winningClipId; });
    if (winner == track.clips.end())
        return;
    const auto from = winner->start;
    const auto to = winner->end();

    std::vector<Clip> result;
    result.reserve(track.clips.size() + 1);
    for (auto clip : track.clips)
    {
        if (clip.id == winningClipId || clip.end() <= from || clip.start >= to)
        {
            result.push_back(std::move(clip));
            continue;
        }
        if (clip.start < from && clip.end() > to)
        {
            auto right = clip;
            right.id = juce::Uuid();
            cutFront(right, to);
            clip.length = from - clip.start;
            clampFades(clip);
            result.push_back(std::move(clip));
            result.push_back(std::move(right));
        }
        else if (clip.start < from)
        {
            clip.length = from - clip.start;
            clampFades(clip);
            result.push_back(std::move(clip));
        }
        else if (clip.end() > to)
        {
            cutFront(clip, to);
            result.push_back(std::move(clip));
        }
        // else: completely covered, dropped.
    }
    track.clips = std::move(result);
    sortClips(track);
}

std::optional<juce::Uuid> split(ArrangementState& state, const juce::Uuid& clipId, juce::int64 at)
{
    Clip* clip = nullptr;
    auto* track = trackOf(state, clipId, clip);
    if (track == nullptr || at <= clip->start || at >= clip->end())
        return std::nullopt;

    auto right = *clip;
    right.id = juce::Uuid();
    cutFront(right, at);
    right.fadeIn = 0;
    clip->length = at - clip->start;
    clip->fadeOut = 0;
    clampFades(*clip);
    const auto rightId = right.id;
    track->clips.push_back(std::move(right));
    sortClips(*track);
    return rightId;
}

void setChord(ArrangementState& state, double bar, double length, const juce::String& name)
{
    bar = std::max(0.0, bar);
    length = std::max(0.25, length);
    const auto end = bar + length;
    std::vector<ChordSymbol> kept;
    for (auto chord : state.chords)
    {
        if (chord.end() <= bar + 1.0e-9 || chord.bar >= end - 1.0e-9)
        {
            kept.push_back(chord);
            continue;
        }
        // Partly covered: keep the part before and the part after the new range.
        if (chord.bar < bar - 1.0e-9)
            kept.push_back({ chord.bar, bar - chord.bar, chord.name });
        if (chord.end() > end + 1.0e-9)
            kept.push_back({ end, chord.end() - end, chord.name });
    }
    if (const auto tidy = tidyChordName(name); tidy.isNotEmpty())
        kept.push_back({ bar, length, tidy });
    std::sort(kept.begin(), kept.end(), [](const ChordSymbol& a, const ChordSymbol& b) { return a.bar < b.bar; });
    state.chords = std::move(kept);
}

const ChordSymbol* chordAt(const ArrangementState& state, double bar)
{
    for (const auto& chord : state.chords)
        if (bar >= chord.bar - 1.0e-9 && bar < chord.end() - 1.0e-9)
            return &chord;
    return nullptr;
}

juce::String tidyChordName(const juce::String& typed)
{
    auto name = typed.trim().removeCharacters(" \t");
    if (name.isEmpty())
        return {};
    if (name.equalsIgnoreCase("nc") || name.equalsIgnoreCase("n.c."))
        return "N.C.";
    // Root (and slash bass) upper case: "am7" -> "Am7", "c/e" -> "C/E".
    name = name.substring(0, 1).toUpperCase() + name.substring(1);
    if (const auto slash = name.lastIndexOfChar('/'); slash >= 0 && slash + 1 < name.length())
        name = name.substring(0, slash + 1) + name.substring(slash + 1, slash + 2).toUpperCase() + name.substring(slash + 2);
    return name;
}

bool isChordName(const juce::String& name)
{
    static const std::regex pattern(R"(^[A-H](#|b)?(m|min|maj|M|dim|aug|sus|add|°|ø|\+|-|[0-9]|#|b|\(|\)|,)*(/[A-H](#|b)?)?$)");
    return name == "N.C." || std::regex_match(name.toStdString(), pattern); // N.C.: no chord
}

bool canHold(const ArrangementState& state, int trackIndex, const Clip& clip)
{
    if (trackIndex < 0 || trackIndex >= static_cast<int>(state.tracks.size()))
        return false;
    // Return tracks carry no clips; MIDI clips live on MIDI tracks only, and those hold nothing else.
    const auto& track = state.tracks[static_cast<size_t>(trackIndex)];
    return ! track.isReturn() && clip.isMidi() == track.midi;
}

bool move(ArrangementState& state, const juce::Uuid& clipId, juce::int64 newStart, int targetTrack)
{
    int sourceTrack = -1;
    auto* clip = state.findClip(clipId, &sourceTrack);
    if (clip == nullptr || ! canHold(state, targetTrack, *clip))
        return false;

    auto moved = *clip;
    auto& from = state.tracks[static_cast<size_t>(sourceTrack)].clips;
    from.erase(std::find_if(from.begin(), from.end(), [&](const Clip& c) { return c.id == clipId; }));
    moved.start = std::max<juce::int64>(0, newStart);
    auto& target = state.tracks[static_cast<size_t>(targetTrack)];
    target.clips.push_back(std::move(moved));
    resolveOverlaps(target, clipId);
    return true;
}

bool trimStart(ArrangementState& state, const juce::Uuid& clipId, juce::int64 newStart)
{
    Clip* clip = nullptr;
    auto* track = trackOf(state, clipId, clip);
    if (track == nullptr)
        return false;
    const auto earliest = std::max<juce::int64>(0, clip->start - static_cast<juce::int64>(std::floor(clip->offset * clip->stretchRatio)));
    newStart = juce::jlimit(earliest, clip->end() - minimumLength, newStart);
    cutFront(*clip, newStart);
    clip->offset = std::max(0.0, clip->offset);
    resolveOverlaps(*track, clipId);
    return true;
}

bool trimEnd(ArrangementState& state, const juce::Uuid& clipId, juce::int64 newEnd)
{
    Clip* clip = nullptr;
    auto* track = trackOf(state, clipId, clip);
    if (track == nullptr)
        return false;
    const auto maximum = clip->sourceSamples > 0 ? clip->maximumLength() : clip->length;
    clip->length = juce::jlimit(std::min(minimumLength, maximum), maximum, newEnd - clip->start);
    clampFades(*clip);
    resolveOverlaps(*track, clipId);
    return true;
}

namespace
{
bool applyStretch(ArrangementState& state, const juce::Uuid& clipId, juce::int64 requestedLength, bool keepEnd)
{
    Clip* clip = nullptr;
    auto* track = trackOf(state, clipId, clip);
    if (track == nullptr || clip->length <= 0 || clip->isGenerated())
        return false; // patterns and MIDI follow the tempo instead of being stretched
    const auto oldLength = clip->length;
    const auto oldEnd = clip->end();
    const auto ratio = clampRatio(clip->stretchRatio * static_cast<double>(std::max(minimumLength, requestedLength)) / static_cast<double>(oldLength));
    const auto scale = ratio / clip->stretchRatio;
    clip->length = std::max<juce::int64>(1, std::llround(static_cast<double>(oldLength) * scale));
    clip->fadeIn = std::llround(static_cast<double>(clip->fadeIn) * scale);
    clip->fadeOut = std::llround(static_cast<double>(clip->fadeOut) * scale);
    clip->stretchRatio = ratio;
    if (keepEnd)
        clip->start = std::max<juce::int64>(0, oldEnd - clip->length);
    clampFades(*clip);
    resolveOverlaps(*track, clipId);
    return true;
}
} // namespace

bool stretchEnd(ArrangementState& state, const juce::Uuid& clipId, juce::int64 newEnd)
{
    const auto* clip = state.findClip(clipId);
    return clip != nullptr && applyStretch(state, clipId, newEnd - clip->start, false);
}

bool stretchStart(ArrangementState& state, const juce::Uuid& clipId, juce::int64 newStart)
{
    const auto* clip = state.findClip(clipId);
    return clip != nullptr && applyStretch(state, clipId, clip->end() - newStart, true);
}

bool setStretchRatio(ArrangementState& state, const juce::Uuid& clipId, double ratio)
{
    const auto* clip = state.findClip(clipId);
    if (clip == nullptr)
        return false;
    const auto requested = static_cast<double>(clip->length) * clampRatio(ratio) / clip->stretchRatio;
    return applyStretch(state, clipId, std::llround(requested), false);
}

bool setPitch(ArrangementState& state, const juce::Uuid& clipId, double semitones)
{
    auto* clip = state.findClip(clipId);
    if (clip == nullptr || clip->isGenerated())
        return false;
    clip->pitchSemitones = juce::jlimit(-24.0, 24.0, semitones);
    return true;
}

bool setFades(ArrangementState& state, const juce::Uuid& clipId, juce::int64 fadeIn, juce::int64 fadeOut)
{
    auto* clip = state.findClip(clipId);
    if (clip == nullptr)
        return false;
    clip->fadeIn = fadeIn;
    clip->fadeOut = fadeOut;
    clip->fadeIn = juce::jlimit<juce::int64>(0, clip->length, clip->fadeIn);
    clip->fadeOut = juce::jlimit<juce::int64>(0, clip->length - clip->fadeIn, clip->fadeOut);
    return true;
}

bool remove(ArrangementState& state, const juce::Uuid& clipId)
{
    for (auto& track : state.tracks)
    {
        const auto found = std::find_if(track.clips.begin(), track.clips.end(), [&](const Clip& c) { return c.id == clipId; });
        if (found != track.clips.end())
        {
            track.clips.erase(found);
            return true;
        }
    }
    return false;
}

bool selectTake(ArrangementState& state, const juce::Uuid& clipId, int index)
{
    auto* clip = state.findClip(clipId);
    if (clip == nullptr || ! clip->hasTakes() || ! juce::isPositiveAndBelow(index, static_cast<int>(clip->takes.size())) || index == clip->activeTake)
        return false;
    // The takes share the source; only the position in it changes.
    clip->offset += clip->takes[static_cast<size_t>(index)] - clip->takes[static_cast<size_t>(clip->activeTake)];
    clip->activeTake = index;
    return true;
}

bool dropOtherTakes(ArrangementState& state, const juce::Uuid& clipId)
{
    auto* clip = state.findClip(clipId);
    if (clip == nullptr || ! clip->hasTakes())
        return false;
    clip->takes.clear();
    clip->activeTake = 0;
    return true;
}

std::vector<Clip> clipsFromLoopRecording(const juce::File& file, AudioDataPtr source, juce::int64 recorded,
                                         juce::int64 punch, juce::int64 loopStart, juce::int64 loopEnd,
                                         juce::int64 latency, const juce::String& name)
{
    std::vector<Clip> clips;
    const auto plain = [&]
    {
        auto clip = makeClip(file, source, punch);
        const auto shift = juce::jlimit<juce::int64>(0, std::max<juce::int64>(0, clip.sourceSamples - 1), latency);
        clip.offset = static_cast<double>(shift);
        clip.length = clip.sourceSamples - shift;
        clip.name = name;
        if (clip.length > 0)
            clips.push_back(std::move(clip));
        return clips;
    };
    const auto loopLength = loopEnd - loopStart;
    const auto firstPass = loopEnd - punch; // file samples until the first wrap
    if (loopLength <= 0 || punch >= loopEnd || recorded <= firstPass)
        return plain(); // the loop never repeated

    // Lead-in before the loop (recording started earlier than the loop).
    if (punch < loopStart)
    {
        auto lead = makeClip(file, source, punch);
        lead.offset = static_cast<double>(latency);
        lead.length = loopStart - punch;
        lead.name = name;
        clips.push_back(std::move(lead));
    }
    std::vector<double> takes;
    if (punch <= loopStart)
        takes.push_back(static_cast<double>(loopStart - punch + latency)); // the first pass is complete
    int lastComplete = static_cast<int>(takes.size()) - 1;
    for (juce::int64 pass = 0;; ++pass)
    {
        const auto begin = firstPass + pass * loopLength;
        const auto covered = recorded - begin;
        if (covered <= 0)
            break;
        if (covered >= loopLength)
            lastComplete = static_cast<int>(takes.size());
        else if (covered * 2 < loopLength)
            break; // a short last pass is no take
        takes.push_back(static_cast<double>(begin + latency));
    }
    if (takes.empty())
        return plain();
    auto clip = makeClip(file, source, loopStart);
    clip.length = loopLength;
    clip.name = name;
    clip.activeTake = std::max(0, lastComplete);
    clip.offset = takes[static_cast<size_t>(clip.activeTake)];
    if (takes.size() > 1)
        clip.takes = std::move(takes);
    else
        clip.activeTake = 0;
    clips.push_back(std::move(clip));
    return clips;
}

std::vector<juce::Uuid> repeat(ArrangementState& state, const std::vector<juce::Uuid>& clipIds, int count)
{
    std::vector<std::pair<Clip, int>> originals;
    juce::int64 first = std::numeric_limits<juce::int64>::max(), last = 0;
    for (const auto& id : clipIds)
    {
        int track = -1;
        if (const auto* clip = state.findClip(id, &track))
        {
            originals.emplace_back(*clip, track);
            first = std::min(first, clip->start);
            last = std::max(last, clip->end());
        }
    }
    std::vector<juce::Uuid> copies;
    const auto period = last - first;
    if (originals.empty() || period <= 0)
        return copies;
    for (int round = 1; round <= count; ++round)
        for (const auto& [clip, track] : originals)
        {
            auto copy = clip;
            copy.start += period * round;
            copies.push_back(insert(state, std::move(copy), track));
        }
    return copies;
}

std::optional<juce::int64> fitTempoToLoop(ArrangementState& state, int bars, int beatsPerBar, int beatUnit)
{
    const auto length = state.loopEnd - state.loopStart;
    if (length <= 0 || bars <= 0 || beatsPerBar <= 0 || beatUnit <= 0 || state.followsTempo())
        return std::nullopt;
    const auto bar = static_cast<double>(length) / bars;
    const auto bpm = state.sampleRate * 60.0 * beatsPerBar * 4.0 / beatUnit / bar;
    if (bpm < 20.0 || bpm > 300.0)
        return std::nullopt;
    state.bpm = bpm;
    state.beatsPerBar = beatsPerBar;
    state.beatUnit = beatUnit;
    // The loop start on the nearest bar line; nothing may end up before the song start.
    auto earliest = state.loopStart;
    for (const auto& track : state.tracks)
        if (! track.clips.empty())
            earliest = std::min(earliest, track.clips.front().start);
    auto line = std::round(static_cast<double>(state.loopStart) / bar);
    while (static_cast<juce::int64>(std::llround(line * bar)) - state.loopStart + earliest < 0)
        line += 1.0;
    const auto shift = static_cast<juce::int64>(std::llround(line * bar)) - state.loopStart;
    for (auto& track : state.tracks)
        for (auto& clip : track.clips)
            clip.start += shift;
    state.loopStart += shift;
    state.loopEnd += shift;
    if (state.hasExportRange())
    {
        state.exportStart += shift;
        state.exportEnd += shift;
    }
    return shift;
}

void keepLoopOnGrid(ArrangementState& state, const TimeGrid& before)
{
    if (! state.hasLoop())
        return;
    const auto now = TimeGrid::of(state);
    const auto onlyAudio = ! state.followsTempo() && ! state.isBlank();
    if (onlyAudio || (before.samplesPerBar() == now.samplesPerBar() && before.samplesPerQuarter() == now.samplesPerQuarter()))
        return;
    // Whole bars stay whole bars (also in another time signature), else the loop keeps its place in quarter notes.
    for (const auto [unitBefore, unitNow] : { std::make_pair(before.samplesPerBar(), now.samplesPerBar()),
                                              std::make_pair(before.samplesPerQuarter(), now.samplesPerQuarter()),
                                              std::make_pair(before.samplesPerQuarter() / 4.0, now.samplesPerQuarter() / 4.0) })
    {
        const auto start = static_cast<double>(state.loopStart) / unitBefore, end = static_cast<double>(state.loopEnd) / unitBefore;
        const auto onLine = [unitBefore](double units) { return std::abs(units - std::round(units)) * unitBefore < 2.0; };
        if (! onLine(start) || ! onLine(end))
            continue;
        state.loopStart = static_cast<juce::int64>(std::llround(std::round(start) * unitNow));
        state.loopEnd = static_cast<juce::int64>(std::llround(std::round(end) * unitNow));
        return;
    }
}

juce::int64 placeFreeLoop(ArrangementState& state, const std::vector<FreeTake>& takes, juce::int64 length, int bars, juce::int64 position)
{
    const auto bar = static_cast<double>(length) / std::max(1, bars);
    state.bpm = juce::jlimit(20.0, 300.0, state.sampleRate * 60.0 * state.beatsPerBar * 4.0 / state.beatUnit / bar);
    const auto start = static_cast<juce::int64>(std::llround(std::floor(static_cast<double>(std::max<juce::int64>(0, position)) / bar + 1.0e-9) * bar));
    const auto fade = static_cast<juce::int64>(state.sampleRate * 0.003); // no click where the loop turns
    for (const auto& take : takes)
    {
        if (! juce::isPositiveAndBelow(take.trackIndex, static_cast<int>(state.tracks.size())) || take.source == nullptr)
            continue;
        auto clip = makeClip(take.file, take.source, start);
        const auto from = juce::jlimit<juce::int64>(0, std::max<juce::int64>(0, clip.sourceSamples - 1), take.loopStart);
        clip.offset = static_cast<double>(from);
        clip.length = std::min(length, clip.sourceSamples - from);
        clip.name = take.name;
        if (clip.length <= 0)
            continue;
        if (clip.length > fade * 8)
            clip.fadeIn = clip.fadeOut = fade;
        insert(state, std::move(clip), take.trackIndex);
    }
    state.loopEnabled = true;
    state.loopStart = start;
    state.loopEnd = start + length;
    return start;
}

juce::Uuid insert(ArrangementState& state, Clip clip, int trackIndex)
{
    if (! canHold(state, trackIndex, clip))
        return juce::Uuid::null(); // a default-constructed Uuid would be random
    clip.id = juce::Uuid();
    const auto id = clip.id;
    place(state, std::move(clip), trackIndex);
    return id;
}

void place(ArrangementState& state, Clip clip, int trackIndex)
{
    if (! canHold(state, trackIndex, clip))
        return;
    clip.start = std::max<juce::int64>(0, clip.start);
    clampFades(clip);
    const auto id = clip.id;
    auto& track = state.tracks[static_cast<size_t>(trackIndex)];
    track.clips.push_back(std::move(clip));
    resolveOverlaps(track, id);
}

bool moveMany(ArrangementState& state, const std::vector<MoveRequest>& requests)
{
    std::vector<std::pair<Clip, int>> lifted;
    for (const auto& request : requests)
    {
        const auto* clip = state.findClip(request.clipId);
        if (clip == nullptr || ! canHold(state, request.track, *clip))
            continue;
        auto copy = *clip;
        copy.start = request.start;
        remove(state, request.clipId);
        lifted.emplace_back(std::move(copy), request.track);
    }
    for (auto& [clip, track] : lifted)
        place(state, std::move(clip), track);
    return ! lifted.empty();
}
} // namespace edit

juce::ValueTree toValueTree(const ArrangementState& state, const juce::File& projectDirectory)
{
    juce::ValueTree root(apppaths::projectType);
    root.setProperty("version", 1, nullptr);
    root.setProperty("sampleRate", state.sampleRate, nullptr);
    root.setProperty("bpm", state.bpm, nullptr);
    root.setProperty("tempoSet", state.tempoSet, nullptr);
    root.setProperty("beatsPerBar", state.beatsPerBar, nullptr);
    root.setProperty("beatUnit", state.beatUnit, nullptr);
    root.setProperty("loopEnabled", state.loopEnabled, nullptr);
    root.setProperty("loopStart", state.loopStart, nullptr);
    root.setProperty("loopEnd", state.loopEnd, nullptr);
    if (! state.chords.empty())
    {
        juce::ValueTree chords("Chords");
        for (const auto& chord : state.chords)
            chords.appendChild(juce::ValueTree("c").setProperty("bar", chord.bar, nullptr).setProperty("length", chord.length, nullptr)
                                   .setProperty("name", chord.name, nullptr), nullptr);
        root.appendChild(chords, nullptr);
    }
    if (! state.chordSections.empty())
    {
        juce::ValueTree sections("ChordSections");
        for (const auto& section : state.chordSections)
        {
            auto node = juce::ValueTree("s").setProperty("name", section.name, nullptr).setProperty("firstBar", section.firstBar, nullptr)
                            .setProperty("bars", section.bars, nullptr).setProperty("text", section.text, nullptr)
                            .setProperty("key", section.key, nullptr);
            if (section.hasLevel())
                node.setProperty("level", section.level, nullptr).setProperty("levelEnd", section.endLevel(), nullptr);
            sections.appendChild(node, nullptr);
        }
        root.appendChild(sections, nullptr);
    }
    if (state.hasExportRange())
    {
        root.setProperty("exportStart", state.exportStart, nullptr);
        root.setProperty("exportEnd", state.exportEnd, nullptr);
    }
    for (const auto& track : state.tracks)
    {
        juce::ValueTree node("Track");
        node.setProperty("id", track.id.toString(), nullptr);
        node.setProperty("name", track.name, nullptr);
        node.setProperty("colour", track.colour.toString(), nullptr);
        node.setProperty("volumeDb", track.mixer->volumeDb.load(), nullptr);
        node.setProperty("pan", track.mixer->pan.load(), nullptr);
        node.setProperty("muted", track.mixer->muted.load(), nullptr);
        node.setProperty("soloed", track.mixer->soloed.load(), nullptr);
        node.setProperty("armed", track.armed, nullptr);
        node.setProperty("monitorInput", track.monitorInput, nullptr);
        node.setProperty("inputChannel", track.inputChannel, nullptr);
        if (track.isReturn())
            node.setProperty("returnSlot", track.returnSlot, nullptr);
        for (int slot = 0; slot < maximumReturns; ++slot)
            if (const auto send = track.mixer->sendGain[static_cast<size_t>(slot)].load(); send > 0.0f)
                node.setProperty("send" + returnName(slot), send, nullptr);
        if (track.frozen != nullptr)
        {
            juce::ValueTree frozen("Frozen");
            const auto relative = projectDirectory != juce::File() && track.frozen->file.isAChildOf(projectDirectory);
            frozen.setProperty("file", relative ? track.frozen->file.getRelativePathFrom(projectDirectory).replaceCharacter('\\', '/') : track.frozen->file.getFullPathName(), nullptr);
            frozen.setProperty("relative", relative, nullptr);
            frozen.setProperty("signature", track.frozen->signature, nullptr);
            node.addChild(frozen, -1, nullptr);
        }
        if (track.keepLive)
            node.setProperty("keepLive", true, nullptr);
        if (track.originals)
            node.setProperty("originals", true, nullptr);
        if (track.recordedSound.isValid())
        {
            juce::ValueTree recorded("RecordedSound");
            recorded.addChild(track.recordedSound.createCopy(), -1, nullptr);
            node.addChild(recorded, -1, nullptr);
        }
        if (track.drums)
        {
            node.setProperty("drums", true, nullptr);
            if (track.humanise)
                node.setProperty("humanise", true, nullptr);
            juce::ValueTree patterns("Patterns");
            for (const auto& pattern : track.patterns)
                patterns.addChild(pattern.toValueTree(), -1, nullptr);
            node.addChild(patterns, -1, nullptr);
            node.addChild(track.instrument->settings.createCopy(), -1, nullptr);
            if (! track.drumSections.empty())
            {
                juce::ValueTree sections("DrumSections");
                for (const auto& section : track.drumSections)
                    sections.appendChild(juce::ValueTree("s").setProperty("name", section.name, nullptr).setProperty("firstBar", section.firstBar, nullptr)
                                             .setProperty("bars", section.bars, nullptr).setProperty("groove", section.groove, nullptr)
                                             .setProperty("fill", section.fill, nullptr).setProperty("fillEvery", section.fillEvery, nullptr)
                                             .setProperty("crash", section.crash, nullptr), nullptr);
                node.addChild(sections, -1, nullptr);
            }
            if (track.drumFollow)
                node.addChild(juce::ValueTree("DrumFollow").setProperty("genre", track.drumFollow->genre, nullptr)
                                  .setProperty("variant", track.drumFollow->variant, nullptr).setProperty("linked", track.drumFollow->linked, nullptr)
                                  .setProperty("signature", track.drumFollow->signature, nullptr).setProperty("source", track.drumFollow->source, nullptr),
                              -1, nullptr);
        }
        if (track.midi)
        {
            node.setProperty("midi", true, nullptr);
            node.addChild(track.instrument->settings.createCopy(), -1, nullptr);
        }
        if (track.accompaniment)
        {
            const auto& accompaniment = *track.accompaniment;
            juce::ValueTree tree("Accompaniment");
            tree.setProperty("layer", static_cast<int>(accompaniment.style.layer), nullptr);
            tree.setProperty("range", accompaniment.style.range, nullptr);
            tree.setProperty("colour", accompaniment.style.colour, nullptr);
            tree.setProperty("rhythm", accompaniment.style.rhythm, nullptr);
            if (accompaniment.style.take != 0)
                tree.setProperty("take", accompaniment.style.take, nullptr);
            if (accompaniment.style.riff != 0)
                tree.setProperty("riff", accompaniment.style.riff, nullptr);
            tree.setProperty("linked", accompaniment.linked, nullptr);
            tree.setProperty("signature", accompaniment.signature, nullptr);
            node.addChild(tree, -1, nullptr);
        }
        if (track.fx->settings.isValid())
        {
            juce::ValueTree fx("Fx");
            fx.setProperty("enabled", track.fx->enabled.load(), nullptr);
            fx.setProperty("print", track.fx->printWhileRecording.load(), nullptr);
            if (track.fx->makesSound.load())
                fx.setProperty("makesSound", true, nullptr);
            fx.addChild(track.fx->settings.createCopy(), -1, nullptr);
            node.addChild(fx, -1, nullptr);
        }
        for (const auto& clip : track.clips)
        {
            juce::ValueTree c("Clip");
            c.setProperty("id", clip.id.toString(), nullptr);
            c.setProperty("name", clip.name, nullptr);
            const auto relative = projectDirectory != juce::File() && clip.file.isAChildOf(projectDirectory);
            c.setProperty("file", relative ? clip.file.getRelativePathFrom(projectDirectory).replaceCharacter('\\', '/') : clip.file.getFullPathName(), nullptr);
            c.setProperty("relative", relative, nullptr);
            if (clip.hasOriginal())
            {
                const auto dryRelative = projectDirectory != juce::File() && clip.dryFile.isAChildOf(projectDirectory);
                c.setProperty("dryFile", dryRelative ? clip.dryFile.getRelativePathFrom(projectDirectory).replaceCharacter('\\', '/') : clip.dryFile.getFullPathName(), nullptr);
                c.setProperty("dryRelative", dryRelative, nullptr);
                c.setProperty("soundKey", clip.soundKey, nullptr);
            }
            c.setProperty("sourceSamples", clip.sourceSamples, nullptr);
            c.setProperty("start", clip.start, nullptr);
            c.setProperty("length", clip.length, nullptr);
            c.setProperty("offset", clip.offset, nullptr);
            c.setProperty("stretchRatio", clip.stretchRatio, nullptr);
            c.setProperty("pitch", clip.pitchSemitones, nullptr);
            c.setProperty("gainDb", clip.gainDb, nullptr);
            c.setProperty("fadeIn", clip.fadeIn, nullptr);
            c.setProperty("fadeOut", clip.fadeOut, nullptr);
            if (clip.isPattern())
                c.setProperty("pattern", clip.pattern, nullptr);
            if (clip.isMidi())
            {
                juce::ValueTree notes("Notes");
                for (const auto& note : *clip.notes)
                    notes.appendChild(juce::ValueTree("n").setProperty("s", note.start, nullptr).setProperty("l", note.length, nullptr)
                                          .setProperty("p", note.pitch, nullptr).setProperty("v", note.velocity, nullptr), nullptr);
                c.appendChild(notes, nullptr);
            }
            if (clip.hasTakes())
            {
                juce::StringArray takes;
                for (const auto take : clip.takes)
                    takes.add(juce::String(take, 3));
                c.setProperty("takes", takes.joinIntoString(","), nullptr);
                c.setProperty("activeTake", clip.activeTake, nullptr);
            }
            node.addChild(c, -1, nullptr);
        }
        root.addChild(node, -1, nullptr);
    }
    return root;
}

ArrangementState fromValueTree(const juce::ValueTree& root, const juce::File& projectDirectory)
{
    ArrangementState state;
    if (! apppaths::isProject(root))
        return state;
    state.sampleRate = std::max(8000.0, static_cast<double>(root.getProperty("sampleRate", 48000.0)));
    state.bpm = juce::jlimit(20.0, 300.0, static_cast<double>(root.getProperty("bpm", 120.0)));
    state.beatsPerBar = juce::jlimit(1, 16, static_cast<int>(root.getProperty("beatsPerBar", 4)));
    state.beatUnit = juce::jlimit(1, 16, static_cast<int>(root.getProperty("beatUnit", 4)));
    state.tempoSet = root.getProperty("tempoSet", false);
    state.loopEnabled = root.getProperty("loopEnabled", false);
    state.loopStart = static_cast<juce::int64>(root.getProperty("loopStart", 0));
    state.loopEnd = static_cast<juce::int64>(root.getProperty("loopEnd", 0));
    state.exportStart = std::max<juce::int64>(0, static_cast<juce::int64>(root.getProperty("exportStart", 0)));
    state.exportEnd = static_cast<juce::int64>(root.getProperty("exportEnd", 0));
    for (const auto& chord : root.getChildWithName("Chords"))
        edit::setChord(state, static_cast<double>(chord.getProperty("bar", 0.0)), static_cast<double>(chord.getProperty("length", 1.0)),
                       chord.getProperty("name").toString());
    for (const auto& section : root.getChildWithName("ChordSections"))
        state.chordSections.push_back({ section.getProperty("name").toString(), std::max(0, static_cast<int>(section.getProperty("firstBar", 0))),
                                        juce::jlimit(1, 512, static_cast<int>(section.getProperty("bars", 4))), section.getProperty("text").toString(),
                                        section.getProperty("key").toString(),
                                        juce::jlimit(-1.0f, 1.0f, static_cast<float>(section.getProperty("level", -1.0))),
                                        juce::jlimit(-1.0f, 1.0f, static_cast<float>(section.getProperty("levelEnd", -1.0))) });
    for (const auto& node : root)
    {
        if (! node.hasType("Track"))
            continue;
        auto track = edit::makeTrack(state, node.getProperty("name", "Audio").toString());
        if (const juce::Uuid id(node.getProperty("id").toString()); ! id.isNull())
            track.id = id;
        if (node.hasProperty("colour"))
            track.colour = juce::Colour::fromString(node.getProperty("colour").toString());
        track.mixer->volumeDb = static_cast<float>(node.getProperty("volumeDb", 0.0f));
        track.mixer->pan = static_cast<float>(node.getProperty("pan", 0.0f));
        track.mixer->muted = static_cast<bool>(node.getProperty("muted", false));
        track.mixer->soloed = static_cast<bool>(node.getProperty("soloed", false));
        track.armed = node.getProperty("armed", false);
        track.monitorInput = node.getProperty("monitorInput", true);
        track.inputChannel = node.getProperty("inputChannel", -1);
        track.returnSlot = juce::jlimit(-1, maximumReturns - 1, static_cast<int>(node.getProperty("returnSlot", -1)));
        for (int slot = 0; slot < maximumReturns; ++slot)
            track.mixer->sendGain[static_cast<size_t>(slot)] = juce::jlimit(0.0f, 2.0f, static_cast<float>(node.getProperty("send" + returnName(slot), 0.0f)));
        if (const auto frozen = node.getChildWithName("Frozen"); frozen.isValid())
        {
            auto render = std::make_shared<FrozenRender>();
            const auto path = frozen.getProperty("file").toString();
            render->file = static_cast<bool>(frozen.getProperty("relative", false)) ? projectDirectory.getChildFile(path) : juce::File(path);
            render->signature = frozen.getProperty("signature").toString();
            if (render->file.existsAsFile())
                track.frozen = std::move(render);
        }
        track.keepLive = node.getProperty("keepLive", false);
        track.originals = node.getProperty("originals", false);
        if (const auto recorded = node.getChildWithName("RecordedSound"); recorded.isValid() && recorded.getNumChildren() > 0)
            track.recordedSound = recorded.getChild(0).createCopy();
        track.drums = static_cast<bool>(node.getProperty("drums", false));
        track.midi = ! track.drums && static_cast<bool>(node.getProperty("midi", false));
        track.humanise = track.drums && static_cast<bool>(node.getProperty("humanise", false));
        if (track.midi)
        {
            track.instrument->settings = synthInstrumentSettings();
            if (const auto instrument = node.getChildWithName("Instrument"); instrument.isValid())
                track.instrument->settings = instrument.createCopy();
            if (const auto tree = node.getChildWithName("Accompaniment"); tree.isValid())
            {
                Accompaniment accompaniment;
                accompaniment.style.layer = static_cast<AccompanimentStyle::Layer>(juce::jlimit(0, 5, static_cast<int>(tree.getProperty("layer", 0))));
                accompaniment.style.range = juce::jlimit(0, 2, static_cast<int>(tree.getProperty("range", 1)));
                accompaniment.style.colour = juce::jlimit(0, 2, static_cast<int>(tree.getProperty("colour", 1)));
                accompaniment.style.rhythm = juce::jlimit(0, 2, static_cast<int>(tree.getProperty("rhythm", 1)));
                accompaniment.style.take = juce::jlimit(0, 7, static_cast<int>(tree.getProperty("take", 0)));
                accompaniment.style.riff = juce::jlimit(0, 4, static_cast<int>(tree.getProperty("riff", 0)));
                accompaniment.linked = tree.getProperty("linked", true);
                accompaniment.signature = tree.getProperty("signature").toString();
                track.accompaniment = accompaniment;
            }
        }
        if (track.drums)
        {
            for (const auto& pattern : node.getChildWithName("Patterns"))
                track.patterns.push_back(DrumPattern::fromValueTree(pattern));
            if (track.patterns.empty())
                track.patterns = defaultDrumPatterns();
            for (const auto& section : node.getChildWithName("DrumSections"))
                track.drumSections.push_back({ section.getProperty("name").toString(), std::max(0, static_cast<int>(section.getProperty("firstBar", 0))),
                                               juce::jlimit(1, 1024, static_cast<int>(section.getProperty("bars", 8))), section.getProperty("groove").toString(),
                                               section.getProperty("fill").toString(), static_cast<int>(section.getProperty("fillEvery", 0)),
                                               static_cast<bool>(section.getProperty("crash", true)) });
            if (const auto instrument = node.getChildWithName("Instrument"); instrument.isValid())
                track.instrument->settings = instrument.createCopy();
            if (const auto follow = node.getChildWithName("DrumFollow"); follow.isValid())
                track.drumFollow = DrumFollow { follow.getProperty("genre").toString(), static_cast<int>(follow.getProperty("variant", 0)),
                                                static_cast<bool>(follow.getProperty("linked", true)), follow.getProperty("signature").toString(),
                                                follow.getProperty("source").toString() };
        }
        if (const auto fx = node.getChildWithName("Fx"); fx.isValid() && fx.getNumChildren() > 0)
        {
            track.fx->enabled = static_cast<bool>(fx.getProperty("enabled", false));
            track.fx->printWhileRecording = static_cast<bool>(fx.getProperty("print", false));
            track.fx->makesSound = static_cast<bool>(fx.getProperty("makesSound", false));
            track.fx->settings = fx.getChild(0).createCopy();
        }
        for (const auto& c : node)
        {
            if (! c.hasType("Clip"))
                continue;
            Clip clip;
            if (const juce::Uuid id(c.getProperty("id").toString()); ! id.isNull())
                clip.id = id;
            clip.name = c.getProperty("name").toString();
            const auto path = c.getProperty("file").toString();
            clip.file = static_cast<bool>(c.getProperty("relative", false)) ? projectDirectory.getChildFile(path) : juce::File(path);
            if (const auto dryPath = c.getProperty("dryFile").toString(); dryPath.isNotEmpty())
            {
                clip.dryFile = static_cast<bool>(c.getProperty("dryRelative", false)) ? projectDirectory.getChildFile(dryPath) : juce::File(dryPath);
                clip.soundKey = c.getProperty("soundKey").toString();
            }
            clip.sourceSamples = static_cast<juce::int64>(c.getProperty("sourceSamples", 0));
            clip.start = static_cast<juce::int64>(c.getProperty("start", 0));
            clip.length = static_cast<juce::int64>(c.getProperty("length", 0));
            clip.offset = c.getProperty("offset", 0.0);
            clip.stretchRatio = clampRatio(c.getProperty("stretchRatio", 1.0));
            clip.pitchSemitones = c.getProperty("pitch", 0.0);
            clip.gainDb = static_cast<float>(c.getProperty("gainDb", 0.0f));
            clip.fadeIn = static_cast<juce::int64>(c.getProperty("fadeIn", 0));
            clip.fadeOut = static_cast<juce::int64>(c.getProperty("fadeOut", 0));
            clip.pattern = c.getProperty("pattern", -1);
            for (const auto& take : juce::StringArray::fromTokens(c.getProperty("takes").toString(), ",", {}))
                clip.takes.push_back(take.getDoubleValue());
            clip.activeTake = juce::jlimit(0, std::max(0, static_cast<int>(clip.takes.size()) - 1), static_cast<int>(c.getProperty("activeTake", 0)));
            if (clip.takes.size() < 2)
                clip.takes.clear();
            if (const auto notes = c.getChildWithName("Notes"); notes.isValid() && ! clip.isPattern())
            {
                MidiNotes read;
                for (const auto& n : notes)
                {
                    MidiNote note;
                    note.start = std::max(0.0, static_cast<double>(n.getProperty("s", 0.0)));
                    note.length = std::max(1.0 / 64.0, static_cast<double>(n.getProperty("l", 1.0)));
                    note.pitch = juce::jlimit(0, 127, static_cast<int>(n.getProperty("p", 60)));
                    note.velocity = juce::jlimit(1, 127, static_cast<int>(n.getProperty("v", 100)));
                    read.push_back(note);
                }
                std::stable_sort(read.begin(), read.end(), [](const MidiNote& a, const MidiNote& b) { return a.start < b.start; });
                clip.notes = std::make_shared<const MidiNotes>(std::move(read));
            }
            if (clip.isGenerated())
            {
                clip.sourceSamples = Clip::patternSourceSamples;
                clip.stretchRatio = 1.0;
                clip.file = juce::File();
            }
            if (clip.length > 0)
                track.clips.push_back(std::move(clip));
        }
        edit::sortClips(track);
        if (track.isReturn() && (state.returnTrackIndex(track.returnSlot) >= 0 || track.hasInstrument()))
            track.returnSlot = -1; // a damaged file must not create two returns for one slot
        if (track.isReturn())
            track.clips.clear();
        edit::addTrack(state, std::move(track));
    }
    return state;
}

void changeSampleRate(ArrangementState& state, double newRate)
{
    if (newRate <= 0.0 || std::abs(newRate - state.sampleRate) < epsilon)
        return;
    const auto factor = newRate / state.sampleRate;
    const auto scale = [factor](juce::int64 value) { return static_cast<juce::int64>(std::llround(static_cast<double>(value) * factor)); };
    for (auto& track : state.tracks)
        for (auto& clip : track.clips)
        {
            clip.start = scale(clip.start);
            clip.length = scale(clip.length);
            clip.fadeIn = scale(clip.fadeIn);
            clip.fadeOut = scale(clip.fadeOut);
            if (! clip.isGenerated())
                clip.sourceSamples = scale(clip.sourceSamples);
            clip.offset *= factor;
            clip.source.reset();
            clip.stretched.reset();
            clip.dry.reset();
            clip.dryStretched.reset();
        }
    state.loopStart = scale(state.loopStart);
    state.loopEnd = scale(state.loopEnd);
    state.exportStart = scale(state.exportStart);
    state.exportEnd = scale(state.exportEnd);
    state.sampleRate = newRate;
}
} // namespace daw
