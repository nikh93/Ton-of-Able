#pragma once

#include <functional>
#include <map>
#include <set>
#include <memory>

#include <juce_audio_devices/juce_audio_devices.h>

#include "Accompaniment.h"
#include "Arrangement.h"
#include "ArrangementEngine.h"
#include "AudioCodecs.h"
#include "LoopTempo.h"
#include "Organ.h"
#include "TimeStretcher.h"

namespace daw
{
/** Message-thread owner of the arrangement: editing with undo/redo, project
    files, audio loading, Rubber Band renders, recording and mixdown. Every
    change is pushed to the ArrangementEngine as an immutable snapshot. */
class ArrangementController final : private juce::Timer
{
public:
    struct InputChoice
    {
        int channel = -1;      // index into the callback's active inputs, -1 = rig
        juce::String name;
    };

    ArrangementController(ArrangementEngine&, juce::AudioDeviceManager&, std::function<int()> rigLatencySamples);
    ~ArrangementController() override;

    [[nodiscard]] const ArrangementState& state() const noexcept { return current; }
    [[nodiscard]] TimeGrid grid() const noexcept { return TimeGrid::of(current); }
    [[nodiscard]] ArrangementEngine& engine() noexcept { return audio; }

    // Editing. perform() records one undo step.
    void perform(const juce::String& description, const std::function<void(ArrangementState&)>& change);
    /** Applies a change without an undo step (arm, monitor, selection-like state). */
    void modify(const std::function<void(ArrangementState&)>& change);
    // Mouse gestures: every update restarts from the state at beginGesture().
    void beginGesture();
    void updateGesture(const std::function<void(ArrangementState&)>& change);
    void endGesture(const juce::String& description);
    void cancelGesture();
    [[nodiscard]] bool isInGesture() const noexcept { return gestureOrigin != nullptr; }
    bool undo();
    bool redo();
    [[nodiscard]] bool canUndo() const noexcept { return ! undoStack.empty(); }
    [[nodiscard]] bool canRedo() const noexcept { return ! redoStack.empty(); }
    [[nodiscard]] juce::String undoDescription() const { return undoNames.empty() ? juce::String() : undoNames.back(); }

    // Tracks.
    juce::Uuid addTrack(const juce::String& name, int inputChannel);
    void removeTrack(const juce::Uuid& id);
    [[nodiscard]] std::vector<InputChoice> availableInputs() const;

    // Per-track effect chains. The app supplies how chains are created and
    // configured from a SoundState tree; the controller owns their lifetime.
    using FxFactory = std::function<std::shared_ptr<TrackProcessor>()>;
    using FxConfigurator = std::function<void(TrackProcessor&, const juce::ValueTree& settings)>;
    void setTrackFxHandlers(FxFactory factory, FxConfigurator configurator);
    void setTrackFx(const juce::Uuid& trackId, const juce::ValueTree& settings, bool enabled, bool print);

    // Send effects: up to four return tracks (A-D) at the bottom, fed by post-fader sends.
    /** Supplies the effect settings a new return track starts with (e.g. a 100 % wet reverb). */
    using ReturnDefaults = std::function<juce::ValueTree(int slot)>;
    void setReturnDefaults(ReturnDefaults defaults) { returnDefaults = std::move(defaults); }
    /** Adds the next free return track; null when all four exist. */
    juce::Uuid addReturnTrack();
    /** Send level of a track to return slot 0-3 (linear gain, 0 = off). */
    void setSend(const juce::Uuid& trackId, int slot, float gain);

