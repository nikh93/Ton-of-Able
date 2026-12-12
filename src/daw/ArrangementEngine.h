#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <limits>
#include <memory>
#include <set>
#include <vector>

#include <juce_audio_formats/juce_audio_formats.h>

#include "Arrangement.h"

namespace daw
{
/** Options for ArrangementEngine::renderOffline (mixdown, stems, freezing). */
struct OfflineRender
{
    int onlyTrack = -1;         // >= 0: just this track (a return track renders what the others send to it)
    bool preFader = false;      // with onlyTrack: unity gain, centred, no sends (freezing)
    bool useProcessors = false; // run the tracks' effect chains; the caller must own them exclusively
    int processorBlock = 512;   // the chains' prepared maximum block size
    const std::vector<TrackInstrument*>* instruments = nullptr; // offline instrument copies per track
};

/** Realtime side of the arrangement: transport, multitrack playback, input
    monitoring, metronome/count-in and multitrack recording.

    The message thread publishes immutable Snapshots; process() never
    allocates, locks or touches the disk. Recording uses one ThreadedWriter
    per armed track, whose disk thread performs all file I/O. */
class ArrangementEngine final
{
public:
    struct ClipRender
    {
        juce::int64 start = 0, length = 0, fadeIn = 0, fadeOut = 0;
        double offset = 0.0, ratio = 1.0;
        const AudioData* original = nullptr;
        const AudioData* stretched = nullptr; // preferred when present
        float gain = 1.0f;
        int pattern = -1;                     // drum pattern clip
        const MidiNotes* notes = nullptr;     // MIDI clip
    };

    struct TrackRender
    {
        juce::Uuid id;
        TrackMixer* mixer = nullptr;
        TrackFx* fx = nullptr;
        TrackProcessor* processor = nullptr; // null when the track has no chain
        std::vector<ClipRender> clips; // sorted, non-overlapping
        bool armed = false;
        bool monitorInput = false;
        int inputChannel = -1;
        bool drums = false;           // drum or MIDI track: its instrument plays the clips
        bool midi = false;            // MIDI track: armed, it plays the MIDI keyboards
        TrackInstrument* instrument = nullptr;
        const std::vector<DrumPattern>* patterns = nullptr;
        bool humanise = false;        // drum patterns with small variations of timing and force
        int returnSlot = -1;          // >= 0: return track fed by the sends
        bool frozen = false;          // clips hold the frozen render, chain and instrument are skipped
        bool printed = false;         // clips hold what was recorded through the chain: it is skipped on them
    };

    struct Snapshot
    {
        std::vector<TrackRender> tracks;
        std::vector<AudioDataPtr> retainedAudio;
        std::vector<std::shared_ptr<TrackMixer>> retainedMixers;
        std::vector<std::shared_ptr<TrackFx>> retainedFx;
        std::vector<std::shared_ptr<TrackProcessor>> retainedProcessors;
        std::vector<const TrackProcessor*> detachedProcessors; // in offline use (export, freeze)
        std::vector<std::shared_ptr<TrackInstrument>> retainedInstruments;
        std::vector<std::shared_ptr<const std::vector<DrumPattern>>> retainedPatterns;
        std::vector<std::shared_ptr<const MidiNotes>> retainedNotes;
        double samplesPerStep = 6000.0;       // one sixteenth note
        std::array<int, maximumReturns> returnTracks { -1, -1, -1, -1 }; // index into tracks per slot
        int reampTrack = -1;                  // index of the track feeding the live rig, or -1
        bool keyboardTaken = false;           // an armed MIDI track plays the MIDI keyboards
    };


    using OfflineRender = daw::OfflineRender;

    struct RecordTarget
    {
        juce::Uuid trackId;
        int inputChannel = -1; // -1 = processed rig (stereo)
        juce::File file;
        int channels = 2;      // 1 for a dry mono input without printed effects
        /** The dry original beside the track's recording (mono): the rig's input for a Rig
            track, the device input for a track that records what its chain plays. */
        bool original = false;
    };

    struct Take
    {
        RecordTarget target;
        juce::int64 startPosition = 0; // transport position of the first recorded sample
        juce::int64 samples = 0;
        bool overflowed = false;
    };

    static constexpr juce::int64 punchAtNextBlock = std::numeric_limits<juce::int64>::min();
    static constexpr int maximumRecordTracks = 32;

    ArrangementEngine();
    ~ArrangementEngine();
    ArrangementEngine(const ArrangementEngine&) = delete;
    ArrangementEngine& operator=(const ArrangementEngine&) = delete;

