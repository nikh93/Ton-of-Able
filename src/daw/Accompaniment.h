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

    [[nodiscard]] Energy at(int bar) const noexcept;
    [[nodiscard]] bool variation(int bar) const noexcept;
    [[nodiscard]] int partBar(int bar) const noexcept;
    [[nodiscard]] juce::uint64 kick(int bar) const noexcept;
    [[nodiscard]] juce::uint64 snare(int bar) const noexcept;
    [[nodiscard]] int endBar() const noexcept { return firstBar + static_cast<int>(bars.size()); }
};
[[nodiscard]] SongForm songForm(const ArrangementState&);
/** Organ keys know no force (Organ): a note below organFullFromVelocity pulls the soft registration,
    a louder one the full registration, and one of at least organFastFromVelocity also turns the
    rotary speaker to fast. The generated part plays the three velocities that follow: the first
    verse soft, a verse after a chorus with the full registration, the chorus full and fast. */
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
    the others follow the chords and the time signature. */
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
juce::Uuid addDrums(ArrangementState&, const juce::String& genre);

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
    bool organ = false;                       // a tonewheel organ holding the chords
    int rhythm = 1;                           // guitars: 0 palm mutes, 1 by song part, 2 open
    int riff = 3;                             // guitars: riffNames
    juce::String drumGenre = "Rock";          // drums: a style of grooves::genres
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