    // Freeze: renders a track through its instrument and effect chain into a
    // file, which then plays instead of the live chain until the track changes.
    // A recording is frozen from the start: what was heard is the file that plays,
    // and its dry original is kept beside it. Thawing such a track plays the
    // originals through the chain (a Rig track gets the rig's sound of the recording
    // as its chain); freezing it again unchanged goes back to what was recorded.
    void freezeTrack(const juce::Uuid& trackId);
    void unfreezeTrack(const juce::Uuid& trackId);
    /** Freezes if needed, then replaces the track's clips by the render and switches its chain off. */
    void flattenTrack(const juce::Uuid& trackId);
    [[nodiscard]] bool isFreezing(const juce::Uuid& trackId) const noexcept { return freezing.count(trackId) > 0; }
    [[nodiscard]] bool isTrackFrozen(const juce::Uuid& trackId) const;
    /** Automatic freeze (on by default): an audio track that plays through an insert chain is
        frozen by itself while the transport rests. The render gives way to playback, recording
        and edits and starts again afterwards. A track thawed by hand stays live (Track::keepLive). */
    void setAutoFreeze(bool enabled);
    [[nodiscard]] bool isAutoFreezeEnabled() const noexcept { return autoFreeze; }
    /** How long the transport must have rested before a track is frozen by itself (tests shorten it). */
    void setAutoFreezeDelayMs(int milliseconds) noexcept { autoFreezeDelayMs = static_cast<juce::uint32>(std::max(0, milliseconds)); }

    // Drum machine and MIDI tracks. The factory creates kits and plugin instruments;
    // the built-in synth of MIDI tracks ("synth") and DrumSynth need none.
    using InstrumentFactory = std::function<std::shared_ptr<TrackInstrument>(const juce::ValueTree& settings)>;
    void setInstrumentFactory(InstrumentFactory factory);
    juce::Uuid addDrumTrack(const juce::String& name = {});
    juce::Uuid addMidiTrack(const juce::String& name = {});
    /** Replaces the sound source of a drum or MIDI track (kit, synth or VST3 settings). */
    juce::Result setTrackInstrument(const juce::Uuid& trackId, const juce::ValueTree& settings);
    /** New settings for a track's tonewheel organ: drawbars, percussion, vibrato and rotary speaker
        change while it sounds, another overdrive replaces the instrument. A track with another
        instrument gets an organ. */
    juce::Result setOrganSettings(const juce::Uuid& trackId, const Organ::Settings&);
    /** Inserts a clip playing patternIndex for the given number of bars. */
    juce::Uuid insertPatternClip(const juce::Uuid& trackId, int patternIndex, juce::int64 start, int bars);
    /** Inserts an empty MIDI clip of the given number of bars on a MIDI track. */
    juce::Uuid insertMidiClip(const juce::Uuid& trackId, juce::int64 start, int bars);
    /** Plays (velocity > 0) or releases a note on the track's instrument, e.g. from the piano roll. */
    void previewNote(const juce::Uuid& trackId, int note, int velocity);
    /** Replaces the notes of a MIDI clip as one undo step. */
    void setClipNotes(const juce::Uuid& clipId, MidiNotes notes, const juce::String& description);
    // Accompaniment from the lead sheet: MIDI tracks whose clips follow the chords.
    using AccompanimentRequest = accompaniment::LayersRequest;
    /** Adds one track per layer (one undo step); returns their ids. */
    std::vector<juce::Uuid> createAccompaniment(const AccompanimentRequest&);
    /** Rock mode: a band from the lead sheet - a rhythm guitar played twice
        (two takes, hard left and right, each through its own amp), a picked
        bass and a drum track that follows the parts of the song. */
    using RockRequest = accompaniment::BandRequest;
    /** Adds the tracks (one undo step); returns their ids. */
    std::vector<juce::Uuid> createRockAccompaniment(const RockRequest&);
    /** A jam track in one go and as one undo step: a chord progression for the lead sheet,
        a tempo, and the tracks that play it - as much of it as wanted. */
    using JamRequest = accompaniment::JamRequest;
    /** Returns the ids of the new tracks. */
    std::vector<juce::Uuid> createJamTrack(const JamRequest&, const juce::String& description = {});
    /** Drum tracks: play the patterns with small variations of timing and force. */
    void setDrumHumanise(const juce::Uuid& trackId, bool on);
    /** New style for an accompaniment track; regenerates and links it again.
        The linked rock guitars play one part: a new rhythm or riff goes to all of them. */
    void setAccompanimentStyle(const juce::Uuid& trackId, const AccompanimentStyle&);
    /** Generates the clips from the chords again (hand edits are replaced) and links the track. */
    void relinkAccompaniment(const juce::Uuid& trackId);
    /** Keeps the notes as they are; chord changes no longer touch them. */
    void unlinkAccompaniment(const juce::Uuid& trackId);
    /** Loops a pattern while the transport is stopped; null id stops it. */
    void setPatternAudition(const juce::Uuid& trackId, int patternIndex);

