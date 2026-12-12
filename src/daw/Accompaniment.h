#pragma once

#include "Arrangement.h"

namespace daw::accompaniment
{
/** The notes of a chord symbol: root and bass as pitch classes (C = 0),
    intervals above the root in semitones (9 = ninth as 14 and so on). */
struct ChordTones
{
    int root = 0;
    int bass = 0;               // the slash bass, else the root
    std::vector<int> intervals; // sorted, including 0
};
/** Null for "N.C." and names that are no chord (edit::isChordName). H and B are both B natural, Bb is B flat. */
[[nodiscard]] std::optional<ChordTones> parse(const juce::String& name);
/** The chord with the colour of the style added (subtle: add9, rich: 7, 9, 11 / 13). */
[[nodiscard]] ChordTones coloured(ChordTones, int colour);

/** How the rock layers play a bar: verse - palm-muted eighths with open
    accents, chorus - open strumming, drive - open downstrokes (further kinds
    of parts), ending - the chord is struck once and rings. */
enum class Energy { verse, chorus, drive, ending };
/** The form of the song, bar by bar, read the way the drum auto mode reads it
    (grooves::autoFill): from the parts of the chord progression editor - the
    first kind of part is the verse, the second the chorus - else verse,
    verse, chorus, chorus in phrases of eight bars (four for short songs). The
    last bar is the ending. */
struct SongForm
{
    int firstBar = 0;
    std::vector<Energy> bars;      // from firstBar
    std::vector<bool> phraseEnds;  // every fourth bar of a part and its last one: played with a variation
    std::vector<int> partBars;     // the bar's number within its part (riffs span two bars)
    // What the drum track plays (the first one with clips), so that bass and
    // guitar can play with it: per bar, bit n = a hit on the n-th sixteenth.
    int drumSteps = 0;             // sixteenths per bar; 0: no drum track
    std::vector<juce::uint64> kicks, snares;
    // The song's dynamics, when its parts carry them (ChordSection::level): per bar the level
    // at its start and at its end, 0 (hardly anything) ... 1 (all out). With dynamics the
    // way a bar is played follows the level too: below dynamicsQuiet even a chorus is played
    // like a verse, a verse from dynamicsLoud on is driven.
    std::vector<float> levels, levelEnds;
    // What decides how a bar is played: its level - in a part whose level hardly changes that
    // of the whole part, so that a small drift does not change the playing in the middle of it.
    std::vector<float> steady;
    std::vector<bool> lifts;       // the last bar before a clearly louder part: everyone builds up to it