    /** Which frozen tracks play through their live chain instead of their render. */
    enum class ArmedTracks
    {
        frozen,       // none: offline renders
        liveInput,    // the device: armed tracks that listen to their input or play the MIDI keyboards
        liveRecording // the device while recording: every armed track
    };

    /** detachedFx: tracks whose effect chain is in offline use (export, freeze) and must not run live. */
    [[nodiscard]] static std::shared_ptr<const Snapshot> buildSnapshot(const ArrangementState&, const std::set<juce::Uuid>* detachedFx = nullptr,
                                                                       ArmedTracks armed = ArmedTracks::frozen);

    // Message thread.
    void publish(std::shared_ptr<const Snapshot>);
    [[nodiscard]] std::shared_ptr<const Snapshot> currentSnapshot() const { return owned; }
    void releaseRetiredSnapshots();
    /** Waits (briefly) until no audio callback can still use an older snapshot. */
    void waitForAudioCallbacks() const;
    juce::Result startRecording(const std::vector<RecordTarget>&, double sampleRate, juce::int64 punchIn);
    std::vector<Take> stopRecording();

    // Transport: lock-free, any thread.
    void play() noexcept { playing.store(true); }
    void stop() noexcept { playing.store(false); }
    [[nodiscard]] bool isPlaying() const noexcept { return playing.load(); }
    [[nodiscard]] bool isRecording() const noexcept { return recording.load(); }
    void setPosition(juce::int64) noexcept;
    [[nodiscard]] juce::int64 position() const noexcept { return playhead.load(std::memory_order_relaxed); }
    [[nodiscard]] juce::int64 punchInPosition() const noexcept { return punchIn.load(); }
    void setLoop(bool enabled, juce::int64 start, juce::int64 end) noexcept;
    void setTempo(double bpm, int beatsPerBar, int beatUnit) noexcept;
    void setMetronome(bool enabled) noexcept { metronome.store(enabled); }
    [[nodiscard]] bool isMetronomeOn() const noexcept { return metronome.load(); }
    void setMasterGainDb(float value) noexcept { masterDb.store(juce::jlimit(-60.0f, 12.0f, value)); }
    [[nodiscard]] float masterGainDb() const noexcept { return masterDb.load(); }
    [[nodiscard]] float takeMasterMeter() noexcept { return masterMeter.exchange(0.0f); }
    /** Loops one pattern of a drum track while the transport is stopped
        (trackIndex < 0 stops it). */
    void setPatternAudition(int trackIndex, int patternIndex) noexcept;
    [[nodiscard]] int auditionTrack() const noexcept { return auditionTrackIndex.load(); }
    /** Current step of the audition loop, -1 if none is running. */
    [[nodiscard]] int auditionStep() const noexcept { return auditionStepNow.load(); }

    /** Audio thread, before the live rig: while playing, renders the re-amp
        track's clips (dry, at the position process() will play next) into mono
        and returns true; otherwise leaves mono alone and returns false. */
    bool renderReampInput(float* mono, int numSamples) noexcept;
    /** Audio thread: an armed MIDI track takes the MIDI keyboards (the live rig then does not). */
    [[nodiscard]] bool takesKeyboard() noexcept;
    /** Audio thread, before process(): the MIDI keyboard input of this callback, or null. */
    void setKeyboard(const juce::MidiBuffer* keyboard) noexcept { keyboardInput = keyboard; }
    /** Audio thread, around process(): what the live rig was fed in this block (its dry
        input), kept as the original of a recording of the rig. */
    void setRigInput(const float* dry) noexcept { rigInput = dry; }
    /** Audio thread, after process(): how long each track of the snapshot took in that call
        (clips, instrument, chain and mixing), in nanoseconds - for the diagnostics. */
    static constexpr int maximumTimedTracks = 64;
    [[nodiscard]] const std::uint32_t* trackTimes() const noexcept { return trackNanos.data(); }
    [[nodiscard]] int timedTracks() const noexcept { return timedTrackCount; }
    /** Message thread, after stopRecording(): what was played into armed MIDI tracks
        (transport positions, from the punch-in on). */
    [[nodiscard]] std::vector<edit::RecordedMidiEvent> takeRecordedMidi();