    /** Decodes files in the background (FFmpeg for other codecs and video)
        and inserts them as clips: one file onto trackIndex, several files or
        an invalid index onto new tracks. */
    void importFiles(const juce::Array<juce::File>& files, int trackIndex, juce::int64 start);

    // Transport.
    void togglePlay();
    void stop();
    /** Starts recording on all armed tracks (arming fallbackTrack if none is armed), or stops it. */
    void toggleRecord(int fallbackTrack);
    /** Loop recording: plays another take of a clip (index into its takes). */
    void selectTake(const juce::Uuid& clipId, int index);
    /** Steps through the takes of these clips (+1 next, -1 previous). */
    void stepTakes(const std::vector<juce::Uuid>& clipIds, int direction);
    void dropOtherTakes(const juce::Uuid& clipId);
    void locate(juce::int64 position);

    // Loop. The range is no undo step of its own and survives undo, unless the undone step moved it itself.
    // While a recording runs the loop stays as it is.
    void setLoop(bool enabled, juce::int64 start, juce::int64 end);
    /** Moves the loop on by its own length (+1) or back (-1); a running playback jumps along. */
    void shiftLoop(int direction);
    /** Doubles (2) or halves (0.5) the loop from its start. */
    void scaleLoop(double factor);
    /** How the loop can be counted in bars when the tempo may follow it (see
        ArrangementState::followsTempo), most plausible first; empty otherwise. */
    [[nodiscard]] std::vector<looptempo::Count> loopCounts() const;
    /** The loop sets the tempo: it counts as bars bars from now on (one undo step). */
    bool fitTempoToLoop(int bars);

    /** Free tempo: nothing is recorded or written yet, the click is off, no loop is set
        and no tempo was typed. The first recording then starts without count-in, and
        tempo, bars and loop are taken from what was played (see looptempo). */
    [[nodiscard]] bool isTempoFree() const noexcept;
    /** A recording in free tempo is running. */
    [[nodiscard]] bool isRecordingFree() const noexcept { return recordFree && audio.isRecording(); }
    /** A recording runs round the loop; every pass becomes a take. */
    [[nodiscard]] bool isRecordingLoop() const noexcept { return recordLoopEnd > recordLoopStart && audio.isRecording(); }
    /** Called when a free recording became the first loop: bars and tempo as counted. */
    std::function<void(int bars, double bpm)> onFreeLoop;
    /** The range exports render (both 0: the whole song). */
    void setExportRange(juce::int64 start, juce::int64 end);
    /** Re-amping: plays this track into the live rig instead of the guitar (null: off). */
    void setReampSource(const juce::Uuid& trackId);
    void setTempo(double bpm, int beatsPerBar, int beatUnit);
    void setCountIn(bool enabled) noexcept { countIn = enabled; }
    [[nodiscard]] bool isCountInEnabled() const noexcept { return countIn; }
    void setManualLatencyMs(double value) noexcept { latencyOffsetMs = value; }
    [[nodiscard]] double manualLatencyMs() const noexcept { return manualLatency(); }
    /** Source of the interface's measured round trip in samples (-1: none, use the driver's values). */
    void setMeasuredDeviceLatency(std::function<int()> source) { measuredDeviceLatency = std::move(source); }
    /** Source of the live rig's sound (SoundState tree), asked at the start of a recording:
        the chain a recording of the rig plays through once its track is thawed. */
    void setRigSound(std::function<juce::ValueTree()> source) { rigSound = std::move(source); }

