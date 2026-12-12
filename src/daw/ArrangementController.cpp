#include "ArrangementController.h"

#include "Accompaniment.h"
#include "config/AppPaths.h"

#include <algorithm>
#include <cmath>

#include "AudioCodecs.h"
#include "DawText.h"
#include "DrumStyles.h"
#include "GuitarSampler.h"
#include "Harmony.h"
#include "Organ.h"
#include "Synth.h"

namespace daw
{
namespace
{
constexpr size_t undoLimit = 100;

juce::File uniqueFile(const juce::File& directory, const juce::String& stem, const juce::String& extension)
{
    const auto safe = juce::File::createLegalFileName(stem).trim();
    return directory.getNonexistentChildFile(safe.isEmpty() ? "Audio" : safe, extension, false);
}

constexpr int offlineBlock = 8192;

// Tells recordings made with different sounds apart.
juce::String soundKeyOf(const juce::ValueTree& sound)
{
    return sound.isValid() ? juce::String::toHexString(sound.toXmlString(juce::XmlElement::TextFormat().singleLine()).hashCode64()) : juce::String();
}

// Renders [from, to) block by block and hands each block to write.
bool renderRange(const ArrangementEngine::Snapshot& snapshot, const ArrangementEngine::OfflineRender& options, juce::int64 from, juce::int64 to,
                 float gain, const std::function<bool(const float* const*, int)>& write)
{
    juce::AudioBuffer<float> block(2, offlineBlock), scratch;
    for (auto position = from; position < to; position += offlineBlock)
    {
        const auto count = static_cast<int>(std::min<juce::int64>(offlineBlock, to - position));
        ArrangementEngine::renderOffline(snapshot, position, count, block.getWritePointer(0), block.getWritePointer(1), scratch, options);
        block.applyGain(0, count, gain);
        if (! write(block.getArrayOfReadPointers(), count))
            return false;
    }
    return true;
}

// Runs a function on the message thread and waits for it (from a worker thread).
void onMessageThread(std::function<void()> function)
{
    auto done = std::make_shared<juce::WaitableEvent>();
    juce::MessageManager::callAsync([function = std::move(function), done] { function(); done->signal(); });
    done->wait(10000);
}
} // namespace

// An automatic freeze in the background. Unlike a freeze asked for by hand it
// must never be heard: it runs only while the transport rests and lets go of
// the chain as soon as that is needed again.
struct ArrangementController::IdleFreeze
{
    juce::Uuid track;
    juce::String signature;
    juce::File file;
    std::set<juce::Uuid> detached;
    std::atomic<bool> cancel { false };
    juce::WaitableEvent rendered { true }; // the render thread is done with the chain and the file
    bool settled = false;                  // message thread: the chain is back in live playback
};

ArrangementController::ArrangementController(ArrangementEngine& engineToUse, juce::AudioDeviceManager& deviceManager, std::function<int()> rigLatencySamples)
    : audio(engineToUse),
      devices(deviceManager),
      rigLatency(std::move(rigLatencySamples)),
      stretcher([this](AudioDataPtr source, double ratio, double pitch, AudioDataPtr rendered) { assignRender(source, ratio, pitch, rendered); })
{
    newProject();
    startTimerHz(15);
}

ArrangementController::~ArrangementController()
{
    stopTimer();
    onChanged = nullptr; // the views may be gone already
    onMessage = nullptr;
    cancelIdleFreeze();
    alive.reset();
    if (audio.isRecording())
        audio.stopRecording();
    loader.removeAllJobs(true, 30000);
}

//==============================================================================
void ArrangementController::forEachState(const std::function<void(ArrangementState&)>& visit)
{
    visit(current);
    for (auto& state : undoStack) visit(state);
    for (auto& state : redoStack) visit(state);
    if (gestureOrigin != nullptr) visit(*gestureOrigin);
}

namespace
{
auto loopOf(const ArrangementState& state) { return std::make_tuple(state.loopEnabled, state.loopStart, state.loopEnd); }
void setLoopOf(ArrangementState& state, const std::tuple<bool, juce::int64, juce::int64>& loop)
{
    std::tie(state.loopEnabled, state.loopStart, state.loopEnd) = loop;
}
} // namespace

void ArrangementController::pushUndo(ArrangementState before, const juce::String& description)
{
    undoMovesLoop.push_back(loopOf(before) != loopOf(current) ? 1 : 0);
    undoStack.push_back(std::move(before));
    undoNames.push_back(description);
    if (undoStack.size() > undoLimit)
    {
        undoStack.erase(undoStack.begin());
        undoNames.erase(undoNames.begin());
        undoMovesLoop.erase(undoMovesLoop.begin());
    }
    redoStack.clear();
    redoNames.clear();
    redoMovesLoop.clear();
}

void ArrangementController::perform(const juce::String& description, const std::function<void(ArrangementState&)>& change)
{
    if (gestureOrigin != nullptr)
        cancelGesture();
    auto before = current;
    change(current);
    accompaniment::update(current);
    pushUndo(std::move(before), description);
    afterChange(true);
}

void ArrangementController::modify(const std::function<void(ArrangementState&)>& change)
{
    change(current);
    afterChange(true);
}

void ArrangementController::beginGesture()
{
    gestureOrigin = std::make_unique<ArrangementState>(current);
}

void ArrangementController::updateGesture(const std::function<void(ArrangementState&)>& change)
{
    if (gestureOrigin == nullptr)
        return;
    current = *gestureOrigin;
    change(current);
    afterChange(false);
}

void ArrangementController::endGesture(const juce::String& description)
{
    if (gestureOrigin == nullptr)
        return;
    accompaniment::update(current);
    pushUndo(std::move(*gestureOrigin), description);
    gestureOrigin.reset();
    afterChange(true);
}

void ArrangementController::cancelGesture()
{
    if (gestureOrigin == nullptr)
        return;
    current = std::move(*gestureOrigin);
    gestureOrigin.reset();
    afterChange(true);
}

bool ArrangementController::undo()
{
    if (undoStack.empty() || gestureOrigin != nullptr)
        return false;
    // The loop is not part of the history: it stays, unless this step moved it.
    const auto loop = loopOf(current);
    const auto movesLoop = undoMovesLoop.back();
    redoStack.push_back(std::move(current));
    redoNames.push_back(undoNames.back());
    redoMovesLoop.push_back(movesLoop);
    current = std::move(undoStack.back());
    if (! movesLoop)
        setLoopOf(current, loop);
    undoStack.pop_back();
    undoMovesLoop.pop_back();
    message(text("Rückgängig: ") + undoNames.back());
    undoNames.pop_back();
    afterChange(true);
    return true;
}

bool ArrangementController::redo()
{
    if (redoStack.empty() || gestureOrigin != nullptr)
        return false;
    const auto loop = loopOf(current);
    const auto movesLoop = redoMovesLoop.back();
    undoStack.push_back(std::move(current));
    undoNames.push_back(redoNames.back());
    undoMovesLoop.push_back(movesLoop);
    current = std::move(redoStack.back());
    if (! movesLoop)
        setLoopOf(current, loop);
    redoStack.pop_back();
    redoMovesLoop.pop_back();
    message("Wiederholen: " + redoNames.back());
    redoNames.pop_back();
    afterChange(true);
    return true;
}

void ArrangementController::afterChange(bool structural)
{
    dirty = true;
    lastBusy = juce::Time::getMillisecondCounter();
    checkIdleFreeze();
    syncEngine();
    ensureInstruments();
    publish();
    if (structural)
    {
        ensureSources();
        ensureRenders();
    }
    reportThawedTracks();
    if (onChanged)
        onChanged();
}

void ArrangementController::publish()
{
    audio.publish(ArrangementEngine::buildSnapshot(current, &detachedFx, recordingLive ? ArrangementEngine::ArmedTracks::liveRecording
                                                                                       : ArrangementEngine::ArmedTracks::liveInput));
}

void ArrangementController::syncEngine()
{
    audio.setTempo(current.bpm, current.beatsPerBar, current.beatUnit);
    audio.setLoop(current.loopEnabled, current.loopStart, current.loopEnd);
}

//==============================================================================
void ArrangementController::loadAsync(const juce::File& file, std::function<void(AudioDataPtr, juce::String)> done)
{
    const auto rate = current.sampleRate;
    ++loadsInFlight;
    std::weak_ptr<bool> weakAlive = alive;
    loader.addJob([this, file, rate, done, weakAlive]
    {
        juce::String error;
        std::shared_ptr<const AudioData> data = loadAudioFile(file, rate, error);
        juce::MessageManager::callAsync([this, data, error, done, weakAlive]
        {
            if (weakAlive.expired())
                return;
            --loadsInFlight;
            done(data, error);
        });
    });
}

void ArrangementController::ensureSources()
{
    std::vector<juce::File> missing;
    for (const auto& track : current.tracks)
        for (const auto& clip : track.clips)
            if (clip.source == nullptr && clip.file != juce::File())
            {
                const auto key = clip.file.getFullPathName();
                if (const auto cached = loadedFiles[key].lock())
                {
                    juce::MessageManager::callAsync([this, file = clip.file, cached, weakAlive = std::weak_ptr<bool>(alive)]
                    {
                        if (! weakAlive.expired())
                            assignSource(file, cached);
                    });
                    continue;
                }
                if (! loading[key] && std::find(missing.begin(), missing.end(), clip.file) == missing.end())
                    missing.push_back(clip.file);
            }

    // The dry originals are loaded only where they play: on thawed tracks and for re-amping.
    for (const auto& track : current.tracks)
        if (current.usesOriginals(track))
            for (const auto& clip : track.clips)
                if (clip.hasOriginal() && clip.dry == nullptr)
                {
                    const auto& file = clip.dryFile;
                    if (const auto cached = loadedFiles[file.getFullPathName()].lock())
                        juce::MessageManager::callAsync([this, file, cached, weakAlive = std::weak_ptr<bool>(alive)]
                        {
                            if (! weakAlive.expired())
                                assignSource(file, cached);
                        });
                    else if (! loading[file.getFullPathName()] && std::find(missing.begin(), missing.end(), file) == missing.end())
                        missing.push_back(file);
                }

    for (const auto& track : current.tracks)
        if (track.frozen != nullptr && track.frozen->data == nullptr && track.frozen->file.existsAsFile())
        {
            const auto& file = track.frozen->file;
            if (const auto cached = loadedFiles[file.getFullPathName()].lock())
                juce::MessageManager::callAsync([this, file, cached, weakAlive = std::weak_ptr<bool>(alive)]
                {
                    if (! weakAlive.expired())
                        assignSource(file, cached);
                });
            else if (! loading[file.getFullPathName()] && std::find(missing.begin(), missing.end(), file) == missing.end())
                missing.push_back(file);
        }

    for (const auto& file : missing)
    {
        loading[file.getFullPathName()] = true;
        loadAsync(file, [this, file](AudioDataPtr data, juce::String error)
        {
            loading.erase(file.getFullPathName());
            if (data == nullptr)
            {
                message(error);
                return;
            }
            assignSource(file, data);
        });
    }
}

void ArrangementController::assignSource(const juce::File& file, const AudioDataPtr& data)
{
    loadedFiles[file.getFullPathName()] = data;
    bool changed = false;
    forEachState([&](ArrangementState& state)
    {
        for (auto& track : state.tracks)
            if (track.frozen != nullptr && track.frozen->file == file && track.frozen->data == nullptr
                && std::abs(data->sampleRate - state.sampleRate) < 1.0e-6)
            {
                auto loaded = std::make_shared<FrozenRender>(*track.frozen);
                loaded->data = data;
                track.frozen = std::move(loaded);
                changed = true;
            }
    });
    forEachState([&](ArrangementState& state)
    {
        for (auto& track : state.tracks)
            for (auto& clip : track.clips)
            {
                if (clip.file == file && clip.source == nullptr && std::abs(data->sampleRate - state.sampleRate) < 1.0e-6)
                {
                    clip.source = data;
                    clip.sourceSamples = data->length();
                    clip.length = std::max<juce::int64>(1, std::min(clip.length, clip.maximumLength()));
                    changed = true;
                }
                if (clip.dryFile == file && clip.dry == nullptr && std::abs(data->sampleRate - state.sampleRate) < 1.0e-6)
                {
                    clip.dry = data;
                    changed = true;
                }
            }
    });
    if (! changed)
        return;
    publish();
    ensureRenders();
    if (onChanged)
        onChanged();
}

void ArrangementController::ensureRenders()
{
    // A render of this source made for another clip (e.g. after a split or undo), else it is asked for.
    const auto renderOf = [this](const AudioDataPtr& source, double ratio, double pitch)
    {
        AudioDataPtr existing;
        const auto fits = [&](double otherRatio, double otherPitch) { return std::abs(otherRatio - ratio) < 1.0e-9 && std::abs(otherPitch - pitch) < 1.0e-9; };
        forEachState([&](ArrangementState& state)
        {
            for (const auto& t : state.tracks)
                for (const auto& other : t.clips)
                {
                    if (existing == nullptr && other.source == source && other.stretched != nullptr && fits(other.renderedRatio, other.renderedPitch))
                        existing = other.stretched;
                    if (existing == nullptr && other.dry == source && other.dryStretched != nullptr && fits(other.dryRenderedRatio, other.dryRenderedPitch))
                        existing = other.dryStretched;
                }
        });
        if (existing == nullptr)
            stretcher.request(source, ratio, pitch);
        return existing;
    };
    for (auto& track : current.tracks)
    {
        const auto originals = current.usesOriginals(track);
        for (auto& clip : track.clips)
        {
            if (clip.source != nullptr && clip.needsStretch() && ! clip.hasCurrentRender())
                if (const auto existing = renderOf(clip.source, clip.stretchRatio, clip.pitchSemitones))
                {
                    clip.stretched = existing;
                    clip.renderedRatio = clip.stretchRatio;
                    clip.renderedPitch = clip.pitchSemitones;
                }
            if (originals && clip.dry != nullptr && clip.needsStretch() && ! clip.hasCurrentDryRender())
                if (const auto existing = renderOf(clip.dry, clip.stretchRatio, clip.pitchSemitones))
                {
                    clip.dryStretched = existing;
                    clip.dryRenderedRatio = clip.stretchRatio;
                    clip.dryRenderedPitch = clip.pitchSemitones;
                }
        }
    }
    publish();
    stretcher.cancelUnwanted([this](const AudioData* source, double ratio, double pitch)
    {
        for (const auto& track : current.tracks)
            for (const auto& clip : track.clips)
                if ((clip.source.get() == source || clip.dry.get() == source)
                    && std::abs(clip.stretchRatio - ratio) < 1.0e-9 && std::abs(clip.pitchSemitones - pitch) < 1.0e-9)
                    return true;
        return false;
    });
}

void ArrangementController::assignRender(const AudioDataPtr& source, double ratio, double pitch, const AudioDataPtr& rendered)
{
    forEachState([&](ArrangementState& state)
    {
        for (auto& track : state.tracks)
            for (auto& clip : track.clips)
            {
                if (std::abs(clip.stretchRatio - ratio) >= 1.0e-9 || std::abs(clip.pitchSemitones - pitch) >= 1.0e-9)
                    continue;
                if (clip.source == source)
                {
                    clip.stretched = rendered;
                    clip.renderedRatio = ratio;
                    clip.renderedPitch = pitch;
                }
                if (clip.dry == source)
                {
                    clip.dryStretched = rendered;
                    clip.dryRenderedRatio = ratio;
                    clip.dryRenderedPitch = pitch;
                }
            }
    });
    publish();
    if (onChanged)
        onChanged();
}

//==============================================================================
juce::Uuid ArrangementController::addTrack(const juce::String& name, int inputChannel)
{
    juce::Uuid id;
    perform("Spur erstellen", [&](ArrangementState& state)
    {
        auto track = edit::makeTrack(state, name.isNotEmpty() ? name : "Audio " + juce::String(state.firstReturnIndex() + 1));
        track.inputChannel = inputChannel;
        id = track.id;
        edit::addTrack(state, std::move(track));
    });
    return id;
}

void ArrangementController::removeTrack(const juce::Uuid& id)
{
    perform(text("Spur löschen"), [&](ArrangementState& state)
    {
        state.tracks.erase(std::remove_if(state.tracks.begin(), state.tracks.end(), [&](const Track& t) { return t.id == id; }), state.tracks.end());
    });
}

void ArrangementController::setTrackFxHandlers(FxFactory factory, FxConfigurator configurator)
{
    fxFactory = std::move(factory);
    fxConfigurator = std::move(configurator);
    instantiateFx();
}

std::shared_ptr<TrackProcessor> ArrangementController::createProcessor(const juce::ValueTree& settings)
{
    if (! fxFactory)
        return {};
    auto processor = fxFactory();
    if (processor == nullptr)
        return {};
    const auto rate = audio.preparedSampleRate() > 0.0 ? audio.preparedSampleRate() : current.sampleRate;
    processor->prepare(rate, audio.maximumBlockSize()); // not yet visible to the audio thread
    if (fxConfigurator)
        fxConfigurator(*processor, settings);
    return processor;
}

void ArrangementController::instantiateFx()
{
    for (auto& track : current.tracks)
        if (track.fx->processor == nullptr && track.fx->settings.isValid())
            track.fx->processor = createProcessor(track.fx->settings);
    publish();
}

void ArrangementController::setTrackFx(const juce::Uuid& trackId, const juce::ValueTree& settings, bool enabled, bool print)
{
    auto* track = current.findTrack(trackId);
    if (track == nullptr)
        return;
    cancelIdleFreeze(); // its render may be using this chain
    lastBusy = juce::Time::getMillisecondCounter();
    auto& fx = *track->fx;
    fx.settings = settings.createCopy();
    if (fx.processor == nullptr)
        fx.processor = createProcessor(fx.settings);
    else if (fxConfigurator)
        fxConfigurator(*fx.processor, fx.settings);
    fx.enabled = enabled && fx.processor != nullptr;
    fx.printWhileRecording = print;
    dirty = true;
    publish();
    ensureSources(); // the chain decides whether a track's originals play
    ensureRenders();
    reportThawedTracks();
    if (onChanged)
        onChanged();
}

//==============================================================================
juce::Uuid ArrangementController::addReturnTrack()
{
    auto track = edit::makeReturnTrack(current);
    if (! track)
    {
        message(text("Alle vier Return-Spuren (A–D) sind schon angelegt."));
        return juce::Uuid::null();
    }
    const auto id = track->id;
    const auto slot = track->returnSlot;
    perform("Return-Spur erstellen", [&](ArrangementState& state) { edit::addTrack(state, *track); });
    if (returnDefaults)
        setTrackFx(id, returnDefaults(slot), true, false);
    message(text("Return ") + returnName(slot) + text(" angelegt – mit den SEND-Reglern der Spuren beschicken."));
    return id;
}

void ArrangementController::setSend(const juce::Uuid& trackId, int slot, float gain)
{
    auto* track = current.findTrack(trackId);
    if (track == nullptr || track->isReturn() || slot < 0 || slot >= maximumReturns)
        return;
    track->mixer->sendGain[static_cast<size_t>(slot)] = juce::jlimit(0.0f, 2.0f, gain);
    dirty = true;
    if (onChanged)
        onChanged();
}

bool ArrangementController::isTrackFrozen(const juce::Uuid& trackId) const
{
    const auto* track = current.findTrack(trackId);
    return track != nullptr && (track->isFrozen(current) || track->restsOnPrints());
}

void ArrangementController::reportThawedTracks()
{
    std::set<juce::Uuid> now;
    for (const auto& track : current.tracks)
        if (track.isFrozen(current))
            now.insert(track.id);
    for (const auto& id : frozenBefore)
        if (now.count(id) == 0)
            if (const auto* track = current.findTrack(id); track != nullptr && track->frozen != nullptr
                                                           && ! (autoFreeze && track->playsThroughChain() && ! track->keepLive)) // that one freezes again by itself
                message(text("Spur \"") + track->name + text("\" ist aufgetaut, weil sie bearbeitet wurde (erneut einfrieren spart wieder Rechenleistung)."));
    frozenBefore = std::move(now);
}

void ArrangementController::detachFx(const std::set<juce::Uuid>& tracks)
{
    for (const auto& id : tracks)
        detachedFx.insert(id);
    publish();
    audio.waitForAudioCallbacks();
    // Exclusive now: start the offline render from a clean state.
    const auto rate = audio.preparedSampleRate() > 0.0 ? audio.preparedSampleRate() : current.sampleRate;
    for (const auto& id : tracks)
        if (const auto* track = current.findTrack(id); track != nullptr && track->fx->processor != nullptr)
            track->fx->processor->prepare(rate, audio.maximumBlockSize());
}

void ArrangementController::reattachFx(const std::set<juce::Uuid>& tracks)
{
    const auto rate = audio.preparedSampleRate() > 0.0 ? audio.preparedSampleRate() : current.sampleRate;
    for (const auto& id : tracks)
    {
        detachedFx.erase(id);
        // Clear tails left by the offline render before the chain plays live again.
        if (const auto* track = current.findTrack(id); track != nullptr && track->fx->processor != nullptr)
            track->fx->processor->prepare(rate, audio.maximumBlockSize());
    }
    publish();
}

bool ArrangementController::startFreeze(const juce::Uuid& trackId, std::function<void(std::shared_ptr<const FrozenRender>)> done,
                                        std::shared_ptr<IdleFreeze> idle)
{
    const auto refuse = [&](const char* why)
    {
        if (idle == nullptr)
            message(text(why));
        return false;
    };
    if (idle == nullptr)
        cancelIdleFreeze(); // a freeze asked for by hand goes first
    const auto index = current.trackIndex(trackId);
    if (index < 0)
        return false;
    const auto& track = current.tracks[static_cast<size_t>(index)];
    if (track.isReturn())
        return refuse("Return-Spuren lassen sich nicht einfrieren.");
    if (freezing.count(trackId) > 0 || exporting || audio.isRecording())
        return refuse("Einfrieren ist gerade nicht möglich (Aufnahme, Export oder Einfrieren läuft).");
    if (track.clips.empty())
        return refuse("Die Spur ist leer – nichts einzufrieren.");
    for (const auto& clip : track.clips)
        if (! clip.isGenerated() && (clip.source == nullptr || isRendering(clip)))
            return refuse("Einfrieren noch nicht möglich: Audio wird noch geladen oder per Rubber Band berechnet.");
    if (track.playsOriginals())
        for (const auto& clip : track.clips)
            if (clip.hasOriginal() && (clip.dry == nullptr || (clip.needsStretch() && ! clip.hasCurrentDryRender())))
                return refuse("Einfrieren noch nicht möglich: Audio wird noch geladen oder per Rubber Band berechnet.");

    const auto signature = freezeSignature(track, current);
    const auto chain = track.fx->processor != nullptr && track.fx->enabled.load() && ! track.fx->printWhileRecording.load()
                    && ! track.printsCarryChain();
    // Room for reverb/delay tails and ringing drum hits after the last clip.
    const auto tail = static_cast<juce::int64>(current.sampleRate * (chain ? 4.0 : track.midi ? 3.0 : track.drums ? 2.0 : 0.0));
    const auto end = track.contentEnd() + tail;
    const auto rate = current.sampleRate;
    const auto file = uniqueFile(audioDirectory().getChildFile("Freeze"), track.name + " (eingefroren)", ".wav");
    std::vector<std::shared_ptr<TrackInstrument>> copies(current.tracks.size());
    if (track.hasInstrument() && track.instrument->instrument != nullptr)
        if ((copies[static_cast<size_t>(index)] = track.instrument->instrument->createOfflineCopy()) != nullptr)
            copies[static_cast<size_t>(index)]->prepare(rate, offlineBlock);

    freezing.insert(trackId);
    std::set<juce::Uuid> detached;
    if (chain)
        detached.insert(trackId);
    detachFx(detached);
    auto snapshot = ArrangementEngine::buildSnapshot(current);
    ArrangementEngine::OfflineRender options;
    options.onlyTrack = index;
    options.preFader = true;
    options.useProcessors = true;
    options.processorBlock = audio.maximumBlockSize();
    if (idle != nullptr)
    {
        idle->track = trackId;
        idle->signature = signature;
        idle->file = file;
        idle->detached = detached;
    }
    else
        message(text("Friere \"") + track.name + text("\" ein …"));
    if (onChanged) onChanged();

    ++loadsInFlight;
    std::weak_ptr<bool> weakAlive = alive;
    juce::Thread::launch(idle != nullptr ? juce::Thread::Priority::low : juce::Thread::Priority::normal,
                         [this, snapshot, options, copies, file, rate, end, signature, trackId, detached, done, weakAlive, idle]
    {
        std::vector<TrackInstrument*> instruments;
        for (const auto& copy : copies)
            instruments.push_back(copy.get());
        auto withInstruments = options;
        withInstruments.instruments = &instruments;
        auto result = juce::Result::ok();
        file.getParentDirectory().createDirectory();
        // A chain prepared a moment ago may still be loading: a model chosen just now, a
        // project just opened, the NAM pedal (it loads anew on every prepare). Rendering
        // now would freeze the sound without them.
        if (const auto* chain = snapshot->tracks[static_cast<size_t>(options.onlyTrack)].processor)
            for (int waited = 0; chain->isLoading() && waited < 3000 && ! (idle != nullptr && idle->cancel.load()); ++waited)
                juce::Thread::sleep(5);
        {
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::OutputStream> stream(file.createOutputStream());
            const auto format = juce::AudioFormatWriterOptions {}.withSampleRate(rate).withNumChannels(2).withBitsPerSample(32)
                                    .withSampleFormat(juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);
            auto writer = stream != nullptr ? wav.createWriterFor(stream, format) : nullptr;
            if (writer == nullptr)
                result = juce::Result::fail("Datei kann nicht angelegt werden: " + file.getFullPathName());
            else if (! renderRange(*snapshot, withInstruments, 0, end, 1.0f,
                                   [&writer, &idle](const float* const* channels, int count)
                                   {
                                       return ! (idle != nullptr && idle->cancel.load()) && writer->writeFromFloatArrays(channels, 2, count);
                                   }))
                result = juce::Result::fail("Schreibfehler beim Einfrieren: " + file.getFullPathName());
        }
        if (idle != nullptr)
            idle->rendered.signal();
        juce::MessageManager::callAsync([this, result, file, signature, trackId, detached, done, weakAlive, idle]
        {
            if (weakAlive.expired())
                return;
            const auto cancelled = idle != nullptr && idle->cancel.load();
            if (idle != nullptr)
            {
                if (idle->settled)
                    return; // cancelIdleFreeze() has put the chain back and tidied up
                idle->settled = true;
            }
            --loadsInFlight;
            reattachFx(detached);
            if (result.failed() || cancelled)
            {
                freezing.erase(trackId);
                file.deleteFile();
                if (idle != nullptr && idleFreeze == idle)
                    idleFreeze.reset();
                if (! cancelled)
                {
                    if (idle != nullptr)
                        autoFreezeFailed[trackId] = signature; // not again until the track changes
                    message(result.getErrorMessage());
                }
                if (onChanged) onChanged();
                return;
            }
            loadAsync(file, [this, file, signature, trackId, done, idle](AudioDataPtr data, juce::String error)
            {
                freezing.erase(trackId);
                if (idle != nullptr && idleFreeze == idle)
                    idleFreeze.reset();
                if (data == nullptr)
                {
                    if (idle != nullptr)
                        autoFreezeFailed[trackId] = signature;
                    message(error);
                    if (onChanged) onChanged();
                    return;
                }
                loadedFiles[file.getFullPathName()] = data;
                auto render = std::make_shared<FrozenRender>();
                render->file = file;
                render->data = data;
                render->signature = signature;
                done(render);
            });
        });
    });
    return true;
}

void ArrangementController::setAutoFreeze(bool enabled)
{
    autoFreeze = enabled;
    if (! enabled)
        cancelIdleFreeze();
}

void ArrangementController::autoFreezeTick()
{
    const auto now = juce::Time::getMillisecondCounter();
    if (audio.isPlaying() || audio.isRecording() || gestureOrigin != nullptr || exporting)
        lastBusy = now;
    if (! autoFreeze || idleFreeze != nullptr || ! freezing.empty() || now - lastBusy < autoFreezeDelayMs)
        return;
    for (const auto& track : current.tracks)
    {
        if (! track.playsThroughChain() || track.keepLive || track.monitorsInput() || track.isFrozen(current))
            continue;
        const auto id = track.id;
        if (const auto failed = autoFreezeFailed.find(id); failed != autoFreezeFailed.end())
        {
            if (failed->second == freezeSignature(track, current))
                continue;
            autoFreezeFailed.erase(failed);
        }
        auto job = std::make_shared<IdleFreeze>();
        const auto started = startFreeze(id, [this, id](std::shared_ptr<const FrozenRender> render)
        {
            const auto* frozenTrack = current.findTrack(id);
            if (frozenTrack == nullptr || freezeSignature(*frozenTrack, current) != render->signature)
            {
                // Edited in the meantime: the render is of no use.
                loadedFiles.erase(render->file.getFullPathName());
                render->file.deleteFile();
                return;
            }
            const auto replaced = frozenTrack->frozen;
            // No undo step of its own: undoing a take must not stop at its freeze.
            modify([&](ArrangementState& state)
            {
                if (auto* target = state.findTrack(id))
                    target->frozen = render;
            });
            if (replaced != nullptr && replaced->file != render->file)
                dropRender(id, replaced);
        }, job);
        if (started)
        {
            idleFreeze = std::move(job);
            return;
        }
    }
}

void ArrangementController::cancelIdleFreeze()
{
    const auto job = idleFreeze;
    if (job == nullptr || job->settled)
        return;
    job->cancel.store(true);
    // The render thread lets go at its next block. Should it not, it tidies up itself when it gets there.
    if (! job->rendered.wait(10000))
        return;
    job->settled = true;
    idleFreeze.reset();
    --loadsInFlight;
    freezing.erase(job->track);
    reattachFx(job->detached);
    job->file.deleteFile();
    if (onChanged) onChanged();
}

void ArrangementController::checkIdleFreeze()
{
    if (idleFreeze == nullptr || idleFreeze->settled)
        return;
    const auto* track = current.findTrack(idleFreeze->track);
    if (track == nullptr || ! track->playsThroughChain() || track->keepLive || track->monitorsInput()
        || freezeSignature(*track, current) != idleFreeze->signature)
        cancelIdleFreeze();
}

void ArrangementController::dropRender(const juce::Uuid& trackId, const std::shared_ptr<const FrozenRender>& render)
{
    if (render == nullptr)
        return;
    bool usedElsewhere = false;
    forEachState([&](ArrangementState& state)
    {
        for (const auto& track : state.tracks)
            usedElsewhere = usedElsewhere || (track.id != trackId && track.frozen != nullptr && track.frozen->file == render->file);
    });
    if (usedElsewhere)
        return;
    // Earlier undo states of the track lose the render too; with the automatic freeze they get a new one.
    forEachState([&](ArrangementState& state)
    {
        for (auto& track : state.tracks)
            if (track.frozen != nullptr && track.frozen->file == render->file)
                track.frozen.reset();
    });
    loadedFiles.erase(render->file.getFullPathName());
    if (render->file.isAChildOf(audioDirectory().getChildFile("Freeze")))
        render->file.deleteFile();
}

void ArrangementController::freezeTrack(const juce::Uuid& trackId)
{
    if (isTrackFrozen(trackId))
        return;
    // Thawed, and the chain is still the sound of the recordings: back to what was
    // recorded - nothing to render.
    if (const auto* track = current.findTrack(trackId); track != nullptr && track->originals && track->playsOriginals()
        && track->fx->enabled.load() && ! track->fx->printWhileRecording.load()
        && track->recordedSound.isValid() && track->fx->settings.isEquivalentTo(track->recordedSound)
        && std::all_of(track->clips.begin(), track->clips.end(), [key = soundKeyOf(track->recordedSound)](const Clip& clip)
                       { return clip.isGenerated() || (clip.hasOriginal() && clip.soundKey == key); }))
    {
        cancelIdleFreeze();
        const auto name = track->name;
        perform("Spur einfrieren", [&](ArrangementState& state)
        {
            if (auto* t = state.findTrack(trackId))
            {
                t->originals = false;
                t->keepLive = false;
                t->frozen.reset();
            }
        });
        // The originals rest again: free their memory (a thaw loads them anew).
        forEachState([&](ArrangementState& state)
        {
            if (auto* t = state.findTrack(trackId); t != nullptr && ! state.usesOriginals(*t))
                for (auto& clip : t->clips)
                {
                    clip.dry.reset();
                    clip.dryStretched.reset();
                }
        });
        message(text("Eingefroren: \"") + name + text("\" spielt wieder die Aufnahme."));
        return;
    }
    startFreeze(trackId, [this, trackId](std::shared_ptr<const FrozenRender> render)
    {
        perform("Spur einfrieren", [&](ArrangementState& state)
        {
            if (auto* track = state.findTrack(trackId))
            {
                track->frozen = render;
                track->keepLive = false;
            }
        });
        if (const auto* track = current.findTrack(trackId))
            message(text(track->isFrozen(current) ? "Eingefroren: \"" : "Eingefroren, aber inzwischen bearbeitet: \"") + track->name + "\"");
    });
}

void ArrangementController::thawRecordings(const juce::Uuid& trackId)
{
    auto* track = current.findTrack(trackId);
    if (track == nullptr || ! track->restsOnPrints())
        return;
    const auto quoted = text("Spur \"") + track->name + "\"";
    for (const auto& clip : track->clips)
        if (clip.hasOriginal() && ! clip.dryFile.existsAsFile())
        {
            message(quoted + text(" lässt sich nicht auftauen: Das trockene Original fehlt (") + clip.dryFile.getFileName() + ").");
            return;
        }
    auto& fx = *track->fx;
    if (! track->chainMakesSound())
    {
        // A recording of the rig, thawed for the first time: the rig's sound of the
        // recording becomes the track's chain.
        if (fx.enabled.load() && fx.processor != nullptr)
        {
            message(quoted + text(" hat eigene Spur-Effekte, die auf die Aufnahme wirken. Zum Auftauen erst \"Effekte aktiv\" ausschalten – "
                                  "die Kette wird dann durch den aufgenommenen Sound ersetzt."));
            return;
        }
        if (! track->recordedSound.isValid())
        {
            message(quoted + text(" lässt sich nicht auftauen: Zu dieser Aufnahme ist kein Sound gespeichert."));
            return;
        }
        fx.makesSound = true; // before the chain is switched on: it must never play on top of the recordings
        setTrackFx(trackId, track->recordedSound, true, false);
        track = current.findTrack(trackId);
        if (track == nullptr)
            return;
        if (track->fx->processor == nullptr)
        {
            track->fx->makesSound = false;
            message(quoted + text(" lässt sich nicht auftauen: Die Effektkette konnte nicht angelegt werden."));
            return;
        }
    }
    else if (fx.processor == nullptr)
    {
        message(quoted + text(" lässt sich nicht auftauen: Die Spur hat keine Effektkette."));
        return;
    }
    // Thawed, the originals play through the chain: it is on, as an insert.
    track->fx->enabled = true;
    track->fx->printWhileRecording = false;
    std::set<juce::String> sounds;
    for (const auto& clip : track->clips)
        if (clip.hasOriginal())
            sounds.insert(clip.soundKey);
    perform("Spur auftauen", [&](ArrangementState& state)
    {
        if (auto* t = state.findTrack(trackId))
        {
            t->originals = true;
            t->keepLive = true; // thawed on purpose: the automatic freeze leaves it alone
        }
    });
    message(text("Aufgetaut: ") + quoted + text(" spielt das trockene Original durch ihre Effektkette (Spur-Effekte)."
                                               " Unverändert wieder eingefroren, spielt sie wieder die Aufnahme.")
            + (sounds.size() > 1 ? text(" Ihre Aufnahmen entstanden mit verschiedenen Sounds – live gilt für alle die Kette der Spur.") : juce::String()));
}

void ArrangementController::unfreezeTrack(const juce::Uuid& trackId)
{
    const auto* track = current.findTrack(trackId);
    if (track == nullptr)
        return;
    // No render that plays: the track rests on its recordings.
    if (track->frozen == nullptr || (! track->isFrozen(current) && track->restsOnPrints()))
    {
        thawRecordings(trackId);
        return;
    }
    perform("Spur auftauen", [&](ArrangementState& state)
    {
        if (auto* t = state.findTrack(trackId))
        {
            t->frozen.reset();
            t->keepLive = true; // thawed on purpose: the automatic freeze leaves it alone
        }
    });
    frozenBefore.erase(trackId);
}

void ArrangementController::flattenTrack(const juce::Uuid& trackId)
{
    const auto flatten = [this, trackId](std::shared_ptr<const FrozenRender> render)
    {
        if (render == nullptr || render->data == nullptr)
            return;
        perform("Spur in Audio umwandeln", [&](ArrangementState& state)
        {
            auto* track = state.findTrack(trackId);
            if (track == nullptr)
                return;
            auto clip = edit::makeClip(render->file, render->data, 0);
            clip.name = track->name;
            track->clips.clear();
            track->clips.push_back(std::move(clip));
            track->drums = false;
            track->midi = false;
            track->patterns.clear();
            track->frozen.reset();
            track->originals = false;
            track->recordedSound = {};
            // The chain is now part of the audio: keep its settings, switched off.
            auto fx = std::make_shared<TrackFx>();
            fx->settings = track->fx->settings.createCopy();
            track->fx = std::move(fx);
        });
        instantiateFx();
        if (const auto* track = current.findTrack(trackId))
            message(text("In Audio umgewandelt: \"") + track->name + text("\" (Effekte sind eingerechnet und ausgeschaltet)."));
    };
    if (const auto* track = current.findTrack(trackId); track != nullptr && track->isFrozen(current))
        flatten(track->frozen);
    else
        startFreeze(trackId, flatten);
}

void ArrangementController::setInstrumentFactory(InstrumentFactory factory)
{
    instrumentFactory = std::move(factory);
    ensureInstruments();
    publish();
}

std::shared_ptr<TrackInstrument> ArrangementController::createInstrument(const juce::ValueTree& settings, int blockSize)
{
    std::shared_ptr<TrackInstrument> instrument;
    if (settings.getProperty("type").toString() == "synth")
        instrument = std::make_shared<Synth>(Synth::presetFromSettings(settings));
    else if (settings.getProperty("type").toString() == "organ")
        instrument = std::make_shared<Organ>(settings);
    else if (instrumentFactory)
        instrument = instrumentFactory(settings);
    if (instrument == nullptr)
        instrument = std::make_shared<DrumSynth>();
    const auto rate = audio.preparedSampleRate() > 0.0 ? audio.preparedSampleRate() : current.sampleRate;
    instrument->prepare(rate, blockSize); // not yet visible to the audio thread
    return instrument;
}

void ArrangementController::ensureInstruments()
{
    for (auto& track : current.tracks)
        if (track.hasInstrument() && track.instrument->instrument == nullptr)
            track.instrument->instrument = createInstrument(track.instrument->settings, audio.maximumBlockSize());
}

juce::Uuid ArrangementController::addDrumTrack(const juce::String& name)
{
    juce::Uuid id;
    perform("Drum-Spur erstellen", [&](ArrangementState& state)
    {
        auto track = edit::makeDrumTrack(state, name.isNotEmpty() ? name : "Drums " + juce::String(state.firstReturnIndex() + 1));
        id = track.id;
        edit::addTrack(state, std::move(track));
    });
    return id;
}

juce::Result ArrangementController::setTrackInstrument(const juce::Uuid& trackId, const juce::ValueTree& settings)
{
    auto* track = current.findTrack(trackId);
    if (track == nullptr || ! track->hasInstrument())
        return juce::Result::fail(text("Keine Drum- oder MIDI-Spur."));
    const auto type = settings.getProperty("type").toString();
    std::shared_ptr<TrackInstrument> instrument;
    if (type == "synth")
        instrument = std::make_shared<Synth>(Synth::presetFromSettings(settings));
    else if (type == "organ")
        instrument = std::make_shared<Organ>(settings);
    else if (instrumentFactory)
        instrument = instrumentFactory(settings);
    if (instrument == nullptr && type != "builtin")
        return juce::Result::fail("Instrument konnte nicht geladen werden.");
    if (instrument == nullptr)
        instrument = std::make_shared<DrumSynth>();
    const auto rate = audio.preparedSampleRate() > 0.0 ? audio.preparedSampleRate() : current.sampleRate;
    instrument->prepare(rate, audio.maximumBlockSize());
    // The old instrument stays alive in retired snapshots until the audio thread let go.
    track->instrument->instrument = std::move(instrument);
    track->instrument->settings = settings.createCopy();
    dirty = true;
    publish();
    if (onChanged)
        onChanged();
    return juce::Result::ok();
}

juce::Result ArrangementController::setOrganSettings(const juce::Uuid& trackId, const Organ::Settings& settings)
{
    auto* track = current.findTrack(trackId);
    if (track == nullptr || ! track->hasInstrument())
        return juce::Result::fail(text("Keine Drum- oder MIDI-Spur."));
    // Drawbars and switches move while the organ sounds; another overdrive is another instrument.
    auto* organ = dynamic_cast<Organ*>(track->instrument->instrument.get());
    if (organ == nullptr || ! organ->change(settings))
        return setTrackInstrument(trackId, Organ::settingsFor(settings, Organ::presetIdOf(settings)));
    track->instrument->settings = organ->currentSettings();
    dirty = true;
    if (onChanged)
        onChanged();
    return juce::Result::ok();
}

juce::Uuid ArrangementController::insertPatternClip(const juce::Uuid& trackId, int patternIndex, juce::int64 start, int bars)
{
    juce::Uuid id;
    perform(text("Pattern einfügen"), [&](ArrangementState& state)
    {
        const auto index = state.trackIndex(trackId);
        if (index < 0 || ! state.tracks[static_cast<size_t>(index)].drums)
            return;
        const auto& patterns = state.tracks[static_cast<size_t>(index)].patterns;
        const auto name = juce::isPositiveAndBelow(patternIndex, static_cast<int>(patterns.size())) ? patterns[static_cast<size_t>(patternIndex)].name : juce::String("Pattern");
        const auto length = static_cast<juce::int64>(std::llround(TimeGrid::of(state).samplesPerBar() * std::max(1, bars)));
        id = edit::insert(state, edit::makePatternClip(patternIndex, name, start, length), index);
    });
    return id;
}

juce::Uuid ArrangementController::addMidiTrack(const juce::String& name)
{
    juce::Uuid id;
    perform("MIDI-Spur erstellen", [&](ArrangementState& state)
    {
        auto track = edit::makeMidiTrack(state, name.isNotEmpty() ? name : "MIDI " + juce::String(state.firstReturnIndex() + 1));
        id = track.id;
        edit::addTrack(state, std::move(track));
    });
    return id;
}

std::vector<juce::Uuid> ArrangementController::createAccompaniment(const AccompanimentRequest& request)
{
    JamRequest jam;
    jam.layers = request;
    return createJamTrack(jam, text("Begleitung aus Akkorden"));
}

std::vector<juce::Uuid> ArrangementController::createRockAccompaniment(const RockRequest& request)
{
    JamRequest jam;
    jam.band = true;
    jam.rock = request;
    return createJamTrack(jam, text("Rock-Begleitung aus Akkorden"));
}

std::vector<juce::Uuid> ArrangementController::createJamTrack(const JamRequest& request, const juce::String& description)
{
    accompaniment::JamResult made;
    perform(description.isNotEmpty() ? description : text("Jam-Track erzeugen"), [&](ArrangementState& state) { made = accompaniment::buildJam(state, request); });
    if (made.guitarLeft != juce::Uuid() && request.rock.guitarLeft.isValid())
        setTrackFx(made.guitarLeft, request.rock.guitarLeft, true, false);
    if (made.guitarRight != juce::Uuid() && request.rock.guitarRight.isValid())
        setTrackFx(made.guitarRight, request.rock.guitarRight, true, false);
    if (made.newReturn != juce::Uuid())
        setTrackFx(made.newReturn, request.layers.spaceEffect.isValid() ? request.layers.spaceEffect : returnDefaults ? returnDefaults(made.spaceSlot) : juce::ValueTree(), true, false);
    if (! made.tracks.empty() && current.chords.empty())
        message(text("Noch keine Akkorde – die Spuren füllen sich, sobald Akkorde in der Leiste stehen. Ein Schlagzeug legt man dann im Drum-Arrangement an."));
    else if (made.guitarLeft != juce::Uuid() && ! (request.rock.guitarLeft.isValid() && request.rock.guitarRight.isValid()))
        message(text("Kein Verstärker-Modell gefunden – die Gitarrenspuren sind trocken (DI). In den Spur-Effekten einen Amp und eine Box wählen."));
    return made.tracks;
}

void ArrangementController::setDrumHumanise(const juce::Uuid& trackId, bool on)
{
    perform(text("Drums menschlich spielen"), [&](ArrangementState& state)
    {
        if (auto* track = state.findTrack(trackId); track != nullptr && track->drums)
            track->humanise = on;
    });
}

void ArrangementController::setAccompanimentStyle(const juce::Uuid& trackId, const AccompanimentStyle& style)
{
    perform(text("Begleitung ändern"), [&](ArrangementState& state)
    {
        for (auto& track : state.tracks)
        {
            if (! track.accompaniment)
                continue;
            const auto doubled = style.layer == AccompanimentStyle::Layer::guitar && track.accompaniment->linked
                              && track.accompaniment->style.layer == AccompanimentStyle::Layer::guitar;
            if (track.id != trackId && ! doubled)
                continue;
            auto applied = style;
            if (track.id != trackId)
                applied.take = track.accompaniment->style.take;
            track.accompaniment->style = applied;
            accompaniment::regenerate(state, track);
        }
    });
}

void ArrangementController::relinkAccompaniment(const juce::Uuid& trackId)
{
    perform(text("Begleitung neu erzeugen"), [&](ArrangementState& state)
    {
        if (auto* track = state.findTrack(trackId); track != nullptr && track->accompaniment)
            accompaniment::regenerate(state, *track);
        else if (track != nullptr && track->drumFollow)
            accompaniment::addDrums(state, track->drumFollow->genre, trackId, track->drumFollow->variant);
    });
}

void ArrangementController::unlinkAccompaniment(const juce::Uuid& trackId)
{
    perform(text("Begleitung von Akkorden lösen"), [&](ArrangementState& state)
    {
        if (auto* track = state.findTrack(trackId); track != nullptr && track->accompaniment)
            track->accompaniment->linked = false;
        else if (track != nullptr && track->drumFollow)
            track->drumFollow->linked = false;
    });
}

void ArrangementController::setClipNotes(const juce::Uuid& clipId, MidiNotes notes, const juce::String& description)
{
    perform(description, [&](ArrangementState& state) { edit::setNotes(state, clipId, std::move(notes)); });
}

juce::Uuid ArrangementController::insertMidiClip(const juce::Uuid& trackId, juce::int64 start, int bars)
{
    juce::Uuid id;
    perform(text("MIDI-Clip einfügen"), [&](ArrangementState& state)
    {
        const auto index = state.trackIndex(trackId);
        if (index < 0 || ! state.tracks[static_cast<size_t>(index)].midi)
            return;
        const auto length = static_cast<juce::int64>(std::llround(TimeGrid::of(state).samplesPerBar() * std::max(1, bars)));
        id = edit::insert(state, edit::makeMidiClip("MIDI", start, length), index);
    });
    return id;
}

void ArrangementController::previewNote(const juce::Uuid& trackId, int note, int velocity)
{
    if (const auto* track = current.findTrack(trackId); track != nullptr && track->instrument->instrument != nullptr)
        track->instrument->instrument->preview(note, velocity);
}

void ArrangementController::setPatternAudition(const juce::Uuid& trackId, int patternIndex)
{
    audio.setPatternAudition(trackId.isNull() ? -1 : current.trackIndex(trackId), patternIndex);
}

std::vector<ArrangementController::InputChoice> ArrangementController::availableInputs() const
{
    std::vector<InputChoice> inputs { { -1, "Live-Rig (bearbeitet, Stereo)" } };
    if (auto* device = devices.getCurrentAudioDevice())
    {
        const auto names = device->getInputChannelNames();
        const auto active = device->getActiveInputChannels();
        int callbackIndex = 0;
        for (int channel = 0; channel < names.size(); ++channel)
            if (active[channel])
                inputs.push_back({ callbackIndex++, "In " + juce::String(channel + 1) + ": " + names[channel] + " (dry)" });
    }
    return inputs;
}

void ArrangementController::importFiles(const juce::Array<juce::File>& files, int trackIndex, juce::int64 start)
{
    const auto separateTracks = files.size() > 1 || trackIndex < 0 || trackIndex >= static_cast<int>(current.tracks.size())
                             || current.tracks[static_cast<size_t>(trackIndex)].isReturn();
    const auto targetTrack = separateTracks ? juce::Uuid::null() : current.tracks[static_cast<size_t>(trackIndex)].id;
    const auto rate = current.sampleRate;
    const auto extractionDirectory = audioDirectory();
    for (const auto& file : files)
    {
        message(text("Importiere ") + file.getFileName() + " ...");
        ++loadsInFlight;
        std::weak_ptr<bool> weakAlive = alive;
        loader.addJob([this, file, rate, extractionDirectory, targetTrack, separateTracks, start, weakAlive]
        {
            juce::String error;
            auto actual = file;
            if (! codecs::canDecodeNatively(file))
            {
                // Compressed codecs and video containers: extract the audio
                // stream into the project so the project stays self-contained.
                actual = uniqueFile(extractionDirectory, file.getFileNameWithoutExtension() + (codecs::isVideoFile(file) ? " (Video-Audio)" : ""), ".wav");
                if (const auto result = codecs::extractWithFfmpeg(file, actual); result.failed())
                    error = result.getErrorMessage();
            }
            std::shared_ptr<const AudioData> data;
            if (error.isEmpty())
                data = loadAudioFile(actual, rate, error);
            juce::MessageManager::callAsync([this, file, actual, data, error, targetTrack, separateTracks, start, weakAlive]
            {
                if (weakAlive.expired())
                    return;
                --loadsInFlight;
                if (data == nullptr)
                {
                    message(error);
                    if (onChanged) onChanged();
                    return;
                }
                loadedFiles[actual.getFullPathName()] = data;
                perform("Audio importieren", [&](ArrangementState& state)
                {
                    auto index = state.trackIndex(targetTrack);
                    if (separateTracks || index < 0 || state.tracks[static_cast<size_t>(index)].isReturn())
                        index = edit::addTrack(state, edit::makeTrack(state, file.getFileNameWithoutExtension()));
                    auto clip = edit::makeClip(actual, data, start);
                    clip.name = file.getFileNameWithoutExtension();
                    edit::insert(state, std::move(clip), index);
                });
                message(text("Importiert: ") + file.getFileName());
            });
        });
    }
}

//==============================================================================
void ArrangementController::togglePlay()
{
    if (audio.isPlaying())
        stop();
    else
    {
        cancelIdleFreeze(); // every chain plays
        audio.setPosition(current.playStart(audio.position()));
        audio.play();
    }
    if (onChanged) onChanged();
}

void ArrangementController::stop()
{
    if (audio.isRecording())
        finishRecording();
    if (! audio.isPlaying())
        audio.setPosition(0); // second stop returns to the start
    audio.stop();
    if (onChanged) onChanged();
}

void ArrangementController::locate(juce::int64 position)
{
    audio.setPosition(std::max<juce::int64>(0, position));
    if (onChanged) onChanged();
}

void ArrangementController::setLoop(bool enabled, juce::int64 start, juce::int64 end)
{
    if (audio.isRecording())
    {
        message(text("Während der Aufnahme bleibt der Loop, wie er ist."));
        return;
    }
    const auto apply = [&](ArrangementState& state)
    {
        state.loopEnabled = enabled;
        state.loopStart = std::max<juce::int64>(0, std::min(start, end));
        state.loopEnd = std::max(start, end);
    };
    // During a mouse gesture the loop also changes where the gesture started from, so it survives its updates.
    if (gestureOrigin != nullptr)
        apply(*gestureOrigin);
    modify(apply);
}

void ArrangementController::shiftLoop(int direction)
{
    if (! current.hasLoop())
        return;
    const auto length = current.loopEnd - current.loopStart;
    const auto start = current.loopStart + (direction < 0 ? -length : length);
    if (start < 0)
        return;
    const auto wasInside = audio.position() >= current.loopStart && audio.position() < current.loopEnd;
    setLoop(current.loopEnabled, start, start + length);
    // The same place one loop further: practising part after part without stopping.
    if (current.loopStart == start && ! audio.isRecording() && (audio.isPlaying() ? current.loopEnabled : wasInside))
        audio.setPosition(wasInside ? audio.position() + (direction < 0 ? -length : length) : start);
    if (onChanged) onChanged();
}

void ArrangementController::scaleLoop(double factor)
{
    if (! current.hasLoop() || factor <= 0.0)
        return;
    const auto length = static_cast<juce::int64>(std::llround(static_cast<double>(current.loopEnd - current.loopStart) * factor));
    if (length < static_cast<juce::int64>(current.sampleRate * 0.05))
        return;
    setLoop(current.loopEnabled, current.loopStart, current.loopStart + length);
}

std::vector<looptempo::Count> ArrangementController::loopCounts() const
{
    if (! current.hasLoop() || current.followsTempo() || current.isBlank())
        return {};
    return looptempo::counts(static_cast<double>(current.loopEnd - current.loopStart) / current.sampleRate, current.beatsPerBar, current.beatUnit);
}

bool ArrangementController::fitTempoToLoop(int bars)
{
    if (audio.isRecording() || ! current.hasLoop() || current.followsTempo())
        return false;
    std::optional<juce::int64> shift;
    auto trial = current;
    if (! edit::fitTempoToLoop(trial, bars, current.beatsPerBar, current.beatUnit))
    {
        message(text("Mit ") + juce::String(bars) + text(bars == 1 ? " Takt" : " Takten") + text(" läge das Tempo außerhalb von 20 bis 300 BPM."));
        return false;
    }
    perform(text("Tempo aus dem Loop"), [&](ArrangementState& state) { shift = edit::fitTempoToLoop(state, bars, state.beatsPerBar, state.beatUnit); });
    if (shift && *shift != 0)
        audio.setPosition(std::max<juce::int64>(0, audio.position() + *shift));
    message(text("Tempo ") + juce::String(current.bpm, 1) + text(" BPM – der Loop zählt jetzt als ") + juce::String(bars) + text(bars == 1 ? " Takt." : " Takte."));
    return true;
}

bool ArrangementController::isTempoFree() const noexcept
{
    return ! current.tempoSet && ! audio.isMetronomeOn() && ! (current.loopEnabled && current.hasLoop()) && current.isBlank();
}

void ArrangementController::setExportRange(juce::int64 start, juce::int64 end)
{
    if (start == current.exportStart && end == current.exportEnd)
        return;
    modify([&](ArrangementState& state)
    {
        state.exportStart = std::max<juce::int64>(0, std::min(start, end));
        state.exportEnd = std::max(start, end);
    });
    markDirty();
}

void ArrangementController::setReampSource(const juce::Uuid& trackId)
{
    modify([&trackId](ArrangementState& state) { state.reampSource = trackId; });
}

void ArrangementController::setTempo(double bpm, int beatsPerBar, int beatUnit)
{
    perform("Tempo", [&](ArrangementState& state)
    {
        const auto before = TimeGrid::of(state);
        if (std::abs(bpm - state.bpm) > 1.0e-9)
            state.tempoSet = true; // typed, dragged or wheeled: this tempo is wanted
        state.bpm = juce::jlimit(20.0, 300.0, bpm);
        state.beatsPerBar = juce::jlimit(1, 16, beatsPerBar);
        state.beatUnit = juce::jlimit(1, 16, beatUnit);
        edit::keepLoopOnGrid(state, before);
    });
}

void ArrangementController::toggleRecord(int fallbackTrack)
{
    if (audio.isRecording())
    {
        finishRecording();
        if (onChanged) onChanged();
        return;
    }
    if (current.sampleRate <= 0.0 || devices.getCurrentAudioDevice() == nullptr)
    {
        message(text("Kein Audiogerät geöffnet – Aufnahme nicht möglich."));
        return;
    }

    // Drum and return tracks are not recorded. A frozen track plays through its chain
    // while it records (see publish) and is frozen anew afterwards.
    // Armed MIDI tracks record the MIDI keyboards.
    const auto recordable = [](const Track& t) { return ! t.hasInstrument() && ! t.isReturn(); };
    const auto midiRecordable = [](const Track& t) { return t.midi; };
    armedForRecording = juce::Uuid::null();
    const auto armByItself = [this](int index)
    {
        armedForRecording = current.tracks[static_cast<size_t>(index)].id;
        modify([index](ArrangementState& state) { state.tracks[static_cast<size_t>(index)].armed = true; });
    };
    const auto armedMidi = [&] { return std::any_of(current.tracks.begin(), current.tracks.end(), [&](const Track& t) { return t.armed && midiRecordable(t); }); };
    if (! armedMidi() && juce::isPositiveAndBelow(fallbackTrack, static_cast<int>(current.tracks.size()))
        && midiRecordable(current.tracks[static_cast<size_t>(fallbackTrack)])
        && std::none_of(current.tracks.begin(), current.tracks.end(), [&](const Track& t) { return t.armed && recordable(t); }))
        armByItself(fallbackTrack);
    if (! armedMidi() && std::none_of(current.tracks.begin(), current.tracks.end(), [&](const Track& t) { return t.armed && recordable(t); }))
    {
        // Fall back to the selected or first audio track.
        auto index = juce::jlimit(0, std::max(0, static_cast<int>(current.tracks.size()) - 1), fallbackTrack);
        if (current.tracks.empty() || ! recordable(current.tracks[static_cast<size_t>(index)]))
        {
            if (std::none_of(current.tracks.begin(), current.tracks.end(), recordable))
                addTrack("Gitarre", -1);
            index = static_cast<int>(std::find_if(current.tracks.begin(), current.tracks.end(), recordable) - current.tracks.begin());
        }
        armByItself(index);
    }

    std::vector<ArrangementEngine::RecordTarget> targets;
    takeLatency.clear();
    takeOriginals.clear();
    int audioTracks = 0;
    auto* device = devices.getCurrentAudioDevice();
    // A loopback measurement of the interface replaces what the driver reports.
    const auto measuredLatency = measuredDeviceLatency ? measuredDeviceLatency() : -1;
    const auto deviceLatency = measuredLatency >= 0 ? measuredLatency
                                                    : device->getInputLatencyInSamples() + device->getOutputLatencyInSamples();
    const auto manual = static_cast<int>(std::lround(manualLatency() * current.sampleRate / 1000.0));
    const auto stamp = juce::Time::getCurrentTime().formatted("%H-%M-%S");
    // While re-amping, the rig hears a track from inside the engine: its
    // output only lags by the rig's own latency, not the interface's.
    const auto reamping = current.reampTrack() != nullptr;
    for (const auto& track : current.tracks)
        if (track.armed && recordable(track) && audioTracks < ArrangementEngine::maximumRecordTracks)
        {
            ++audioTracks;
            const auto chain = track.inputChannel >= 0 && track.fx->enabled && track.fx->processor != nullptr;
            const auto print = chain && track.fx->printWhileRecording;
            // What is heard is what is recorded - it plays without the chain from then on.
            // The dry signal is kept beside it as the original: the rig's input for a Rig
            // track, the device input for a track that plays through its own chain.
            const auto keepsOriginal = track.inputChannel < 0 || (chain && ! print && autoFreeze);
            targets.push_back({ track.id, track.inputChannel, uniqueFile(audioDirectory(), track.name + " " + stamp, ".wav"),
                                track.inputChannel < 0 || print || keepsOriginal ? 2 : 1 });
            if (keepsOriginal)
            {
                RecordedOriginal original;
                original.file = uniqueFile(audioDirectory(), track.name + " " + stamp + " DI", ".wav");
                original.sound = track.inputChannel >= 0 ? track.fx->settings.createCopy() : rigSound ? rigSound() : juce::ValueTree();
                original.key = soundKeyOf(original.sound);
                targets.push_back({ track.id, track.inputChannel, original.file, 1, true });
                takeOriginals[track.id] = std::move(original);
            }
            takeLatency[track.id] = (track.inputChannel < 0 && reamping ? 0 : deviceLatency + manual)
                + (track.inputChannel < 0 && rigLatency ? rigLatency() : 0)
                + (print ? track.fx->processor->latencySamples() : 0);
        }

    // Free tempo: no count-in (there is nothing to count by yet); what is played sets tempo, bars and loop.
    recordFree = isTempoFree() && ! targets.empty() && ! armedMidi();
    // With the loop on, every pass becomes a take.
    const auto loopValid = current.loopEnabled && current.loopEnd > current.loopStart;
    recordLoopStart = loopValid ? current.loopStart : 0;
    recordLoopEnd = loopValid ? current.loopEnd : 0;
    auto punch = ArrangementEngine::punchAtNextBlock;
    if (! audio.isPlaying())
    {
        punch = current.playStart(audio.position());
        audio.setPosition(punch);
        if (countIn && ! recordFree)
            audio.setPosition(punch - static_cast<juce::int64>(std::llround(grid().samplesPerBar())));
    }
    cancelIdleFreeze(); // every chain plays
    recordingLive = true;
    publish();
    if (const auto result = audio.startRecording(targets, current.sampleRate, punch); result.failed())
    {
        recordingLive = false;
        releaseRecordingArm();
        publish();
        message(result.getErrorMessage());
        return;
    }
    audio.play();
    const auto recordingTracks = audioTracks
        + static_cast<int>(std::count_if(current.tracks.begin(), current.tracks.end(), [&](const Track& t) { return t.armed && midiRecordable(t); }));
    message(recordFree ? text("Freie Aufnahme – Tempo und Takte ergeben sich aus dem, was du spielst")
                       : juce::String(recordingTracks) + text(recordingTracks == 1 ? " Spur nimmt auf" : " Spuren nehmen auf"));
    if (onChanged) onChanged();
}

void ArrangementController::selectTake(const juce::Uuid& clipId, int index)
{
    const auto* clip = current.findClip(clipId);
    if (clip == nullptr || ! clip->hasTakes() || index == clip->activeTake)
        return;
    perform(text("Take wählen"), [&](ArrangementState& state) { edit::selectTake(state, clipId, index); });
}

void ArrangementController::stepTakes(const std::vector<juce::Uuid>& clipIds, int direction)
{
    std::vector<std::pair<juce::Uuid, int>> changes;
    for (const auto& id : clipIds)
        if (const auto* clip = current.findClip(id); clip != nullptr && clip->hasTakes())
        {
            const auto count = static_cast<int>(clip->takes.size());
            changes.emplace_back(id, (clip->activeTake + direction + count) % count);
        }
    if (changes.empty())
    {
        message(text("Kein Clip mit Takes ausgewählt (Takes entstehen bei Aufnahme mit Loop)."));
        return;
    }
    perform(text("Take wählen"), [&](ArrangementState& state)
    {
        for (const auto& [id, index] : changes)
            edit::selectTake(state, id, index);
    });
    if (const auto* clip = current.findClip(changes.front().first))
        message(text("Take ") + juce::String(clip->activeTake + 1) + text(" von ") + juce::String(static_cast<int>(clip->takes.size())));
}

void ArrangementController::dropOtherTakes(const juce::Uuid& clipId)
{
    perform(text("Andere Takes verwerfen"), [&](ArrangementState& state) { edit::dropOtherTakes(state, clipId); });
}

void ArrangementController::finishRecording()
{
    auto takes = audio.stopRecording();
    // An original is kept only where it runs parallel to its recording, sample for sample.
    auto originals = std::make_shared<Originals>();
    for (const auto& take : takes)
        if (! take.target.original)
            for (const auto& other : takes)
                if (other.target.original && other.target.trackId == take.target.trackId && ! take.overflowed && ! other.overflowed
                    && other.samples == take.samples && other.startPosition == take.startPosition)
                    if (const auto kept = takeOriginals.find(take.target.trackId); kept != takeOriginals.end())
                        (*originals)[take.target.file.getFullPathName()] = { take.target.trackId, kept->second };
    for (const auto& [trackId, original] : takeOriginals)
        if (std::none_of(originals->begin(), originals->end(), [&](const auto& entry) { return entry.second.second.file == original.file; }))
            original.file.deleteFile();
    takeOriginals.clear();
    takes.erase(std::remove_if(takes.begin(), takes.end(), [](const ArrangementEngine::Take& take) { return take.target.original; }), takes.end());
    const auto midiCount = finishMidiRecording();
    const auto free = recordFree;
    recordFree = false;
    recordingLive = false;
    releaseRecordingArm();
    publish();
    if (takes.empty())
    {
        if (midiCount == 0)
            message("Aufnahme verworfen (nichts aufgenommen).");
        return;
    }
    auto remaining = std::make_shared<int>(static_cast<int>(takes.size()));
    auto loaded = std::make_shared<std::vector<std::pair<ArrangementEngine::Take, AudioDataPtr>>>();
    for (const auto& take : takes)
    {
        if (take.overflowed)
            message(text("Warnung: Festplatte zu langsam, Aufnahme enthält Lücken."));
        loadAsync(take.target.file, [this, take, remaining, loaded, free, originals](AudioDataPtr data, juce::String error)
        {
            if (data != nullptr)
                loaded->emplace_back(take, data);
            else
                message(error);
            if (--*remaining > 0 || loaded->empty())
                return;
            if (free && placeFreeLoop(*loaded, *originals))
                return;
            int takeCount = 0;
            perform("Aufnahme", [&](ArrangementState& state)
            {
                for (const auto& [t, audioData] : *loaded)
                {
                    const auto index = state.trackIndex(t.target.trackId);
                    if (index < 0)
                        continue;
                    // Shift by the round-trip latency: what was played at
                    // transport position p arrives latency samples later.
                    for (auto& clip : edit::clipsFromLoopRecording(t.target.file, audioData, audioData->length(), t.startPosition,
                                                                    recordLoopStart, recordLoopEnd, takeLatency[t.target.trackId],
                                                                    state.tracks[static_cast<size_t>(index)].name + " Take"))
                    {
                        takeCount = std::max(takeCount, static_cast<int>(clip.takes.size()));
                        edit::insert(state, std::move(clip), index);
                    }
                }
                attachOriginals(state, *originals);
            });
            if (takeCount > 1)
                message(juce::String(takeCount) + text(" Takes aufgenommen – der letzte spielt. Klick auf „Take“ im Clip wählt einen anderen."));
            else
                message("Aufnahme gespeichert: " + juce::String(static_cast<int>(loaded->size())) + " Spur(en)");
        });
    }
}

void ArrangementController::releaseRecordingArm()
{
    // A track the recording armed by itself (none was armed) is released again, so it
    // does not keep listening to its input - and can be frozen.
    if (auto* track = current.findTrack(armedForRecording))
        track->armed = false;
    armedForRecording = juce::Uuid::null();
}

void ArrangementController::attachOriginals(ArrangementState& state, const Originals& originals)
{
    for (auto& track : state.tracks)
        for (auto& clip : track.clips)
            if (! clip.hasOriginal() && ! clip.isGenerated())
                if (const auto found = originals.find(clip.file.getFullPathName()); found != originals.end() && found->second.first == track.id)
                {
                    const auto& original = found->second.second;
                    clip.dryFile = original.file;
                    clip.soundKey = original.key;
                    if (original.sound.isValid())
                        track.recordedSound = original.sound;
                }
}

bool ArrangementController::placeFreeLoop(const LoadedTakes& loaded, const Originals& originals)
{
    if (! isTempoFree())
        return false; // something was made in the meantime
    // The loudest take says where the loop begins and how long it is; the others were played along.
    const auto loudness = [](const AudioDataPtr& data) { return data->peaks.empty() ? 0.0f : *std::max_element(data->peaks.begin(), data->peaks.end()); };
    const auto* reference = &loaded.front();
    for (const auto& entry : loaded)
        if (loudness(entry.second) > loudness(reference->second))
            reference = &entry;
    const auto latencyOf = [this](const ArrangementEngine::Take& take) { return takeLatency[take.target.trackId]; };
    const auto loop = looptempo::analyse(*reference->second, latencyOf(reference->first), reference->second->length(), current.beatsPerBar, current.beatUnit);
    const auto seconds = static_cast<double>(loop.length) / current.sampleRate;
    if (seconds < 0.5 || seconds > looptempo::longestLoopSeconds || loop.counts.empty())
        return false; // a long take, not a loop: placed as recorded, the tempo stays
    std::vector<edit::FreeTake> takes;
    for (const auto& [take, data] : loaded)
        if (const auto index = current.trackIndex(take.target.trackId); index >= 0)
            takes.push_back({ index, take.target.file, data, loop.start - latencyOf(reference->first) + latencyOf(take),
                              current.tracks[static_cast<size_t>(index)].name + " Loop" });
    if (takes.empty())
        return false;
    const auto count = loop.counts.front();
    juce::int64 start = 0;
    perform(text("Freier Loop"), [&](ArrangementState& state)
    {
        start = edit::placeFreeLoop(state, takes, loop.length, count.bars, reference->first.startPosition);
        attachOriginals(state, originals);
    });
    // The loop plays from its start: at once when the recording was closed with REC, else on the next play.
    audio.setPosition(start);
    message(text("Loop erkannt: ") + juce::String(count.bars) + text(count.bars == 1 ? " Takt bei " : " Takte bei ")
            + juce::String(current.bpm, 1) + text(" BPM. Anders gezählt? Die Loop-Leiste bietet andere Taktzahlen."));
    if (onFreeLoop)
        onFreeLoop(count.bars, current.bpm);
    if (onChanged) onChanged();
    return true;
}

int ArrangementController::finishMidiRecording()
{
    const auto events = audio.takeRecordedMidi();
    std::vector<juce::Uuid> tracks;
    for (const auto& track : current.tracks)
        if (track.armed && track.midi)
            tracks.push_back(track.id);
    if (events.empty() || tracks.empty())
        return 0;
    // The clip covers the loop when recording in the loop, else the played bars.
    const auto grid = TimeGrid::of(current);
    const auto bar = grid.samplesPerBar();
    juce::int64 first = events.front().position, last = events.front().position;
    for (const auto& event : events)
    {
        first = std::min(first, event.position);
        last = std::max(last, event.position);
    }
    const auto looped = recordLoopEnd > recordLoopStart && first >= recordLoopStart && last <= recordLoopEnd;
    const auto start = looped ? recordLoopStart : static_cast<juce::int64>(std::floor(static_cast<double>(first) / bar) * bar);
    const auto end = looped ? recordLoopEnd : static_cast<juce::int64>(std::ceil(static_cast<double>(last + 1) / bar) * bar);
    auto notes = edit::notesFromEvents(events, start, end, grid.samplesPerQuarter());
    if (notes.empty())
        return 0;
    const auto count = static_cast<int>(notes.size());
    perform("MIDI-Aufnahme", [&](ArrangementState& state)
    {
        for (const auto& id : tracks)
            if (const auto index = state.trackIndex(id); index >= 0)
                edit::insert(state, edit::makeMidiClip(state.tracks[static_cast<size_t>(index)].name, start, end - start, notes), index);
    });
    message(juce::String(count) + text(" Noten aufgenommen."));
    return count;
}

//==============================================================================
juce::File ArrangementController::defaultProjectFile()
{
    const auto name = "Projekt " + juce::Time::getCurrentTime().formatted("%Y-%m-%d %H-%M-%S");
    return apppaths::documentsFolder().getChildFile("Projekte").getChildFile(name).getChildFile(name + ".tonproj");
}

void ArrangementController::newProject()
{
    if (audio.isRecording())
        finishRecording();
    audio.stop();
    audio.setPosition(0);
    const auto rate = audio.preparedSampleRate();
    current = ArrangementState {};
    current.sampleRate = rate > 0.0 ? rate : 48000.0;
    edit::addTrack(current, edit::makeTrack(current, "Gitarre (Rig)"));
    auto dry = edit::makeTrack(current, "DI / Mikro");
    dry.inputChannel = 0;
    edit::addTrack(current, std::move(dry));
    undoStack.clear(); undoNames.clear(); redoStack.clear(); redoNames.clear(); undoMovesLoop.clear(); redoMovesLoop.clear();
    gestureOrigin.reset();
    project = defaultProjectFile();
    afterChange(true);
    dirty = false;
}

juce::Result ArrangementController::openProject(const juce::File& file)
{
    const auto xml = juce::XmlDocument::parse(file);
    if (xml == nullptr)
        return juce::Result::fail("Projekt konnte nicht gelesen werden: " + file.getFullPathName());
    const auto tree = juce::ValueTree::fromXml(*xml);
    if (! apppaths::isProject(tree))
        return juce::Result::fail("Keine JamFoundry-Projektdatei: " + file.getFileName());
    if (audio.isRecording())
        finishRecording();
    audio.stop();
    audio.setPosition(0);
    current = fromValueTree(tree, file.getParentDirectory());
    audio.setMasterGainDb(static_cast<float>(tree.getProperty("masterDb", 0.0f)));
    audio.setMetronome(tree.getProperty("metronome", false));
    countIn = tree.getProperty("countIn", true);
    latencyOffsetMs = tree.getProperty("latencyOffsetMs", 0.0);
    undoStack.clear(); undoNames.clear(); redoStack.clear(); redoNames.clear(); undoMovesLoop.clear(); redoMovesLoop.clear();
    gestureOrigin.reset();
    project = file;
    if (const auto rate = audio.preparedSampleRate(); rate > 0.0)
        changeSampleRate(current, rate);
    for (auto& track : current.tracks)
        if (track.fx->settings.isValid())
            track.fx->processor = createProcessor(track.fx->settings);
    ensureInstruments();
    afterChange(true);
    dirty = false;
    return juce::Result::ok();
}

juce::Result ArrangementController::save()
{
    // Plugin instruments and chain plugins may have been edited in their own GUI.
    for (auto& track : current.tracks)
    {
        if (track.hasInstrument() && track.instrument->instrument != nullptr)
            if (const auto settings = track.instrument->instrument->currentSettings(); settings.isValid())
                track.instrument->settings = settings;
        if (track.fx->processor != nullptr && track.fx->settings.isValid())
            if (const auto settings = track.fx->processor->currentSettings(track.fx->settings); settings.isValid())
                track.fx->settings = settings;
    }
    auto tree = toValueTree(current, project.getParentDirectory());
    tree.setProperty("masterDb", audio.masterGainDb(), nullptr);
    tree.setProperty("metronome", audio.isMetronomeOn(), nullptr);
    tree.setProperty("countIn", countIn, nullptr);
    tree.setProperty("latencyOffsetMs", latencyOffsetMs, nullptr);
    project.getParentDirectory().createDirectory();
    const auto xml = tree.createXml();
    if (xml == nullptr || ! xml->writeTo(project))
        return juce::Result::fail("Projekt konnte nicht gespeichert werden: " + project.getFullPathName());
    dirty = false;
    if (onChanged) onChanged();
    return juce::Result::ok();
}

juce::Result ArrangementController::saveAs(const juce::File& file)
{
    const auto target = file.withFileExtension(".tonproj");
    const auto oldAudio = audioDirectory();
    const auto newAudio = target.getParentDirectory().getChildFile("Audio");
    if (oldAudio != newAudio)
    {
        // Recordings and extracted audio belong to the project: copy them along.
        std::map<juce::String, juce::File> moved;
        for (const auto& track : current.tracks)
            for (const auto& clip : track.clips)
                for (const auto& file : { clip.file, clip.dryFile })
                    if (file.isAChildOf(oldAudio) && moved.count(file.getFullPathName()) == 0)
                    {
                        const auto copy = newAudio.getChildFile(file.getRelativePathFrom(oldAudio));
                        copy.getParentDirectory().createDirectory();
                        if (! copy.existsAsFile() && ! file.copyFileTo(copy))
                            return juce::Result::fail("Audiodatei konnte nicht kopiert werden: " + file.getFileName());
                        moved[file.getFullPathName()] = copy;
                    }
        forEachState([&](ArrangementState& state)
        {
            for (auto& track : state.tracks)
                for (auto& clip : track.clips)
                {
                    if (const auto found = moved.find(clip.file.getFullPathName()); found != moved.end())
                        clip.file = found->second;
                    if (const auto found = moved.find(clip.dryFile.getFullPathName()); clip.hasOriginal() && found != moved.end())
                        clip.dryFile = found->second;
                }
        });
        for (const auto& [from, to] : moved)
            if (const auto data = loadedFiles[from].lock())
                loadedFiles[to.getFullPathName()] = data;
    }
    project = target;
    return save();
}

//==============================================================================
void ArrangementController::exportAudio(const juce::File& target, codecs::ExportFormat format, bool stems,
                                        std::function<void(juce::Result)> done, const juce::Uuid& singleTrack)
{
    cancelIdleFreeze(); // the export takes every chain
    for (const auto& track : current.tracks)
        for (const auto& clip : track.clips)
            if (! clip.isGenerated() && (clip.source == nullptr || isRendering(clip)))
            {
                done(juce::Result::fail(text("Export noch nicht möglich: Audio wird noch geladen oder per Rubber Band berechnet.")));
                return;
            }

    const auto range = current.exportRange();
    const auto from = range.first, to = range.second;
    if (to <= from)
    {
        done(juce::Result::fail(text("Nichts zu exportieren: das Arrangement ist leer.")));
        return;
    }

    struct Job { juce::File file; int track; };
    std::vector<Job> jobs;
    const auto extension = juce::String(".") + codecs::infoFor(format).extension;
    if (! singleTrack.isNull())
    {
        const auto index = current.trackIndex(singleTrack);
        if (index < 0)
        {
            done(juce::Result::fail("Spur nicht gefunden."));
            return;
        }
        jobs.push_back({ target.withFileExtension(extension), index });
    }
    else if (stems)
    {
        target.createDirectory();
        for (size_t index = 0; index < current.tracks.size(); ++index)
            if (! current.tracks[index].clips.empty() || current.tracks[index].isReturn())
                jobs.push_back({ uniqueFile(target, juce::String(static_cast<int>(index) + 1).paddedLeft('0', 2) + " " + current.tracks[index].name, extension), static_cast<int>(index) });
    }
    else
        jobs.push_back({ target.withFileExtension(extension), -1 });

    if (exporting || ! freezing.empty())
    {
        done(juce::Result::fail(text("Export ist gerade nicht möglich: ein Export oder Einfrieren läuft noch.")));
        return;
    }

    // The effect chains render offline, so they leave live playback meanwhile.
    std::set<juce::Uuid> chains;
    for (const auto& track : current.tracks)
        if (track.fx->processor != nullptr && track.fx->enabled.load() && ! track.isFrozen(current))
            chains.insert(track.id);
    exporting = true;
    exportStatus = std::make_shared<ExportStatus>();
    detachFx(chains);
    const auto snapshot = ArrangementEngine::buildSnapshot(current);
    const auto rate = current.sampleRate;
    // Drum tracks render through independent instrument copies (created here,
    // on the message thread), so the live instruments keep playing.
    auto offline = std::make_shared<std::vector<std::shared_ptr<TrackInstrument>>>();
    for (const auto& track : current.tracks)
    {
        std::shared_ptr<TrackInstrument> copy;
        if (track.hasInstrument() && track.instrument->instrument != nullptr && ! track.isFrozen(current))
            if ((copy = track.instrument->instrument->createOfflineCopy()) != nullptr)
                copy->prepare(rate, offlineBlock);
        offline->push_back(std::move(copy));
    }
    const auto master = juce::Decibels::decibelsToGain(audio.masterGainDb(), -60.0f);
    const auto processorBlock = audio.maximumBlockSize();
    ++loadsInFlight;
    std::weak_ptr<bool> weakAlive = alive;
    juce::Thread::launch([this, snapshot, jobs, rate, master, from, to, format, done, weakAlive, offline, chains, processorBlock,
                          status = exportStatus]
    {
        auto result = juce::Result::ok();
        const auto total = static_cast<double>(to - from) * static_cast<double>(jobs.size());
        for (size_t jobIndex = 0; jobIndex < jobs.size(); ++jobIndex)
        {
            const auto& job = jobs[jobIndex];
            // Fresh state for every file: re-prepare the instrument copies and the chains.
            std::vector<TrackInstrument*> instruments;
            for (const auto& copy : *offline)
            {
                if (copy != nullptr)
                    copy->prepare(rate, offlineBlock);
                instruments.push_back(copy.get());
            }
            if (jobIndex > 0 && ! chains.empty())
                onMessageThread([this, chains, weakAlive, rate, processorBlock]
                {
                    if (weakAlive.expired())
                        return;
                    // The format this export renders with, even if the device changed meanwhile.
                    for (const auto& id : chains)
                        if (const auto* track = current.findTrack(id); track != nullptr && track->fx->processor != nullptr)
                            track->fx->processor->prepare(rate, processorBlock);
                });
            ArrangementEngine::OfflineRender options;
            options.onlyTrack = job.track;
            options.useProcessors = true;
            options.processorBlock = processorBlock;
            options.instruments = &instruments;
            codecs::ExportWriter writer(job.file, format, rate, 2);
            if (result = writer.openResult(); result.failed())
                break;
            auto rendered = static_cast<double>(to - from) * static_cast<double>(jobIndex);
            if (! renderRange(*snapshot, options, from, to, job.track < 0 ? master : 1.0f,
                              [&writer, &rendered, &status, total](const float* const* channels, int count)
                              {
                                  rendered += count;
                                  status->fraction = rendered / total;
                                  return ! status->cancel.load() && writer.write(channels, count);
                              }))
                result = status->cancel.load() ? juce::Result::fail(text("Export abgebrochen."))
                                               : juce::Result::fail("Schreibfehler beim Export: " + job.file.getFullPathName());
            if (result.wasOk())
            {
                status->converting = codecs::infoFor(format).needsFfmpeg;
                result = writer.finish();
                status->converting = false;
            }
            if (result.failed())
                break;
        }
        // A cancelled export leaves no half-written files behind.
        if (status->cancel.load())
            for (const auto& job : jobs)
                job.file.deleteFile();
        juce::MessageManager::callAsync([this, result, done, weakAlive, chains]
        {
            if (weakAlive.expired())
                return;
            --loadsInFlight;
            exporting = false;
            reattachFx(chains);
            done(result);
        });
    });
}

//==============================================================================
void ArrangementController::timerCallback()
{
    audio.releaseRetiredSnapshots();
    autoFreezeTick();
    const auto rate = audio.preparedSampleRate();
    if (rate > 0.0 && std::abs(rate - current.sampleRate) > 1.0e-6 && ! audio.isRecording() && gestureOrigin == nullptr)
    {
        // The device changed its sample rate: keep musical positions, reload audio.
        const auto hadClips = current.endSample() > 0;
        changeSampleRate(current, rate);
        undoStack.clear(); undoNames.clear(); redoStack.clear(); redoNames.clear(); undoMovesLoop.clear(); redoMovesLoop.clear();
        loadedFiles.clear();
        afterChange(true);
        if (hadClips)
            message("Samplerate " + juce::String(rate / 1000.0, 1) + " kHz: Audio wird neu geladen.");
    }
}
} // namespace daw
