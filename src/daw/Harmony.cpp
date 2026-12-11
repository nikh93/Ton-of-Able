#include "Harmony.h"

#include "DrumStyles.h"

#include <map>

#include "DawText.h"

namespace daw::harmony
{
namespace
{
constexpr std::array<int, 7> majorScale { 0, 2, 4, 5, 7, 9, 11 };
const juce::juce_wchar degreeSign = 0xb0, halfDiminishedSign = 0xf8;

int wrap(int pitch) { return ((pitch % 12) + 12) % 12; }

/** Offset of the mode's tonic above its parent major scale (decides sharps or flats). */
int parentOffset(Mode mode)
{
    switch (mode)
    {
        case Mode::ionian: return 0;
        case Mode::dorian: return 2;
        case Mode::phrygian: return 4;
        case Mode::lydian: return 5;
        case Mode::mixolydian: return 7;
        case Mode::locrian: return 11;
        case Mode::aeolian: case Mode::harmonicMinor: case Mode::melodicMinor: return 9;
    }
    return 0;
}

int romanValue(const juce::String& numeral)
{
    static const std::map<juce::String, int> values { { "I", 1 }, { "II", 2 }, { "III", 3 }, { "IV", 4 }, { "V", 5 }, { "VI", 6 }, { "VII", 7 } };
    const auto found = values.find(numeral.toUpperCase());
    return found != values.end() ? found->second : 0;
}

juce::String romanOf(int degree, bool upper)
{
    static const char* numerals[] { "I", "II", "III", "IV", "V", "VI", "VII" };
    const juce::String numeral(numerals[juce::jlimit(1, 7, degree) - 1]);
    return upper ? numeral : numeral.toLowerCase();
}

juce::String triadSuffix(int third, int fifth)
{
    if (third == 3 && fifth == 6) return "dim";
    if (third == 3 && fifth == 7) return "m";
    if (third == 4 && fifth == 8) return "aug";
    if (third == 3) return "m";
    return {};
}

juce::String seventhSuffix(int third, int fifth, int seventh)
{
    if (third == 4 && fifth == 7) return seventh == 11 ? "maj7" : "7";
    if (third == 3 && fifth == 7) return seventh == 11 ? "m(maj7)" : "m7";
    if (third == 3 && fifth == 6) return seventh == 9 ? "dim7" : "m7b5";
    if (third == 4 && fifth == 8) return seventh == 11 ? "maj7#5" : "7#5";
    return triadSuffix(third, fifth) + "7";
}

/** Bars of a text ("|" or line breaks), each split into its tokens. */
std::vector<juce::StringArray> splitBars(const juce::String& text)
{
    std::vector<juce::StringArray> bars;
    auto parts = juce::StringArray::fromTokens(text.replaceCharacter('\n', '|').replaceCharacter('\r', ' '), "|", {});
    while (! parts.isEmpty() && parts[parts.size() - 1].trim().isEmpty())
        parts.remove(parts.size() - 1);
    for (const auto& part : parts)
    {
        auto tokens = juce::StringArray::fromTokens(part, " \t", {});
        tokens.removeEmptyStrings();
        bars.push_back(tokens);
    }
    return bars;
}

juce::String joinBars(const std::vector<juce::StringArray>& bars)
{
    juce::StringArray parts;
    for (const auto& bar : bars)
        parts.add(bar.joinIntoString(" "));
    return parts.joinIntoString(" | ");
}

using Kind = Progression::Kind;
Progression body(const char* name, const char* degrees) { return { text(name), text(degrees), Kind::body }; }
Progression cadence(const char* name, const char* degrees, Kind kind = Kind::cadence) { return { text(name), text(degrees), kind }; }
} // namespace

juce::String modeName(Mode mode)
{
    switch (mode)
    {
        case Mode::ionian: return text("Ionisch (Dur)");
        case Mode::dorian: return text("Dorisch");
        case Mode::phrygian: return text("Phrygisch");
        case Mode::lydian: return text("Lydisch");
        case Mode::mixolydian: return text("Mixolydisch");
        case Mode::aeolian: return text("Äolisch (Moll)");
        case Mode::locrian: return text("Lokrisch");
        case Mode::harmonicMinor: return text("Harmonisch Moll");
        case Mode::melodicMinor: return text("Melodisch Moll");
    }
    return {};
}

const std::array<int, 7>& scaleOf(Mode mode)
{
    static const std::array<std::array<int, 7>, numModes> scales { {
        { 0, 2, 4, 5, 7, 9, 11 },  // ionian
        { 0, 2, 3, 5, 7, 9, 10 },  // dorian
        { 0, 1, 3, 5, 7, 8, 10 },  // phrygian
        { 0, 2, 4, 6, 7, 9, 11 },  // lydian
        { 0, 2, 4, 5, 7, 9, 10 },  // mixolydian
        { 0, 2, 3, 5, 7, 8, 10 },  // aeolian
        { 0, 1, 3, 5, 6, 8, 10 },  // locrian
        { 0, 2, 3, 5, 7, 8, 11 },  // harmonic minor
        { 0, 2, 3, 5, 7, 9, 11 },  // melodic minor (ascending, "jazz minor")
    } };
    return scales[static_cast<size_t>(mode)];
}

juce::String noteName(int pitchClass, const Key& key)
{
    static const char* sharps[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "H" };
    static const char* flats[] { "C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "H" };
    const auto parent = wrap(key.tonic - parentOffset(key.mode));
    const auto useFlats = parent == 1 || parent == 3 || parent == 5 || parent == 6 || parent == 8 || parent == 10;
    return (useFlats ? flats : sharps)[wrap(pitchClass)];
}

juce::String keyName(const Key& key)
{
    return noteName(key.tonic, key) + " " + modeName(key.mode);
}

std::optional<DegreeChord> resolve(const juce::String& token, const Key& key)
{
    const auto t = token.trim();
    int position = 0, accidental = 0;
    if (t.length() > 1 && (t[0] == 'b' || t[0] == '#'))
    {
        accidental = t[0] == 'b' ? -1 : 1;
        position = 1;
    }
    juce::String numeral;
    while (position < t.length() && juce::String("IViv").containsChar(t[position]))
        numeral << juce::String::charToString(t[position++]);
    const auto degree = romanValue(numeral);
    if (degree == 0)
        return std::nullopt;
    const auto upper = juce::CharacterFunctions::isUpperCase(numeral[0]);
    auto diminished = false, halfDiminished = false, augmented = false;
    if (position < t.length() && t[position] == degreeSign) { diminished = true; ++position; }
    else if (position < t.length() && t[position] == halfDiminishedSign) { halfDiminished = true; ++position; }
    else if (position < t.length() && t[position] == '+') { augmented = true; ++position; }
    const auto rest = t.substring(position);

    const auto root = wrap(key.tonic + majorScale[static_cast<size_t>(degree - 1)] + accidental);
    const auto& scale = scaleOf(key.mode);
    int index = -1;
    for (int i = 0; i < 7; ++i)
        if (wrap(key.tonic + scale[static_cast<size_t>(i)]) == root)
            index = i;
    const auto caseThird = (upper && ! diminished && ! halfDiminished) ? 4 : 3;
    int third, fifth, seventh;
    if (index >= 0)
    {
        const auto step = [&](int offset) { return wrap(scale[static_cast<size_t>((index + offset) % 7)] - scale[static_cast<size_t>(index)]); };
        third = step(2);
        fifth = step(4);
        seventh = step(6);
    }
    else
    {
        third = caseThird;
        fifth = 7;
        seventh = upper ? 10 : 10;
    }
    // The written case or sign wins over the scale (borrowed chords such as V in minor or iv in major).
    if (third != caseThird || diminished || halfDiminished || augmented)
    {
        third = caseThird;
        if (diminished || halfDiminished) fifth = 6;
        else if (augmented) fifth = 8;
        else if (fifth != 7) fifth = 7;
        if (halfDiminished) seventh = 10;
        else if (diminished && index < 0) seventh = 9;
    }

    DegreeChord chord;
    chord.root = root;
    const auto triad = triadSuffix(third, fifth);
    const auto accidentalText = accidental < 0 ? juce::String("b") : accidental > 0 ? juce::String("#") : juce::String();
    const auto numeralText = accidentalText + romanOf(degree, third == 4);
    if (rest == "7" || halfDiminished)
    {
        chord.suffix = seventhSuffix(third, fifth, seventh);
        static const std::map<juce::String, juce::String> shown { { "maj7", "maj7" }, { "7", "7" }, { "m7", "7" }, { "m(maj7)", "(maj7)" },
                                                                  { "m7b5", text("ø7") }, { "dim7", text("°7") }, { "7#5", "+7" }, { "maj7#5", "+maj7" } };
        const auto found = shown.find(chord.suffix);
        chord.roman = numeralText + (found != shown.end() ? found->second : chord.suffix);
    }
    else if (rest.isEmpty())
    {
        chord.suffix = triad;
        chord.roman = numeralText + (triad == "dim" ? text("°") : triad == "aug" ? juce::String("+") : juce::String());
    }
    else
    {
        auto literal = rest;
        if (literal.startsWithChar('(') && literal.endsWithChar(')'))
            literal = literal.substring(1, literal.length() - 1);
        if (triad == "m" && literal.startsWith("maj"))
            chord.suffix = "m(" + literal + ")";
        else if ((triad == "m" || triad == "dim") && literal.startsWith("m"))
            chord.suffix = literal;
        else
            chord.suffix = triad + literal;
        chord.roman = numeralText + (chord.suffix.startsWith("m(") ? chord.suffix.substring(1) : (triad == "m" && chord.suffix.startsWith("m") ? chord.suffix.substring(1) : chord.suffix));
    }
    return chord;
}

juce::String toChords(const juce::String& degrees, const Key& key)
{
    auto bars = splitBars(degrees);
    for (auto& bar : bars)
        for (auto& token : bar)
            if (const auto chord = resolve(token, key))
                token = noteName(chord->root, key) + chord->suffix;
    return joinBars(bars);
}

juce::String toRomans(const juce::String& degrees, const Key& key)
{
    auto bars = splitBars(degrees);
    for (auto& bar : bars)
        for (auto& token : bar)
            if (const auto chord = resolve(token, key))
                token = chord->roman;
    return joinBars(bars);
}

int Progression::bars() const
{
    return static_cast<int>(splitBars(degrees).size());
}

const std::vector<Progression>& library(Mode mode)
{
    // Common progressions per mode, collected from pop, rock, folk and jazz
    // practice; cadences are two bars and feed the auto mode.
    static const std::array<std::vector<Progression>, numModes> all { {
        // Ionisch (Dur)
        { body("Pendel I–IV", "I | IV"),
          body("Pop-Klassiker (Axis)", "I | V | vi | IV"),
          body("50er / Doo-Wop", "I | vi | IV | V"),
          body("Sensibel (Moll-Start)", "vi | IV | I | V"),
          body("Rock-Kadenz", "I | IV | V | IV"),
          body("Quintfall", "I | vi | ii | V"),
          body("Ballade", "I | iii | vi | IV"),
          body("Royal Road (J-Pop)", "IVmaj7 | V7 | iii7 | vi7"),
          body("Jazz-Turnaround", "Imaj7 vi7 | ii7 V7"),
          body("Jazz ii–V–I", "ii7 | V7 | Imaj7 | Imaj7"),
          body("Kanon (Pachelbel)", "I | V | vi | iii | IV | I | IV | V"),
          body("Pop-Strophe", "I | V | vi | IV | I | V | IV | IV"),
          body("Rhythm Changes A", "Imaj7 vi7 | ii7 V7 | iii7 vi7 | ii7 V7 | I(7) | IV IV(m) | iii7 vi7 | ii7 V7"),
          body("Blues 12 Takte", "I(7) | IV(7) | I(7) | I(7) | IV(7) | IV(7) | I(7) | I(7) | V(7) | IV(7) | I(7) | V(7)"),
          body("Song 16 Takte", "I | V | vi | IV | I | V | IV | IV | vi | IV | I | V | vi | IV | V | I"),
          cadence("Authentisch V–I", "V | I"),
          cadence("ii–V–I", "ii7 V7 | Imaj7"),
          cadence("Grundkadenz IV–V–I", "IV V | I"),
          cadence("Plagal IV–I", "IV | I"),
          cadence("Halbschluss", "ii | V", Kind::halfCadence),
          cadence("Halbschluss IV–V", "IV | V", Kind::halfCadence),
          cadence("Trugschluss V–vi", "V | vi", Kind::deceptive) },
        // Dorisch
        { body("Dorischer Vamp (i–IV)", "i7 | IV7"),
          body("Pendel i–ii", "i7 | ii7"),
          body("Dorisch-Rock", "i | IV | i | IV"),
          body("Dorisch klassisch", "i | bVII | IV | i"),
          body("Dorischer Kreis", "i | bIII | IV | i"),
          body("Modal Funk", "i7 | i7 | IV7 | IV7"),
          body("Dorisch 8 Takte", "i7 | IV7 | i7 | IV7 | bIII | IV | v7 | i7"),
          body("Dorisch 16 Takte", "i7 | IV7 | i7 | IV7 | bIII | bVII | IV | IV | i7 | ii7 | bIII | IV | i7 | bVII | IV | i7"),
          cadence("Dorischer Schluss IV–i", "IV | i"),
          cadence("bVII–i", "bVII | i"),
          cadence("v–i", "v7 | i7"),
          cadence("Halbschluss", "i | IV", Kind::halfCadence),
          cadence("Trugschluss", "IV | bIII", Kind::deceptive) },
        // Phrygisch
        { body("Phrygischer Pendel", "i | bII"),
          body("Phrygisch-Spanisch", "i | bII | bIII | bII"),
          body("Phrygisch-Metal", "i | bII | i | bvii"),
          body("Phrygisch dunkel", "i | iv | bII | i"),
          body("Phrygisch absteigend", "i | bvii | bVI | bII"),
          body("Phrygisch 8 Takte", "i | bII | bIII | bII | i | bvii | bVI | bII"),
          cadence("Phrygischer Schluss bII–i", "bII | i"),
          cadence("bvii–i", "bvii | i"),
          cadence("iv–i", "iv | i"),
          cadence("Halbschluss", "i | bII", Kind::halfCadence),
          cadence("Trugschluss", "bII | bVI", Kind::deceptive) },
        // Lydisch
        { body("Lydischer Pendel", "I | II"),
          body("Lydisch schwebend", "Imaj7 | II | Imaj7 | II"),
          body("Lydisch aufsteigend", "I | II | iii | II"),
          body("Lydisch (vi–vii–II–I)", "vi | vii | II | I"),
          body("Lydisch hell", "I | V | II | I"),
          body("Lydisch 8 Takte", "Imaj7 | II | Imaj7 | II | vi | vii | II | II"),
          cadence("Lydischer Schluss II–I", "II | Imaj7"),
          cadence("vii–I", "vii | I"),
          cadence("V–I", "V | I"),
          cadence("Halbschluss", "I | II", Kind::halfCadence),
          cadence("Trugschluss", "II | vi", Kind::deceptive) },
        // Mixolydisch
        { body("Mixo-Pendel", "I | bVII"),
          body("Mixo-Rock", "I | bVII | IV | I"),
          body("Mixo-Coda", "I | IV | bVII | IV"),
          body("Mixo mit v", "I | v | IV | I"),
          body("Mixo-Blues", "I7 | IV | bVII | I7"),
          body("Mixo 8 Takte", "I | bVII | IV | I | I | bVII | IV | IV"),
          cadence("Mixolydischer Schluss bVII–I", "bVII | I"),
          cadence("bVII–IV–I", "bVII IV | I"),
          cadence("v–I", "v | I"),
          cadence("Halbschluss", "I | bVII", Kind::halfCadence),
          cadence("Trugschluss", "bVII | vi", Kind::deceptive) },
        // Äolisch (Moll)
        { body("Moll-Pendel", "i | bVII"),
          body("Moll i–bVI", "i | bVI"),
          body("Epische Moll-Folge", "i | bVI | bIII | bVII"),
          body("Moll-Rock", "i | bVII | bVI | bVII"),
          body("Moll-Quintfall", "i | iv | bVII | bIII"),
          body("Moll-Kadenz", "i | iv | v | i"),
          body("Moll aufsteigend", "i | bVI | bVII | i"),
          body("Moll-Ballade", "i | bIII | bVII | iv"),
          body("Moll 8 Takte", "i | bVI | bIII | bVII | i | bVI | bVII | bVII"),
          body("Moll-Quintfall 8 Takte", "i7 | iv7 | bVII7 | bIIImaj7 | bVImaj7 | ii(m7b5) | V7 | i"),
          body("Moll 16 Takte", "i | bVI | bIII | bVII | i | bVI | bIII | bVII | iv | bVI | bVII | bVII | i | bVI | bVII | i"),
          cadence("Äolischer Schluss bVII–i", "bVII | i"),
          cadence("Epischer Schluss", "bVI bVII | i"),
          cadence("Plagal iv–i", "iv | i"),
          cadence("Moll-Kadenz mit Dur-V", "iv V | i"),
          cadence("Halbschluss", "iv | v", Kind::halfCadence),
          cadence("Halbschluss bVI–bVII", "bVI | bVII", Kind::halfCadence),
          cadence("Trugschluss", "bVII | bVI", Kind::deceptive) },
        // Lokrisch
        { body("Lokrischer Pendel", "i° | bII"),
          body("Lokrisch dunkel", "i° | bII | biii | bII"),
          body("Lokrisch mit Tritonus", "i° | bV | bII | i°"),
          body("Lokrisch 8 Takte", "i° | bII | biii | bII | i° | bvii | bVI | bII"),
          cadence("bII–i°", "bII | i°"),
          cadence("bvii–i°", "bvii | i°"),
          cadence("Halbschluss", "i° | bII", Kind::halfCadence),
          cadence("Trugschluss", "bII | bVI", Kind::deceptive) },
        // Harmonisch Moll
        { body("Pendel i–V", "i | V"),
          body("Moll-Grundkadenz", "i | iv | V | i"),
          body("Andalusische Kadenz", "i | bVII | bVI | V"),
          body("Moll mit bVI", "i | bVI | V | i"),
          body("Moll-Spannung", "i | iv | bVI | V"),
          body("Moll ii–V–i", "ii(m7b5) | V7 | i | i"),
          body("Harmonisch 8 Takte", "i | iv | V | i | bVI | iv | V | V"),
          body("Flamenco 8 Takte", "i | bVII | bVI | V | i | bVII | bVI | V7"),
          cadence("Authentisch V–i", "V7 | i"),
          cadence("iv–V–i", "iv V | i"),
          cadence("Moll ii–V–i", "ii(m7b5) V7 | i"),
          cadence("Halbschluss", "iv | V", Kind::halfCadence),
          cadence("Trugschluss V–bVI", "V | bVI", Kind::deceptive) },
        // Melodisch Moll
        { body("Jazz-Moll-Vamp", "i(maj7) | IV7"),
          body("Melodisch Moll i–IV", "i | IV | i | IV"),
          body("Moll ii–V–i (melodisch)", "i(maj7) | ii7 | V7 | i(maj7)"),
          body("Übermäßig", "i | bIII+ | IV | V"),
          body("Melodisch 8 Takte", "i(maj7) | i(maj7) | IV7 | IV7 | ii7 | V7 | i(maj7) | V7"),
          cadence("V7–i", "V7 | i(maj7)"),
          cadence("IV7–V7–i", "IV7 V7 | i(maj7)"),
          cadence("ii–V–i", "ii7 V7 | i(maj7)"),
          cadence("Halbschluss", "IV7 | V7", Kind::halfCadence),
          cadence("Trugschluss", "V7 | vi(m7b5)", Kind::deceptive) },
    } };
    return all[static_cast<size_t>(mode)];
}

std::vector<juce::StringArray> parseBars(const juce::String& text)
{
    auto bars = splitBars(text);
    for (size_t index = 0; index < bars.size(); ++index)
    {
        if (bars[index].size() == 1 && bars[index][0] == "%")
            bars[index] = index > 0 ? bars[index - 1] : juce::StringArray();
        else if (bars[index].size() == 1 && bars[index][0] == "-")
            bars[index].clear();
    }
    return bars;
}

void apply(ArrangementState& state, const ChordSection& section)
{
    if (section.bars <= 0)
        return;
    edit::setChord(state, section.firstBar, section.bars, {});
    const auto bars = parseBars(section.text);
    if (bars.empty())
        return;
    for (int index = 0; index < section.bars; ++index)
    {
        const auto& bar = bars[static_cast<size_t>(index) % bars.size()];
        const auto start = static_cast<double>(section.firstBar + index);
        if (bar.size() == 1)
            edit::setChord(state, start, 1.0, bar[0]);
        else if (bar.size() >= 2)
        {
            edit::setChord(state, start, 0.5, bar[0]);
            edit::setChord(state, start + 0.5, 0.5, bar[1]);
        }
    }
}

void setSections(ArrangementState& state, std::vector<ChordSection> next)
{
    const auto same = [](const ChordSection& a, const ChordSection& b)
    {
        return a.firstBar == b.firstBar && a.bars == b.bars && a.text.trim() == b.text.trim();
    };
    const auto within = [&same](const std::vector<ChordSection>& list, const ChordSection& section)
    {
        return std::any_of(list.begin(), list.end(), [&](const ChordSection& other) { return same(other, section); });
    };
    const auto before = state.chordSections;
    for (const auto& old : before)
        if (old.text.trim().isNotEmpty() && old.bars > 0 && ! within(next, old))
            edit::setChord(state, old.firstBar, old.bars, {});
    for (const auto& section : next)
        if (section.text.trim().isNotEmpty() && ! within(before, section))
            apply(state, section);
    state.chordSections = std::move(next);
}

namespace
{
using Bars = std::vector<juce::StringArray>;

/** What the library does not hold, per mode: ways out of the verse (two bars that leave the
    tonic, for the pre-chorus), progressions for a bridge (chords not heard in the loops,
    borrowed ones too) and progressions for a chorus that do not start on the tonic. */
struct Extras
{
    std::vector<const char*> pre, bridge, chorus;
};

const Extras& extras(Mode mode)
{
    static const std::array<Extras, numModes> all { {
        // Ionisch
        { { "IV | vi", "ii | IV", "vi | IV", "IV | I" },
          { "vi | IV | ii | V", "IV | iv | I | V", "bVII | IV | I | V", "iii | vi | ii | V", "vi | iii | IV | V" },
          { "IV | I | V | vi", "IV | V | I | vi", "vi | IV | I | V", "IV | V | vi | I" } },
        // Dorisch
        { { "bIII | IV", "bVII | IV", "ii | bIII" },
          { "bIII | bVII | IV | IV", "IV | bVII | i | IV", "v | IV | bIII | IV", "bVII | IV | bVII | IV" },
          { "IV | i | bVII | IV", "bIII | IV | i | i" } },
        // Phrygisch
        { { "bIII | bII", "iv | bvii", "bVI | bvii" },
          { "bVI | bvii | i | bII", "iv | bIII | bII | bII", "bIII | iv | bvii | bII" },
          { "bVI | bII | i | i", "bIII | bII | i | bvii" } },
        // Lydisch
        { { "vi | vii", "iii | II", "V | II" },
          { "vi | II | vi | II", "iii | vi | II | II", "V | vi | II | II" },
          { "II | I | vi | II", "V | II | I | I" } },
        // Mixolydisch
        { { "IV | bVII", "v | IV", "ii | IV" },
          { "IV | bVII | IV | bVII", "v | IV | bVII | bVII", "ii | IV | bVII | bVII", "vi | IV | bVII | bVII" },
          { "bVII | IV | I | I", "IV | I | bVII | IV" } },
        // Äolisch
        { { "bVI | iv", "iv | bVI", "bIII | iv", "bVI | bVI" },
          { "bVI | bVII | i | bVII", "iv | bVII | bIII | bVII", "bIII | bVII | bVI | bVII", "bVI | iv | bVII | bVII", "iv | i | bVI | V" },
          { "bVI | bVII | i | i", "bVI | bIII | bVII | i", "bIII | bVII | i | bVI" } },
        // Lokrisch
        { { "biii | bII", "bVI | bvii" },
          { "bVI | bvii | bII | bII", "biii | bvii | bVI | bII" },
          { "bVI | bII | i° | i°" } },
        // Harmonisch Moll
        { { "iv | bVI", "bVI | iv", "ii(m7b5) | iv" },
          { "bVI | iv | V | V", "iv | i | bVI | V", "bVI | iv | ii(m7b5) | V", "bVI | bVII | i | V" },
          { "bVI | V | i | i", "iv | V | i | bVI" } },
        // Melodisch Moll
        { { "ii | IV7", "IV7 | ii" },
          { "IV7 | IV7 | ii7 | V7", "ii7 | V7 | IV7 | V7", "IV | V | IV | V7" },
          { "IV7 | V7 | i | i" } },
    } };
    return all[static_cast<size_t>(mode)];
}

Bars repeatTo(const Bars& unit, int bars)
{
    Bars result;
    for (int bar = 0; bar < bars && ! unit.empty(); ++bar)
        result.push_back(unit[static_cast<size_t>(bar) % unit.size()]);
    return result;
}

/** The last bars of a part become these. */
void endWith(Bars& part, const Bars& tail)
{
    const auto count = std::min(part.size(), tail.size());
    std::copy(tail.end() - static_cast<std::ptrdiff_t>(count), tail.end(), part.end() - static_cast<std::ptrdiff_t>(count));
}

/** The song in parts for a length in phrases of four bars: I intro, S verse, P pre-chorus, R chorus, B bridge, O outro. */
juce::String formFor(int phrases)
{
    static const char* forms[] { "", "S4", "S4 R4", "S4 R8", "S8 R8", "I4 S8 R8", "S8 P4 R8 O4", "I4 S8 P4 R8 O4", "I4 S8 P4 R8 B4 R4",
                                 "I4 S8 P4 R8 B4 R8", "I4 S8 P4 R8 B4 R8 O4", "I4 S8 R8 S8 P4 R8 O4", "I4 S8 P4 R8 S8 P4 R8 O4",
                                 "I4 S8 P4 R8 S8 P4 R8 B4 R4", "I4 S8 P4 R8 S8 P4 R8 B4 R8", "I4 S8 P4 R8 S8 P4 R8 B4 R8 O4",
                                 "I4 S8 P4 R8 S8 P4 R8 B8 R8 O4" };
    if (phrases <= 16)
        return forms[std::max(0, phrases)];
    // Longer still: more verses and choruses before the bridge, single phrases as solos.
    juce::String form = "I4";
    auto left = phrases - 16;
    form << " S8 P4 R8";
    for (; left >= 5; left -= 5)
        form << " S8 P4 R8";
    form << " S8 P4 R8";
    for (; left > 0; --left)
        form << " B4";
    return form + " B8 R8 O4";
}
} // namespace

void setDynamics(std::vector<ChordSection>& sections, Dynamics dynamics)
{
    if (sections.empty())
        return;
    if (dynamics == Dynamics::none)
    {
        for (auto& section : sections)
            section.level = section.levelEnd = -1.0f;
        return;
    }
    std::vector<size_t> order(sections.size());
    for (size_t index = 0; index < order.size(); ++index)
        order[index] = index;
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return sections[a].firstBar < sections[b].firstBar; });
    std::vector<ChordSection> sorted;
    for (const auto index : order)
        sorted.push_back(sections[index]);
    const auto roles = grooves::partRoles(sorted);
    using Role = grooves::PartRole;
    const auto set = [&](size_t index, double from, double to)
    {
        auto& section = sections[order[index]];
        section.level = static_cast<float>(std::round(juce::jlimit(0.0, 1.0, from) * 100.0) / 100.0);
        section.levelEnd = static_cast<float>(std::round(juce::jlimit(0.0, 1.0, to) * 100.0) / 100.0);
    };
    const auto first = sorted.front().firstBar;
    auto end = first;
    for (const auto& section : sorted)
        end = std::max(end, section.firstBar + section.bars);
    const auto choruses = static_cast<int>(std::count(roles.begin(), roles.end(), Role::chorus));