    // Project.
    void newProject();
    juce::Result openProject(const juce::File& file);
    juce::Result save();
    juce::Result saveAs(const juce::File& file);
    [[nodiscard]] juce::File projectFile() const noexcept { return project; }
    [[nodiscard]] bool hasUnsavedChanges() const noexcept { return dirty; }
    /** For changes made directly on a TrackMixer (volume, pan, mute, solo). */
    void markDirty() noexcept { dirty = true; }
    /** Renders on a background thread: the master mix into target, or with
        stems = true one file per non-empty track into the folder target. */
    void exportAudio(const juce::File& target, codecs::ExportFormat format, bool stems,
                     std::function<void(juce::Result)> done, const juce::Uuid& singleTrack = juce::Uuid::null());
    /** While exporting: 0 ... 1 over all files, else -1. */
    [[nodiscard]] double exportProgress() const noexcept { return exporting ? exportStatus->fraction.load() : -1.0; }
    /** The export is converting with FFmpeg (no finer progress then). */
    [[nodiscard]] bool exportConverting() const noexcept { return exporting && exportStatus->converting.load(); }
    /** Stops a running export; its files are removed. */
    void cancelExport() noexcept { exportStatus->cancel = true; }

    [[nodiscard]] int pendingWork() const noexcept { return stretcher.pendingJobs() + loadsInFlight; }
    [[nodiscard]] bool isRendering(const Clip& clip) const noexcept { return clip.needsStretch() && ! clip.hasCurrentRender(); }

    std::function<void()> onChanged;
    std::function<void(const juce::String&)> onMessage;

private:
    void timerCallback() override;
    void afterChange(bool structural);
    void publish();
    void ensureSources();
    void ensureRenders();
    void assignSource(const juce::File& file, const AudioDataPtr& data);
    void assignRender(const AudioDataPtr& source, double ratio, double pitch, const AudioDataPtr& rendered);
    void forEachState(const std::function<void(ArrangementState&)>& visit);
    void loadAsync(const juce::File& file, std::function<void(AudioDataPtr, juce::String)> done);
    void finishRecording();
    /** A recording in free tempo as the first loop; false if it is none (too long, too short, its tracks gone). */
    using LoadedTakes = std::vector<std::pair<ArrangementEngine::Take, AudioDataPtr>>;
    /** The dry original recorded beside a take, and the sound the take was made with. */
    struct RecordedOriginal
    {
        juce::File file;
        juce::ValueTree sound;
        juce::String key;
    };
    using Originals = std::map<juce::String, std::pair<juce::Uuid, RecordedOriginal>>; // by the path of the recording
    bool placeFreeLoop(const LoadedTakes&, const Originals&);
    static void attachOriginals(ArrangementState&, const Originals&);
    /** Thaws a track that rests on its recordings: the originals play through the chain. */
    void thawRecordings(const juce::Uuid& trackId);
    void pushUndo(ArrangementState before, const juce::String& description);
    /** Turns the notes played during the recording into clips on the armed MIDI tracks; returns the note count. */
    int finishMidiRecording();
    void message(const juce::String& text) const { if (onMessage) onMessage(text); }
    [[nodiscard]] double manualLatency() const noexcept { return latencyOffsetMs; }
    [[nodiscard]] juce::File audioDirectory() const { return project.getParentDirectory().getChildFile("Audio"); }
    [[nodiscard]] static juce::File defaultProjectFile();
    void syncEngine();
    void instantiateFx();
    void ensureInstruments();
    std::shared_ptr<TrackInstrument> createInstrument(const juce::ValueTree& settings, int blockSize);
    std::shared_ptr<TrackProcessor> createProcessor(const juce::ValueTree& settings);
    /** Takes the chains of these tracks out of live playback for exclusive offline use. */
    void detachFx(const std::set<juce::Uuid>& tracks);
    /** Gives detached chains back to live playback with fresh (reset) state. */
    void reattachFx(const std::set<juce::Uuid>& tracks);
    struct IdleFreeze;
    /** idle: an automatic freeze - quiet, at low priority, can be cancelled. Returns whether the render started. */
    bool startFreeze(const juce::Uuid& trackId, std::function<void(std::shared_ptr<const FrozenRender>)> done,
                     std::shared_ptr<IdleFreeze> idle = nullptr);
    void reportThawedTracks();
    /** Timer: starts the automatic freeze of the next track that wants one, once the transport has rested. */
    void autoFreezeTick();
    /** Stops a running automatic freeze and gives its chain back to live playback before returning. */
    void cancelIdleFreeze();
    void releaseRecordingArm();
    /** Cancels the automatic freeze if its track changed or went live. */
    void checkIdleFreeze();
    /** Forgets a render that was replaced: frees its memory and deletes its file, unless another track plays it. */
    void dropRender(const juce::Uuid& trackId, const std::shared_ptr<const FrozenRender>& render);

