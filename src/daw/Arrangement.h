#pragma once

#include <array>
#include <atomic>
#include <memory>
#include <optional>
#include <vector>

#include <juce_data_structures/juce_data_structures.h>
#include <juce_graphics/juce_graphics.h>

#include "AudioData.h"
#include "Drums.h"

namespace daw
{
/** Number of return tracks (send effects A-D). */
constexpr int maximumReturns = 4;

// Mixer values are shared between the UI and the audio thread and are changed
// without rebuilding the playback snapshot, so fader moves are glitch-free.
struct TrackMixer
{
    std::atomic<float> volumeDb { 0.0f };
    std::atomic<float> pan { 0.0f };      // -1 = left, +1 = right
    std::atomic<bool> muted { false };
    std::atomic<bool> soloed { false };
    std::atomic<float> meter { 0.0f };    // written by the audio thread
    // Post-fader send levels (linear gain, 0 = off) to the return tracks A-D.
    std::array<std::atomic<float>, maximumReturns> sendGain {};

    // Audio-thread state for click-free gain changes.
    float currentLeft = 0.0f, currentRight = 0.0f;
    bool gainInitialised = false;
    std::array<float, maximumReturns> currentSend {};
};

/** A track's insert chain (NAM pedal/amp, IR, EQs, effects, VST3). The app
    implements it with RigChain; the arrangement only needs this interface. */
struct TrackProcessor
{
    virtual ~TrackProcessor() = default;
    /** Message thread, never while the processor is in a published snapshot
        and the device is running. */
    virtual void prepare(double sampleRate, int maximumBlockSize) = 0;
    /** Audio thread: mono input (may be modified) to stereo output. */
    virtual void process(float* mono, float* left, float* right, int numSamples) noexcept = 0;
    /** Audio thread: stereo in place (playback, returns). The default sums to
        mono; chains that keep stereo override it. scratch: numSamples floats. */
    virtual void processStereo(float* left, float* right, float* scratch, int numSamples) noexcept
    {
        for (int sample = 0; sample < numSamples; ++sample)
            scratch[sample] = 0.5f * (left[sample] + right[sample]);
        process(scratch, left, right, numSamples);
    }
    [[nodiscard]] virtual int latencySamples() const = 0;
    /** Any thread: models asked for (also by prepare()) are not in place yet - an
        offline render started now would miss them. */
    [[nodiscard]] virtual bool isLoading() const noexcept { return false; }
    /** Message thread: the settings with the current state of hosted plugins
        (edited in their own windows), or an invalid tree if nothing changed. */
    [[nodiscard]] virtual juce::ValueTree currentSettings(const juce::ValueTree&) { return {}; }
};

/** Per-track effect settings, shared by all undo states of a track.
    Insert: recorded dry, the chain runs on playback (editable afterwards).
    Print: the chain runs on the input and is recorded into the take. */
struct TrackFx
{
    std::shared_ptr<TrackProcessor> processor;
    std::atomic<bool> enabled { false };
    std::atomic<bool> printWhileRecording { false };
    /** The chain is the sound of the track's dry originals, not an effect on top of its
        recordings. Always so on a dry-input track; on a Rig track from its first thaw on. */
    std::atomic<bool> makesSound { false };
    juce::ValueTree settings; // SoundState tree, message thread only
};

/** The sound source of a drum track; shared by all undo states of a track. */
struct InstrumentSlot
{
    std::shared_ptr<TrackInstrument> instrument;
    juce::ValueTree settings = builtInInstrumentSettings(); // message thread only
};

struct ArrangementState;

/** A track rendered offline through its instrument and effect chain ("freeze").
    Playback uses this file instead of the live chain while the signature
    (clips, patterns, instrument, effects, tempo) still matches the track. */
struct FrozenRender
{
    juce::File file;
    AudioDataPtr data;               // null while loading
    juce::String signature;
};

/** A note of a MIDI clip. Times are in quarter notes ("beats" below) from the
    clip's content start, so notes follow the tempo. */
struct MidiNote
{
    double start = 0.0;
    double length = 1.0;
    int pitch = 60;       // MIDI note number
    int velocity = 100;   // 1 ... 127

    [[nodiscard]] double end() const noexcept { return start + length; }
    bool operator==(const MidiNote&) const = default;
};
using MidiNotes = std::vector<MidiNote>;

/** A chord of the lead sheet, in bars from the song start (0.5 = second half
    of the first bar), so it follows tempo and time signature. */
struct ChordSymbol
{
    double bar = 0.0;
    double length = 1.0; // 1 = whole bar, 0.5 = half bar
    juce::String name;   // e.g. "Am7", "G/H", "F#m7b5"