    if (dynamics == Dynamics::build)
    {
        // One long rise; the last bars are all out.
        const auto at = [&](int bar) { return 0.18 + 0.82 * std::min(1.0, static_cast<double>(bar - first) / std::max(1.0, (end - first) * 0.9)); };
        for (size_t index = 0; index < sorted.size(); ++index)
            set(index, at(sorted[index].firstBar), at(sorted[index].firstBar + sorted[index].bars));
        return;
    }
    const auto wave = dynamics == Dynamics::wave;
    int verse = 0, chorus = 0;
    auto before = 0.42;
    for (size_t index = 0; index < sorted.size(); ++index)
    {
        auto from = before, to = before;
        switch (roles[index])
        {
            case Role::intro:
                from = wave ? 0.25 : 0.22;
                to = wave ? 0.25 : 0.32;
                break;
            case Role::verse:
                // Every verse a little more than the one before.
                from = wave ? 0.3 : std::min(0.62, 0.42 + 0.1 * verse);
                to = from + (wave ? 0.02 : 0.04);
                if (sorted.size() == 1)
                    to = from + 0.28; // a single part: it grows
                ++verse;
                break;
            case Role::preChorus:
                from = wave ? 0.32 : juce::jlimit(0.46, 0.6, before + 0.06);
                to = wave ? 0.5 : 0.74;
                break;
            case Role::chorus:
                ++chorus;
                from = to = wave ? 0.92 : chorus == choruses && choruses > 1 ? 1.0 : std::min(0.94, 0.84 + 0.06 * (chorus - 1));
                break;
            case Role::bridge:
            case Role::unknown:
                from = wave ? 0.28 : 0.36;
                to = wave ? 0.4 : 0.7;
                break;
            case Role::outro:
                // After a rest bar or two the song only ends; a real outro falls.
                from = sorted[index].bars < 4 ? before : wave ? 0.35 : 0.62;
                to = sorted[index].bars < 4 ? before : wave ? 0.2 : 0.25;
                break;
        }
        set(index, from, to);
        before = to;
    }
}