    // Device lifecycle and audio thread.
    void prepare(double sampleRate, int maximumBlockSize);
    [[nodiscard]] double preparedSampleRate() const noexcept { return sampleRate.load(); }
    [[nodiscard]] int maximumBlockSize() const noexcept { return maximumBlock > 0 ? maximumBlock : 512; }
    /** inputs: raw device inputs. rig: processed stereo rig output, recorded
        by tracks whose input is the rig. Playback, monitoring and the click
        are added to out. */
    void process(const float* const* inputs, int numInputs,
                 const float* rigLeft, const float* rigRight,
                 float* outLeft, float* outRight, int numSamples) noexcept;

    /** Offline mixdown of [start, start + numSamples) into left/right (overwritten).
        With onlyTrack the track is rendered with its volume and pan, ignoring mute/solo. */
    static void renderOffline(const Snapshot&, juce::int64 start, int numSamples, float* left, float* right,
                              juce::AudioBuffer<float>& scratch, const OfflineRender& options = {});

private:
    struct RecordSlot
    {
        std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> owner;
        std::atomic<juce::AudioFormatWriter::ThreadedWriter*> writer { nullptr };
        std::atomic<juce::int64> written { 0 };
        std::atomic<bool> overflowed { false };
        RecordTarget target;
    };

    void processChunk(const float* const* inputs, int numInputs, const float* rigLeft, const float* rigRight,
                      float* outLeft, float* outRight, int offset, int numSamples) noexcept;
    void renderTracks(const Snapshot&, const float* const* inputs, int numInputs, const float* rigLeft, const float* rigRight,
                      juce::int64 position, int inputOffset, int mixOffset, int length, bool playingNow, bool recordingNow,
                      float* mixLeft, float* mixRight) noexcept;
    void recordTrack(const juce::Uuid& trackId, bool original, const float* left, const float* right, juce::int64 position, int length) noexcept;
    [[nodiscard]] bool recordsOriginal(const juce::Uuid& trackId) const noexcept;
    void renderClick(juce::int64 position, float* outLeft, float* outRight, int length) const noexcept;
    /** Keyboard note-ons/offs inside [inputOffset, inputOffset + length) of the callback as events. */
    int keyboardEvents(int inputOffset, int length, DrumEvent* out, int maxEvents) const noexcept;
    void recordKeyboard(juce::int64 position, int inputOffset, int length) noexcept;

    std::atomic<const Snapshot*> live { nullptr };
    std::shared_ptr<const Snapshot> owned;
    std::vector<std::shared_ptr<const Snapshot>> retired;
    std::atomic<int> callbacksInFlight { 0 };

    std::atomic<bool> playing { false }, recording { false }, metronome { false };
    std::atomic<juce::int64> playhead { 0 };
    std::atomic<juce::int64> pendingLocate { std::numeric_limits<juce::int64>::min() };
    std::atomic<juce::int64> punchIn { punchAtNextBlock };
    std::atomic<bool> punchedIn { false }; // recording has passed the punch-in (loop passes record from their start)
    std::atomic<bool> loopEnabled { false };
    std::atomic<juce::int64> loopStart { 0 }, loopEnd { 0 };
    std::atomic<double> bpm { 120.0 };
    std::atomic<int> beatsPerBar { 4 }, beatUnit { 4 };
    std::atomic<float> masterDb { 0.0f };
    std::atomic<float> masterMeter { 0.0f };
    std::atomic<double> sampleRate { 0.0 };

    const juce::MidiBuffer* keyboardInput = nullptr;
    const float* rigInput = nullptr;
    std::array<std::uint32_t, maximumTimedTracks> trackNanos {};
    int timedTrackCount = 0;
    bool flushNotes = false;   // stop, jump or loop pass: release every instrument note once
    bool wasPlaying = false;
    static constexpr int maximumRecordedMidi = 16384;
    std::array<edit::RecordedMidiEvent, maximumRecordedMidi> recordedMidi;
    std::atomic<int> recordedMidiCount { 0 };

    float currentMaster = 1.0f;
    int maximumBlock = 0;
    juce::AudioBuffer<float> trackBuffer, mixBuffer, monoBuffer, instrumentBuffer, returnBuffer, reampBuffer;
    static constexpr int maximumEvents = 512;
    std::array<DrumEvent, maximumEvents> events;
    std::atomic<int> auditionTrackIndex { -1 }, auditionPatternIndex { 0 }, auditionStepNow { -1 };
    std::atomic<int> auditionGeneration { 0 };
    int auditionSeenGeneration = -1;
    juce::int64 auditionPosition = 0;
    std::vector<float> silence;

    juce::TimeSliceThread diskThread { "Arrangement recorder" };
    std::array<RecordSlot, 2 * maximumRecordTracks> slots; // a recording and its original
    std::atomic<int> slotCount { 0 };
};
} // namespace daw