    [[nodiscard]] double end() const noexcept { return bar + length; }
    bool operator==(const ChordSymbol&) const = default;
};

/** A part of the song in the chord progression editor: a progression (chord
    names, bars separated by "|") written over a range of bars, repeated. */
struct ChordSection
{
    juce::String name;
    int firstBar = 0;    // 0-based
    int bars = 4;
    juce::String text;   // e.g. "Am | F | C G/H | Dm7 G"
    juce::String key;    // shown only, e.g. "A Äolisch"
    // The song's dynamics over this part: how loud and dense everything that is
    // generated plays, 0 (hardly anything) ... 1 (all out), at the part's start
    // and at its end (a rise or a fall in between). Below 0: none given.
    float level = -1.0f;
    float levelEnd = -1.0f;
    [[nodiscard]] bool hasLevel() const noexcept { return level >= 0.0f; }
    [[nodiscard]] float endLevel() const noexcept { return levelEnd >= 0.0f ? levelEnd : level; }
    bool operator==(const ChordSection&) const = default;
};

/** A part of a drum track in the drum arrangement editor: a groove over a
    range of bars, with a fill every few bars and a crash on its first beat. */
struct DrumSection
{
    juce::String name;
    int firstBar = 0;     // 0-based
    int bars = 8;
    juce::String groove;  // pattern name on the track; empty = no drums in this range
    juce::String fill;    // pattern name; empty = no fill
    int fillEvery = 0;    // bars; 0 = only in the last bar, < 0 = never
    bool crash = true;    // crash cymbal on the first beat
    bool operator==(const DrumSection&) const = default;
};

/** How a track accompanies the lead sheet ("Begleitung aus Akkorden"). */
struct AccompanimentStyle
{
    // pad, bass and shimmer are the atmospheric synth layers; guitar, rockBass
    // and organ are the rock mode (power chords, a bass that plays with the kick drum, held organ chords).
    enum class Layer { pad, bass, shimmer, guitar, rockBass, organ };
    Layer layer = Layer::pad;
    int range = 1;   // 0 low, 1 middle, 2 high
    int colour = 1;  // 0 as written, 1 subtle (add9), 2 rich (7, 9, 11, 13)
    int rhythm = 1;  // shimmer: 0 quarters, 1 eighths, 2 sixteenths; rock guitar and organ: 0 as in a verse, 1 by song part, 2 as in a chorus
    int take = 0;    // rock guitar: doubled tracks play different takes (timing and dynamics differ)
    int riff = 0;    // rock guitar: the rhythm it plays (accompaniment::riffNames)
    [[nodiscard]] bool isRock() const noexcept { return layer == Layer::guitar || layer == Layer::rockBass || layer == Layer::organ; }
    bool operator==(const AccompanimentStyle&) const = default;
};

/** A track generated from the chords. While linked, its clips follow every
    change of the lead sheet; editing the clips by hand ends the link (the
    signature of the generated clips no longer matches). */
struct Accompaniment
{
    AccompanimentStyle style;
    bool linked = true;
    juce::String signature; // of the clips as generated
    bool operator==(const Accompaniment&) const = default;
};

/** A drum track that follows the song's parts (as an accompaniment follows the chords):
    made in a style, and made anew whenever the parts, their dynamics or the tempo change -
    until its sections or clips are edited by hand. */
struct DrumFollow
{
    juce::String genre;      // a style of grooves::genres
    int variant = 0;         // which of the style's grooves and fills were rolled
    bool linked = true;
    juce::String signature;  // of the sections and clips as generated
    juce::String source;     // of the song they were generated from
    bool operator==(const DrumFollow&) const = default;
};

/** One region of a source file placed on the timeline.

    Timeline values (start, length, fades) are in project samples. offset is
    the clip start inside the *original* source, so changing the stretch ratio
    keeps the same audio material at the clip start. */
struct Clip
{
    juce::Uuid id;
    juce::String name;
    juce::File file;
    juce::int64 sourceSamples = 0;   // length of the original source
    AudioDataPtr source;             // null while loading
    AudioDataPtr stretched;          // Rubber Band render for renderedRatio/renderedPitch
    double renderedRatio = 1.0;
    double renderedPitch = 0.0;
    // A recording keeps its dry original beside the sound that was recorded: sample for
    // sample parallel to file, so every edit of the clip holds for both. file is what
    // was heard (the print); the original plays through the chain once the track is thawed.
    juce::File dryFile;
    AudioDataPtr dry;                // loaded only while the track plays its originals
    AudioDataPtr dryStretched;
    double dryRenderedRatio = 1.0;
    double dryRenderedPitch = 0.0;
    juce::String soundKey;           // tells recordings made with different sounds apart