AutoResult autoFill(int firstBar, int bars, juce::Random& random, std::optional<int> fixedTonic, std::optional<Mode> fixedMode)
{
    return autoFill(firstBar, bars, random, AutoOptions { fixedTonic, fixedMode, Dynamics::arc });
}

AutoResult autoFill(int firstBar, int bars, juce::Random& random, const AutoOptions& options)
{
    AutoResult result;
    // Mostly major and minor, now and then a colourful mode; guitar-friendly keys more often.
    if (options.mode)
        result.key.mode = *options.mode;
    else
    {
        static const std::array<std::pair<Mode, int>, numModes> modeWeights { {
            { Mode::ionian, 30 }, { Mode::aeolian, 26 }, { Mode::dorian, 10 }, { Mode::mixolydian, 9 }, { Mode::harmonicMinor, 9 },
            { Mode::lydian, 6 }, { Mode::phrygian, 5 }, { Mode::melodicMinor, 4 }, { Mode::locrian, 1 } } };
        auto pick = random.nextInt(100);
        for (const auto& [mode, weight] : modeWeights)
        {
            if (pick < weight) { result.key.mode = mode; break; }
            pick -= weight;
        }
    }
    if (options.tonic)
        result.key.tonic = wrap(*options.tonic);
    else
    {
        static const std::array<int, 12> tonicWeights { 3, 1, 3, 1, 3, 2, 1, 3, 1, 3, 1, 1 };
        auto tonicPick = random.nextInt(23);
        for (int tonic = 0; tonic < 12; ++tonic)
        {
            if (tonicPick < tonicWeights[static_cast<size_t>(tonic)]) { result.key.tonic = tonic; break; }
            tonicPick -= tonicWeights[static_cast<size_t>(tonic)];
        }
    }

    // The material of the mode: progressions that go round (four bars; two-bar figures twice),
    // whole eight-bar progressions, and the ways to close a part.
    std::vector<Bars> loops, eights, finals, halves, deceptives;
    for (const auto& entry : library(result.key.mode))
    {
        const auto parts = splitBars(entry.degrees);
        if (entry.kind == Kind::body && parts.size() == 4) loops.push_back(parts);
        else if (entry.kind == Kind::body && parts.size() == 2) loops.push_back(repeatTo(parts, 4));
        else if (entry.kind == Kind::body && parts.size() == 8) eights.push_back(parts);
        else if (entry.kind == Kind::cadence) finals.push_back(parts);
        else if (entry.kind == Kind::halfCadence) halves.push_back(parts);
        else if (entry.kind == Kind::deceptive) deceptives.push_back(parts);
    }
    if (loops.empty() || finals.empty())
        return result;
    if (halves.empty()) halves = finals;
    const auto any = [&](const auto& list) -> const auto& { return list[static_cast<size_t>(random.nextInt(static_cast<int>(list.size())))]; };
    const auto chance = [&](int percent) { return random.nextInt(100) < percent; };
    const auto& more = extras(result.key.mode);
    const auto& scale = scaleOf(result.key.mode);
    const auto tonicToken = scale[2] == 4 ? juce::String("I") : scale[4] == 6 ? text("i°") : juce::String("i");

    // Verse: one progression that goes round.
    const auto verseEight = ! eights.empty() && chance(25) ? std::optional<Bars>(any(eights)) : std::nullopt;
    // What goes round in the verse (of an eight-bar progression its first half): the intro plays it, the chorus leaves it.
    const auto verseLoop = verseEight ? Bars(verseEight->begin(), verseEight->begin() + 4) : any(loops);
    // Chorus: another one - best one that starts on another chord and shares little with the verse.
    auto chorusCandidates = loops;
    for (const auto* degrees : more.chorus)
        chorusCandidates.push_back(splitBars(text(degrees)));
    Bars chorusLoop = verseLoop;
    auto best = -1;
    for (const auto& candidate : chorusCandidates)
    {
        if (candidate == verseLoop)
            continue;
        auto score = candidate.front() != verseLoop.front() ? 6 : 0;
        for (size_t bar = 0; bar < 4; ++bar)
            score += candidate[bar] != verseLoop[bar] ? 1 : 0;
        score += random.nextInt(5);
        if (score > best)
        {
            best = score;
            chorusLoop = candidate;
        }
    }
    // The chord that wants to go on (the end of a half cadence), for the last bar before a louder part.
    const auto half = any(halves);
    const auto tension = half.back();
    const auto bridgeLoop = splitBars(text(any(more.bridge)));
    const auto preOpening = splitBars(text(any(more.pre)));
    const auto final = any(finals);

    const auto phrases = bars / 4;
    const auto rest = bars % 4;
    const auto form = juce::StringArray::fromTokens(formFor(phrases), " ", {});
    const auto countOf = [&](juce::juce_wchar kind) { int count = 0; for (const auto& part : form) count += part[0] == kind ? 1 : 0; return count; };
    const auto keyText = keyName(result.key);
    int verses = 0, choruses = 0, bridges = 0;
    auto bar = firstBar;
    for (int index = 0; index < form.size(); ++index)
    {
        const auto kind = form[index][0];
        const auto length = form[index].substring(1).getIntValue();
        const auto next = index + 1 < form.size() ? form[index + 1][0] : juce::juce_wchar { 0 };
        const auto last = index == form.size() - 1;
        Bars part;
        juce::String name;
        switch (kind)
        {
            case 'I':
                name = "Intro";
                part = repeatTo(verseLoop, length);
                break;
            case 'S':
                name = text("Strophe");
                if (countOf('S') > 1)
                    name << " " << ++verses;
                part = repeatTo(verseEight && length >= 8 ? *verseEight : verseLoop, length);
                if (next == 'R' && length >= 8)
                    endWith(part, half);                 // straight into the chorus: the verse ends open
                else if (! last && length >= 8 && chance(60))
                    part.back() = tension;               // the second time round turns towards what comes
                break;
            case 'P':
                name = "Pre-Chorus";
                part = repeatTo(preOpening, length);
                endWith(part, half);
                if (tension.size() == 1 && tension[0] == "V" && chance(40))
                    part.back() = juce::StringArray { "Vsus4", "V" }; // held back, then let go
                break;
            case 'R':
                name = text("Refrain");
                if (countOf('R') > 1)
                    name << " " << ++choruses;
                part = repeatTo(chorusLoop, length);
                break;
            case 'B':
                name = "Bridge";
                if (countOf('B') > 1)
                    name << " " << ++bridges;
                part = repeatTo(bridgeLoop, length);
                part.back() = tension;
                break;
            default:
                name = "Outro";
                part = repeatTo(chorusLoop, length);
                break;
        }
        if (last && rest < 2)
            endWith(part, final);                        // the song comes home
        result.sections.push_back({ name, bar, length, toChords(joinBars(part), result.key), keyText });
        bar += length;
    }
    if (rest > 0)
    {
        Bars part;
        if (rest != 2)
            part.push_back({ tonicToken });
        if (rest >= 2)
            part.insert(part.end(), final.begin(), final.end());
        result.sections.push_back({ text("Schluss"), bar, rest, toChords(joinBars(part), result.key), keyText });
    }
    setDynamics(result.sections, options.dynamics);
    return result;
}
} // namespace daw::harmony