    [[nodiscard]] Energy at(int bar) const noexcept;
    [[nodiscard]] bool variation(int bar) const noexcept;
    [[nodiscard]] int partBar(int bar) const noexcept;
    [[nodiscard]] juce::uint64 kick(int bar) const noexcept;
    [[nodiscard]] juce::uint64 snare(int bar) const noexcept;
    [[nodiscard]] int endBar() const noexcept { return firstBar + static_cast<int>(bars.size()); }
    [[nodiscard]] bool hasDynamics() const noexcept { return ! levels.empty(); }
    /** The level at a position in bars; 1 without dynamics. */
    [[nodiscard]] double level(double bar) const noexcept;
    [[nodiscard]] double steadyLevel(double bar) const noexcept;
    [[nodiscard]] bool lift(int bar) const noexcept;
};
// Where the levels change how the generated tracks play.
constexpr double dynamicsSilent = 0.14;  // below: drums, bass and guitars rest
constexpr double dynamicsSparse = 0.3;   // below: held chords and long notes, one guitar, cymbals only
constexpr double dynamicsQuiet = 0.42;   // below: played like a verse, whatever the part
constexpr double dynamicsLoud = 0.8;     // from here: a verse is driven
constexpr double dynamicsLift = 0.1;     // a part that starts this much louder is led into
[[nodiscard]] SongForm songForm(const ArrangementState&);
/** Organ keys know no force (Organ): a note below organFullFromVelocity pulls the soft registration,
    a louder one the full registration, and one of at least organFastFromVelocity also turns the
    rotary speaker to fast. The generated part plays the three velocities that follow: soft for
    held chords while the song is quiet (the first verse), the full registration for the stabs of
    the parts between (a verse after a chorus, a pre-chorus), full and fast for the chorus - held
    chords that are struck again within the bar - and for the glissando that leads into it. With
    dynamics the level of each bar chooses between the three. */
constexpr int organFullFromVelocity = 64, organFastFromVelocity = 96, organSoftVelocity = 48, organSlowVelocity = 80, organFastVelocity = 112;
/** The riffs of the rock guitar (AccompanimentStyle::riff), for menus. */
[[nodiscard]] juce::StringArray riffNames();

/** Velocities of the rock guitar layer: below GuitarSampler::palmMuteBelow a
    stroke is palm-muted, from there on open. level 0.4 ... 1. */
[[nodiscard]] int mutedVelocity(double level) noexcept;
[[nodiscard]] int openVelocity(double level) noexcept;

/** The notes of one layer over these chords, in quarter notes from fromBar.
    quartersPerBar: a bar's length in quarter notes (time signature).
    form: for the rock layers (null: every bar is a verse). */
[[nodiscard]] MidiNotes generate(const std::vector<ChordSymbol>&, const AccompanimentStyle&, double quartersPerBar, double fromBar = 0.0,
                                 const SongForm* form = nullptr);

/** The clips of a layer: one per run of chords without a gap, named after the layer. */
[[nodiscard]] std::vector<Clip> makeClips(const ArrangementState&, const AccompanimentStyle&);
/** Tempo-independent fingerprint of a track's clips, to notice edits by hand. */
[[nodiscard]] juce::String signature(const Track&, double sampleRate);
/** Rebuilds the clips of an accompaniment track from the chords (keeping clip ids) and links it. */
void regenerate(ArrangementState&, Track&);
/** After an edit: linked tracks whose clips were changed by hand are unlinked,
    the others follow the chords and the time signature; linked drum tracks follow
    the song's parts in the same way. */
void update(ArrangementState&);

/** The amp model and cabinet (files of the bundled defaults) the rock mode
    gives a guitar: two different amps left (0) and right (1) through the same
    4x12 with different microphones. outputDb makes up for the level of the
    capture, so both guitars are equally loud. */
struct RockGuitarRig
{
    const char* model;
    const char* cabinet;
    float outputDb;
};
[[nodiscard]] const RockGuitarRig& rockGuitarRig(int side) noexcept;
/** Track volumes of the rock mode: a balanced mix that leaves headroom on the master. */
constexpr float rockGuitarVolumeDb = -2.0f, rockBassVolumeDb = -2.0f, rockDrumVolumeDb = -4.0f, rockOrganVolumeDb = -2.0f;

/** Rock mode: adds a drum track made by the drum auto mode in the style
    "Rock", the groove of every part chosen to match what the guitars play
    there (closed hi-hat under palm mutes, the ride when they open up), played
    humanised. Returns its id (null without chords). */
juce::Uuid addRockDrums(ArrangementState&);
/** The same in any style of the groove library (grooves::genres); the rock style gets the grooves of the song parts. */
juce::Uuid addDrums(ArrangementState&, const juce::String& genre, const juce::Uuid& replace = {}, int variant = 0);
/** Fingerprint of a drum track's sections and clips, to notice edits by hand. */
[[nodiscard]] juce::String drumSignature(const Track&, double sampleRate);

[[nodiscard]] juce::String layerName(AccompanimentStyle::Layer);

/** Synth layers from the lead sheet: MIDI tracks whose clips follow the chords. */
struct LayersRequest
{
    std::vector<AccompanimentStyle> layers;
    bool swell = false;           // the pad fades in slowly on every chord
    bool space = true;            // send the layers to an "Atmo-Hall" return track
    juce::ValueTree spaceEffect;  // its effect settings (invalid: the return defaults)
};
/** Rock: a band from the lead sheet - a rhythm guitar played twice (two takes,
    hard left and right, each through its own amp), a picked bass, a tonewheel
    organ and a drum track that follows the parts of the song. */
struct BandRequest
{
    bool guitars = true;
    bool bass = true;
    bool drums = true;
    bool organ = false;                       // a tonewheel organ: held chords, stabs and a glissando into the chorus
    int rhythm = 1;                           // guitars: 0 palm mutes, 1 by song part, 2 open
    int riff = 3;                             // guitars: riffNames
    juce::String drumGenre = "Rock";          // drums: a style of grooves::genres
    juce::Uuid drumTrack;                     // drums: this drum track is made anew instead of a new one added
    int drumVariant = 0;                      // drums: another roll of the style's grooves and fills
    juce::String organPreset;                 // organ: a registration of Organ::presets (empty: rock)
    juce::ValueTree guitarLeft, guitarRight;  // effect chain of each guitar (amp and cabinet); invalid: none
};
/** A jam track in one go: a chord progression for the lead sheet, a tempo,
    and the tracks that play it - as much of it as wanted. */
struct JamRequest
{
    std::vector<ChordSection> chordSections;  // not empty: replaces the lead sheet
    double bpm = 0.0;                          // above 0: the new tempo
    bool band = false;                         // the tracks of rock (those switched on in it)
    BandRequest rock;
    LayersRequest layers;                      // synth layers (none: no tracks)
};
/** What was added: the caller gives the guitars their amps and a new "Atmo-Hall" return its effect. */
struct JamResult
{
    std::vector<juce::Uuid> tracks;
    juce::Uuid guitarLeft, guitarRight, newReturn;
    int spaceSlot = -1;
};
JamResult buildJam(ArrangementState&, const JamRequest&);
} // namespace daw::accompaniment