    juce::int64 start = 0;
    juce::int64 length = 0;
    double offset = 0.0;
    double stretchRatio = 1.0;       // > 1 = longer and slower
    double pitchSemitones = 0.0;
    float gainDb = 0.0f;
    juce::int64 fadeIn = 0;
    juce::int64 fadeOut = 0;
    int pattern = -1;                // >= 0: drum pattern clip (no audio source)
    // MIDI clip (no audio source): its notes, shared and replaced as a whole on edits.
    // Like a pattern, offset is the content time in samples at the clip start.
    std::shared_ptr<const MidiNotes> notes;
    // Loop recording: every pass is a take in the same file. takes[i] is the
    // source position of take i at the clip's start; offset belongs to activeTake.
    std::vector<double> takes;
    int activeTake = 0;

    static constexpr juce::int64 patternSourceSamples = juce::int64(1) << 40;
    [[nodiscard]] bool isPattern() const noexcept { return pattern >= 0; }
    [[nodiscard]] bool isMidi() const noexcept { return notes != nullptr; }
    /** Pattern and MIDI clips: no audio, played by the track's instrument, follow the tempo. */
    [[nodiscard]] bool isGenerated() const noexcept { return isPattern() || isMidi(); }
    [[nodiscard]] bool hasTakes() const noexcept { return takes.size() > 1; }
    [[nodiscard]] juce::int64 end() const noexcept { return start + length; }
    [[nodiscard]] bool needsStretch() const noexcept;
    [[nodiscard]] bool hasCurrentRender() const noexcept;
    [[nodiscard]] bool hasCurrentDryRender() const noexcept;
    [[nodiscard]] bool hasOriginal() const noexcept { return dryFile != juce::File(); }
    /** Longest possible timeline length given offset and stretch. */
    [[nodiscard]] juce::int64 maximumLength() const noexcept;
    /** Original-source position that plays at timeline position t. */
    [[nodiscard]] double sourcePositionAt(juce::int64 timelinePosition) const noexcept;
};

struct Track
{
    juce::Uuid id;
    juce::String name;
    juce::Colour colour;
    std::shared_ptr<TrackMixer> mixer = std::make_shared<TrackMixer>();
    std::shared_ptr<TrackFx> fx = std::make_shared<TrackFx>();
    bool armed = false;
    bool monitorInput = true;
    int inputChannel = -1;           // -1 = processed NAM rig (stereo), >= 0 = dry device input
    std::vector<Clip> clips;         // sorted by start, never overlapping
    bool drums = false;              // drum track: pattern clips played by its instrument
    bool midi = false;               // MIDI track: MIDI clips played by its instrument
    std::vector<DrumPattern> patterns;
    bool humanise = false;           // drum track: the patterns are played with small, repeatable variations of timing and force
    std::shared_ptr<InstrumentSlot> instrument = std::make_shared<InstrumentSlot>();
    int returnSlot = -1;             // >= 0: return track (send effect A-D), fed only by sends
    std::shared_ptr<const FrozenRender> frozen;
    bool keepLive = false;           // thawed by hand: the automatic freeze leaves the track alone until it is frozen by hand
    bool originals = false;          // thawed: its recordings play their dry originals through the chain
    juce::ValueTree recordedSound;   // SoundState of the latest recording (never changed in place): the chain a thaw starts from
    std::optional<Accompaniment> accompaniment; // MIDI track generated from the chords
    std::vector<DrumSection> drumSections;      // drum tracks: the parts of the drum arrangement editor
    std::optional<DrumFollow> drumFollow;       // drum tracks: generated from the song's parts