    ArrangementEngine& audio;
    juce::AudioDeviceManager& devices;
    std::function<int()> rigLatency;
    std::function<int()> measuredDeviceLatency;
    std::function<juce::ValueTree()> rigSound;
    std::map<juce::Uuid, RecordedOriginal> takeOriginals; // per track: the original the running recording writes
    ArrangementState current;
    std::vector<ArrangementState> undoStack, redoStack;
    std::vector<juce::String> undoNames, redoNames;
    std::vector<char> undoMovesLoop, redoMovesLoop; // the step itself changed the loop: undoing it restores the loop too
    std::unique_ptr<ArrangementState> gestureOrigin;
    juce::File project;
    bool dirty = false;
    bool countIn = true;
    double latencyOffsetMs = 0.0;
    std::map<juce::Uuid, juce::int64> takeLatency;
    juce::int64 recordLoopStart = 0, recordLoopEnd = 0; // loop at the start of the recording (empty: none)
    bool recordFree = false;   // the running recording was started in free tempo
    FxFactory fxFactory;
    FxConfigurator fxConfigurator;
    InstrumentFactory instrumentFactory;
    ReturnDefaults returnDefaults;
    std::set<juce::Uuid> detachedFx;  // chains in offline use (export, freeze)
    std::set<juce::Uuid> freezing;
    bool autoFreeze = true;
    bool recordingLive = false;                 // a recording runs: armed frozen tracks play through their chain
    juce::Uuid armedForRecording;               // track the running recording armed by itself
    std::shared_ptr<IdleFreeze> idleFreeze;     // the running automatic freeze (one at a time)
    std::map<juce::Uuid, juce::String> autoFreezeFailed; // track -> signature it could not be frozen with
    juce::uint32 autoFreezeDelayMs = 2000;      // two quiet seconds: nobody listens to the chains or works on the tracks
    juce::uint32 lastBusy = 0;                  // last playback, recording or edit (milliseconds)
    std::set<juce::Uuid> frozenBefore; // to report tracks that were thawed by an edit
    bool exporting = false;
    struct ExportStatus
    {
        std::atomic<double> fraction { 0.0 };
        std::atomic<bool> converting { false }, cancel { false };
    };
    std::shared_ptr<ExportStatus> exportStatus = std::make_shared<ExportStatus>(); // shared with the export thread

    StretchService stretcher;
    juce::ThreadPool loader { juce::ThreadPoolOptions {}.withThreadName("Audio loader").withNumberOfThreads(2) };
    std::map<juce::String, std::weak_ptr<const AudioData>> loadedFiles;
    std::map<juce::String, bool> loading;
    int loadsInFlight = 0;
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
};
} // namespace daw
