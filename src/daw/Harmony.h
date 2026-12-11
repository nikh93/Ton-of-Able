#pragma once

#include "Arrangement.h"

/** Keys, scale degrees and a library of chord progressions for the lead
    sheet: the church modes plus harmonic and melodic minor. Progressions are
    written in scale degrees ("Stufen") relative to the major scale, as in pop
    and jazz notation: "i | bVI | bIII | bVII", "ii7 V7 | Imaj7". Within a bar
    chords are separated by spaces (two chords = half bars), bars by "|".

    Degree tokens: optional b/# (relative to the major scale), a Roman numeral
    (upper case major, lower case minor, ° diminished, + augmented), then
    nothing (the scale's triad), "7" (the scale's seventh chord) or another
    suffix ("sus4", "9", "(maj7)" ...). On a scale tone the scale decides the
    chord unless the case asks for another third (borrowed chords). */
namespace daw::harmony
{
enum class Mode { ionian, dorian, phrygian, lydian, mixolydian, aeolian, locrian, harmonicMinor, melodicMinor };
constexpr int numModes = 9;
[[nodiscard]] juce::String modeName(Mode);
/** Semitones of the seven scale degrees above the tonic. */
[[nodiscard]] const std::array<int, 7>& scaleOf(Mode);

struct Key
{
    int tonic = 9; // pitch class, C = 0
    Mode mode = Mode::aeolian;
    bool operator==(const Key&) const = default;
};
/** Spelled as the key's signature suggests (sharps or flats), B natural as "H". */
[[nodiscard]] juce::String noteName(int pitchClass, const Key&);
[[nodiscard]] juce::String keyName(const Key&); // "A Äolisch (Moll)"

struct DegreeChord
{
    int root = 0;          // pitch class
    juce::String suffix;   // chord symbol after the root: "", "m", "7", "m7b5" ...
    juce::String roman;    // the degree as shown: "bVI", "ii7", "viiø7"
};
/** One degree token in a key; nullopt if it is no degree. */
[[nodiscard]] std::optional<DegreeChord> resolve(const juce::String& token, const Key&);
/** A degree progression as chord names ("Am | F | C | G") or as normalised degrees. */
[[nodiscard]] juce::String toChords(const juce::String& degrees, const Key&);
[[nodiscard]] juce::String toRomans(const juce::String& degrees, const Key&);

struct Progression
{
    enum class Kind { body, cadence, halfCadence, deceptive };
    juce::String name;
    juce::String degrees;
    Kind kind = Kind::body;
    [[nodiscard]] int bars() const;
};
/** Common progressions of a mode in different lengths (2 to 16 bars), plus its cadences. */
[[nodiscard]] const std::vector<Progression>& library(Mode);

/** A chord text as bars: per bar one or two chord names; "%" repeats the bar before, "-" is a rest. */
[[nodiscard]] std::vector<juce::StringArray> parseBars(const juce::String& text);
/** Writes a section onto the lead sheet: its bars are cleared, then the progression is repeated over them. */
void apply(ArrangementState&, const ChordSection&);
/** Replaces the song's parts and keeps the lead sheet in step: a part with a progression that
    moved, changed or went away leaves its old bars empty, and what is new or changed is written.
    Parts that stay as they are keep the chords typed over them by hand. */
void setSections(ArrangementState&, std::vector<ChordSection>);

/** The course of a song's dynamics (ChordSection::level): all generated tracks follow it.
    arc - a quiet intro, the verse, a pre-chorus that rises, the chorus on top, a bridge that
          drops and builds again, the last chorus all out, an outro that falls;
    build - one long rise from the first bar to the last;
    wave - quiet verses against loud choruses;
    none - no dynamics: every part is played as its kind is. */
enum class Dynamics { none, arc, build, wave };
/** Gives the parts their levels, by what they are in the song (grooves::partRoles). */
void setDynamics(std::vector<ChordSection>&, Dynamics);

/** Auto mode: a key (tonic and mode each random unless given) and a song in parts that fills
    bars from firstBar - by length a verse and a chorus, then an intro, a pre-chorus, a bridge,
    a second verse, an outro. The verse goes round one progression, the chorus round another
    that starts elsewhere; the pre-chorus leaves the tonic and ends open, the bridge goes to
    chords not heard before, and what leads into a louder part ends on the chord that wants
    to go on. The song ends with a full cadence on the tonic. */
struct AutoResult
{
    Key key;
    std::vector<ChordSection> sections;
};
struct AutoOptions
{
    std::optional<int> tonic;
    std::optional<Mode> mode;
    Dynamics dynamics = Dynamics::arc;
};
[[nodiscard]] AutoResult autoFill(int firstBar, int bars, juce::Random&, const AutoOptions&);
[[nodiscard]] AutoResult autoFill(int firstBar, int bars, juce::Random&, std::optional<int> tonic = std::nullopt, std::optional<Mode> mode = std::nullopt);
} // namespace daw::harmony