    [[nodiscard]] bool isReturn() const noexcept { return returnSlot >= 0; }
    /** Drum and MIDI tracks: an instrument makes the sound. */
    [[nodiscard]] bool hasInstrument() const noexcept { return drums || midi; }
    /** True when the track has a frozen render that matches its current content. */
    [[nodiscard]] bool isFrozen(const ArrangementState& state) const;
    /** An audio track whose clips play through an insert chain: what the automatic freeze takes care of. */
    [[nodiscard]] bool playsThroughChain() const;
    /** Some recording of the track has its dry original. */
    [[nodiscard]] bool hasOriginals() const noexcept;
    /** See TrackFx::makesSound. */
    [[nodiscard]] bool chainMakesSound() const noexcept { return inputChannel >= 0 || fx->makesSound.load(); }
    /** The recordings play their dry originals through the chain (thawed), not what was recorded. */
    [[nodiscard]] bool playsOriginals() const;
    /** Frozen from the recording on: the track plays what was recorded and keeps the originals for a thaw. */
    [[nodiscard]] bool restsOnPrints() const { return hasOriginals() && ! playsOriginals(); }
    /** The chain is skipped on the clips: its sound is in the recordings already. */
    [[nodiscard]] bool printsCarryChain() const { return restsOnPrints() && chainMakesSound(); }
    /** Armed and listening to its input through the chain: such a track stays live. */
    [[nodiscard]] bool monitorsInput() const noexcept { return armed && inputChannel >= 0 && monitorInput; }
    [[nodiscard]] juce::int64 contentEnd() const noexcept;
};

struct ArrangementState
{
    std::vector<Track> tracks;
    double sampleRate = 48000.0;
    double bpm = 120.0;
    int beatsPerBar = 4;
    int beatUnit = 4;
    /** The tempo was set by hand. Without that, an empty project takes it from the first recording (see looptempo). */
    bool tempoSet = false;
    bool loopEnabled = false;
    juce::int64 loopStart = 0;
    juce::int64 loopEnd = 0;
    /** Lead sheet: chords sorted by bar, never overlapping. */
    std::vector<ChordSymbol> chords;
    /** The sections of the chord progression editor (kept to edit them again). */
    std::vector<ChordSection> chordSections;
    /** Export range; empty (end <= start) means the whole song. */
    juce::int64 exportStart = 0;
    juce::int64 exportEnd = 0;
    /** Re-amping: this track's playback feeds the live rig instead of the guitar
        (for this session; not saved with the project). */
    juce::Uuid reampSource;

    /** The re-amp source track, if set and usable (an audio track). */
    [[nodiscard]] const Track* reampTrack() const noexcept;
    /** The track's recordings are read as their dry originals: thawed, or feeding the live rig (re-amping). */
    [[nodiscard]] bool usesOriginals(const Track& track) const { return track.playsOriginals() || (track.hasOriginals() && reampTrack() == &track); }
    /** Where play and record start from: with the loop on, a position outside
        the loop jumps to the loop start; inside it playback starts where it is. */
    [[nodiscard]] juce::int64 playStart(juce::int64 position) const noexcept;
    [[nodiscard]] bool hasLoop() const noexcept { return loopEnd > loopStart; }
    /** Nothing recorded, imported or written yet: no clips and no chords. */
    [[nodiscard]] bool isBlank() const noexcept;
    /** Chords, drum patterns or MIDI clips: content that is counted in bars and moves with the tempo.
        Without it the tempo may follow the audio (a loop counted as so many bars). */
    [[nodiscard]] bool followsTempo() const noexcept;
    [[nodiscard]] bool hasExportRange() const noexcept { return exportEnd > exportStart; }
    /** What an export renders: the export range, or the whole song without one. */
    [[nodiscard]] std::pair<juce::int64, juce::int64> exportRange() const noexcept;

    [[nodiscard]] juce::int64 endSample() const noexcept;
    [[nodiscard]] Track* findTrack(const juce::Uuid& id) noexcept;
    [[nodiscard]] const Track* findTrack(const juce::Uuid& id) const noexcept;
    [[nodiscard]] int trackIndex(const juce::Uuid& id) const noexcept;
    [[nodiscard]] Clip* findClip(const juce::Uuid& id, int* trackIndex = nullptr) noexcept;
    [[nodiscard]] const Clip* findClip(const juce::Uuid& id, int* trackIndex = nullptr) const noexcept;
    /** Index of the return track for slot (0-3), or -1. */
    [[nodiscard]] int returnTrackIndex(int slot) const noexcept;
    /** Where new tracks go: before the return tracks, which stay at the bottom. */
    [[nodiscard]] int firstReturnIndex() const noexcept;
};

/** Everything that changes how a track sounds before its fader; a frozen
    render is valid while this matches the signature it was made with. */
juce::String freezeSignature(const Track&, const ArrangementState&);
/** "A" ... "D". */
juce::String returnName(int slot);

/** Tempo grid helper: musical positions <-> samples. */
struct TimeGrid
{
    double sampleRate = 48000.0;
    double bpm = 120.0;
    int beatsPerBar = 4;
    int beatUnit = 4;

    static TimeGrid of(const ArrangementState& state) noexcept { return { state.sampleRate, state.bpm, state.beatsPerBar, state.beatUnit }; }
    [[nodiscard]] double samplesPerBeat() const noexcept { return sampleRate * 60.0 / bpm * 4.0 / beatUnit; }
    [[nodiscard]] double samplesPerBar() const noexcept { return samplesPerBeat() * beatsPerBar; }
    /** A quarter note, the unit of MIDI note times (independent of the time signature). */
    [[nodiscard]] double samplesPerQuarter() const noexcept { return sampleRate * 60.0 / bpm; }
    /** division in bars, e.g. 1.0 = bar, 0.25 = quarter of a 4/4 bar; <= 0 disables snapping. */
    [[nodiscard]] juce::int64 snap(juce::int64 position, double divisionInBars) const noexcept;
    /** "Bar.Beat.Sixteenth", 1-based. */
    [[nodiscard]] juce::String formatPosition(juce::int64 position) const;
};

namespace edit
{
/** Creates a new, empty track with a distinct colour. */
Track makeTrack(const ArrangementState& state, const juce::String& name);
/** Creates a clip covering the whole source, placed at start. */
Clip makeClip(const juce::File& file, AudioDataPtr source, juce::int64 start);
/** Creates a drum track with the default patterns and the built-in kit. */
Track makeDrumTrack(const ArrangementState& state, const juce::String& name);
/** Creates a return track for a free slot (A-D); returns nullopt when all four exist. */
std::optional<Track> makeReturnTrack(const ArrangementState& state);
/** Adds a track above the return tracks; returns its index. */
int addTrack(ArrangementState& state, Track track);
/** A clip repeating pattern patternIndex for length samples. */
Clip makePatternClip(int patternIndex, const juce::String& name, juce::int64 start, juce::int64 length);
/** A MIDI track, played by the built-in synth until another instrument is chosen. */
Track makeMidiTrack(const ArrangementState& state, const juce::String& name);
/** A MIDI clip of length samples with these notes (beats from the clip start). */
Clip makeMidiClip(const juce::String& name, juce::int64 start, juce::int64 length, MidiNotes notes = {});
/** Replaces the notes of a MIDI clip (sorted by start). */
bool setNotes(ArrangementState&, const juce::Uuid& clipId, MidiNotes notes);
/** Recorded note events (transport positions) as notes: note-ons paired with
    the following note-off of the same pitch, open notes end at end. Positions
    relative to clipStart, in beats. Several loop passes simply add up (overdub). */
struct RecordedMidiEvent
{
    juce::int64 position = 0;
    int note = 0;
    int velocity = 0; // 0 = note off
};
MidiNotes notesFromEvents(const std::vector<RecordedMidiEvent>& events, juce::int64 clipStart, juce::int64 end, double samplesPerBeat);

/** Sets the chord of [bar, bar + length): chords inside are replaced, partly
    covered ones shortened. An empty name only clears the range. */
void setChord(ArrangementState&, double bar, double length, const juce::String& name);
/** The chord sounding at bar (fractional), or null. */
[[nodiscard]] const ChordSymbol* chordAt(const ArrangementState&, double bar);
/** Chord names as typed are tidied up ("am7" -> "Am7", "Bb" stays, German H allowed). */
[[nodiscard]] juce::String tidyChordName(const juce::String&);
/** Whether a name looks like a chord symbol (root A-H with #/b, quality, extensions, slash bass). */
[[nodiscard]] bool isChordName(const juce::String&);
/** Whether a clip may lie on a track (no clips on returns, MIDI clips only on MIDI tracks). */
[[nodiscard]] bool canHold(const ArrangementState&, int trackIndex, const Clip&);
/** Splits at timeline position; returns the id of the right part. */
std::optional<juce::Uuid> split(ArrangementState&, const juce::Uuid& clipId, juce::int64 at);
/** Moves a clip to another start / track; the moved clip wins overlaps. */
bool move(ArrangementState&, const juce::Uuid& clipId, juce::int64 newStart, int targetTrack);
/** Trims the left edge; the audio stays where it is on the timeline. */
bool trimStart(ArrangementState&, const juce::Uuid& clipId, juce::int64 newStart);
bool trimEnd(ArrangementState&, const juce::Uuid& clipId, juce::int64 newEnd);
/** Time-stretches by dragging an edge: the opposite edge stays fixed. */
bool stretchEnd(ArrangementState&, const juce::Uuid& clipId, juce::int64 newEnd);
bool stretchStart(ArrangementState&, const juce::Uuid& clipId, juce::int64 newStart);
/** Sets an absolute stretch ratio, keeping the start fixed. */
bool setStretchRatio(ArrangementState&, const juce::Uuid& clipId, double ratio);
bool setPitch(ArrangementState&, const juce::Uuid& clipId, double semitones);
bool setFades(ArrangementState&, const juce::Uuid& clipId, juce::int64 fadeIn, juce::int64 fadeOut);
bool remove(ArrangementState&, const juce::Uuid& clipId);
/** Plays take index of a loop recording instead of the current one. */
bool selectTake(ArrangementState&, const juce::Uuid& clipId, int index);
/** Keeps only the active take ("flatten"). */
bool dropOtherTakes(ArrangementState&, const juce::Uuid& clipId);

/** A continuous recording made while the loop [loopStart, loopEnd) repeated:
    file sample i was played at punch + i until loopEnd, then every pass
    restarts at loopStart. latency: what was played at transport position p
    sits at file position + latency. Returns the clips for the timeline: an
    optional lead-in before the loop and one clip for the loop with a take per
    full pass (and a last pass if it covers at least half the loop); the last
    complete take is active. Without a full pass: one plain clip, as before. */
std::vector<Clip> clipsFromLoopRecording(const juce::File&, AudioDataPtr source, juce::int64 recordedSamples,
                                         juce::int64 punch, juce::int64 loopStart, juce::int64 loopEnd,
                                         juce::int64 latency, const juce::String& name);
/** Sets copies of these clips behind them, count times: every copy starts where
    the one before ends; several clips repeat as one block. Returns the copies. */
std::vector<juce::Uuid> repeat(ArrangementState&, const std::vector<juce::Uuid>& clipIds, int count);

/** The loop sets the tempo: it becomes bars bars long in the time signature given.
    All clips, the loop and the export range move together by the returned number of
    samples, so that the loop starts on a bar line. Only for content that does not
    follow the tempo (see ArrangementState::followsTempo); nothing changes otherwise. */
std::optional<juce::int64> fitTempoToLoop(ArrangementState&, int bars, int beatsPerBar, int beatUnit);

/** After a change of tempo or time signature: a loop that lay on the bar lines
    (or beats) of the grid before keeps its bars (or beats) - unless the project
    holds only audio, where the loop stays on what it plays. */
void keepLoopOnGrid(ArrangementState&, const TimeGrid& before);

/** A take of a recording made without click or tempo (see looptempo). */
struct FreeTake
{
    int trackIndex = 0;
    juce::File file;
    AudioDataPtr source;
    juce::int64 loopStart = 0; // source sample where the loop begins
    juce::String name;
};
/** The first loop of a project: the tempo at which length samples are bars bars,
    the takes as clips (length samples from their loopStart, with short fades) from
    the bar line at or before position, and the loop over them, switched on.
    Returns the loop start. */
juce::int64 placeFreeLoop(ArrangementState&, const std::vector<FreeTake>&, juce::int64 length, int bars, juce::int64 position);

/** Inserts a copy (with a fresh id) and lets it overwrite what is below. */
juce::Uuid insert(ArrangementState&, Clip clip, int trackIndex);
/** Like insert(), but keeps the clip's id. */
void place(ArrangementState&, Clip clip, int trackIndex);

struct MoveRequest
{
    juce::Uuid clipId;
    juce::int64 start = 0;
    int track = 0;
};
/** Moves several clips at once. All are lifted first, so clips moved together
    never cut each other; then each overwrites what lies below its target. */
bool moveMany(ArrangementState&, const std::vector<MoveRequest>&);
/** Removes or shortens other clips on the track so that clipId is unobstructed. */
void resolveOverlaps(Track&, const juce::Uuid& winningClipId);
void sortClips(Track&);

constexpr double minimumRatio = 0.25;
constexpr double maximumRatio = 4.0;
constexpr juce::int64 minimumLength = 32;
} // namespace edit

// Persistence. Clip files inside projectDirectory are stored relative to it.
juce::ValueTree toValueTree(const ArrangementState&, const juce::File& projectDirectory);
ArrangementState fromValueTree(const juce::ValueTree&, const juce::File& projectDirectory);
/** Rescales every timeline value after a sample-rate change; sources must be reloaded. */
void changeSampleRate(ArrangementState&, double newRate);
} // namespace daw
