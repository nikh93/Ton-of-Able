#include "Accompaniment.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>

#include "DawText.h"
#include "DrumStyles.h"
#include "GuitarSampler.h"
#include "Organ.h"
#include "Synth.h"
#include "Harmony.h"

namespace daw::accompaniment
{
namespace
{
int letterClass(juce::juce_wchar letter)
{
    switch (juce::CharacterFunctions::toUpperCase(letter))
    {
        case 'C': return 0;
        case 'D': return 2;
        case 'E': return 4;
        case 'F': return 5;
        case 'G': return 7;
        case 'A': return 9;
        case 'B': case 'H': return 11;
        default: return -1;
    }
}

/** Pitch class of a note name at the start of text ("F#", "Bb", "H"); length read in used. */
int noteClass(const juce::String& text, int& used)
{
    used = 0;
    if (text.isEmpty())
        return -1;
    auto pitch = letterClass(text[0]);
    if (pitch < 0)
        return -1;
    used = 1;
    if (text.length() > 1 && (text[1] == '#' || text[1] == 'b'))
    {
        pitch += text[1] == '#' ? 1 : -1;
        used = 2;
    }
    return (pitch + 12) % 12;
}

constexpr double overlap = 0.25; // quarters a pad note rings into the next chord

/** Small, repeatable variation of the velocity (no randomness: the same chords give the same notes). */
int humanise(double start, int pitch, int spread)
{
    const auto hash = static_cast<int>(std::llround(start * 97.0)) * 31 + pitch * 17;
    return (((hash % (2 * spread + 1)) + (2 * spread + 1)) % (2 * spread + 1)) - spread;
}

struct Range { int low, high, centre; };
Range padRange(int range)
{
    switch (range)
    {
        case 0: return { 43, 67, 55 };
        case 2: return { 57, 81, 69 };
        default: return { 50, 74, 62 };
    }
}

/** Chooses octaves for the pitch classes: an open voicing, close to the previous one. */
std::vector<int> voice(const std::vector<int>& classes, int rootClass, const std::vector<int>& previous, const Range& range)
{
    std::vector<std::vector<int>> options;
    for (const auto pitchClass : classes)
    {
        std::vector<int> pitches;
        for (int pitch = range.low; pitch <= range.high; ++pitch)
            if (pitch % 12 == pitchClass)
                pitches.push_back(pitch);
        options.push_back(pitches);
    }
    std::vector<int> best;
    auto bestCost = 1.0e9;
    for (int strictness = 2; strictness >= 0 && best.empty(); --strictness)
    {
        std::vector<size_t> choice(options.size(), 0);
        for (;;)
        {
            std::vector<int> notes;
            for (size_t index = 0; index < options.size(); ++index)
                if (! options[index].empty())
                    notes.push_back(options[index][choice[index]]);
            std::sort(notes.begin(), notes.end());
            auto ok = ! notes.empty();
            for (size_t index = 1; ok && index < notes.size(); ++index)
            {
                const auto gap = notes[index] - notes[index - 1];
                if (gap == 0 || (strictness >= 1 && gap == 1))
                    ok = false;
                // Low notes close together sound muddy.
                if (strictness >= 2 && index == 1 && gap < (notes[0] < 55 ? 5 : 3))
                    ok = false;
            }
            const auto span = notes.empty() ? 0 : notes.back() - notes.front();
            if (ok && strictness >= 1 && span > 21)
                ok = false;
            if (ok)
            {
                double mean = 0.0;
                for (const auto note : notes)
                    mean += note;
                mean /= static_cast<double>(notes.size());
                auto cost = 0.3 * std::abs(span - 14) + (notes.front() % 12 == rootClass ? 0.0 : 1.5);
                if (previous.empty())
                    cost += std::abs(mean - range.centre);
                else
                {
                    // Voice leading: every voice moves as little as possible, both ways round.
                    for (const auto note : notes)
                    {
                        auto nearest = 127;
                        for (const auto old : previous)
                            nearest = std::min(nearest, std::abs(note - old));
                        cost += nearest;
                    }
                    for (const auto old : previous)
                    {
                        auto nearest = 127;
                        for (const auto note : notes)
                            nearest = std::min(nearest, std::abs(note - old));
                        cost += nearest;
                    }
                    cost += 0.15 * std::abs(mean - range.centre); // no slow creep up or down
                }
                if (cost < bestCost - 1.0e-9)
                {
                    bestCost = cost;
                    best = notes;
                }
            }
            size_t position = 0;
            while (position < choice.size() && (options[position].empty() || ++choice[position] >= options[position].size()))
                choice[position++] = 0;
            if (position == choice.size())
                break;
        }
    }
    return best;
}

/** At most five voices: drop the fifth, then the highest extensions. */
std::vector<int> padClasses(const ChordTones& chord)
{
    auto intervals = chord.intervals;
    if (intervals.size() > 5)
        intervals.erase(std::remove(intervals.begin(), intervals.end(), 7), intervals.end());
    while (intervals.size() > 5)
        intervals.pop_back();
    std::vector<int> classes;
    for (const auto interval : intervals)
    {
        const auto pitchClass = (chord.root + interval) % 12;
        if (std::find(classes.begin(), classes.end(), pitchClass) == classes.end())
            classes.push_back(pitchClass);
    }
    return classes;
}

/** No note of a pitch may sound into the next note of the same pitch (its note-off would cut it). */
void separate(MidiNotes& notes)
{
    std::sort(notes.begin(), notes.end(), [](const MidiNote& a, const MidiNote& b) { return a.start < b.start || (a.start == b.start && a.pitch < b.pitch); });
    std::map<int, size_t> last;
    for (size_t index = 0; index < notes.size(); ++index)
    {
        if (const auto found = last.find(notes[index].pitch); found != last.end())
        {
            auto& before = notes[found->second];
            before.length = std::max(0.05, std::min(before.length, notes[index].start - before.start));
        }
        last[notes[index].pitch] = index;
    }
}
//==============================================================================
// Rock layers: a rhythm guitar in power chords and a picked bass. The notes
// are written the way they are played - every string of a stroke is a note of
// its own, a few milliseconds after the one before - so the piano roll shows
// (and can change) exactly what sounds.

constexpr double strokeGap = 0.03;  // quarters: the picking hand damps the strings before a muted stroke
constexpr double chordLift = 0.04;  // quarters: the fretting hand lets go before the next chord
constexpr double stabLength = 0.34; // quarters: a chord that is choked right after the stroke
constexpr double gridTolerance = 1.0e-6;

/** Repeatable "randomness" in -1 ... 1: the same chords give the same notes, each take its own. */
double noise(int take, juce::int64 position, int salt) noexcept
{
    auto hash = static_cast<juce::uint64>(position) * 0x9e3779b97f4a7c15ull
              + static_cast<juce::uint64>(take + 1) * 0xbf58476d1ce4e5b9ull + static_cast<juce::uint64>(salt + 1) * 0x94d049bb133111ebull;
    hash ^= hash >> 30;
    hash *= 0xbf58476d1ce4e5b9ull;
    hash ^= hash >> 27;
    hash *= 0x94d049bb133111ebull;
    hash ^= hash >> 31;
    return static_cast<double>(hash >> 11) / 4503599627370496.0 - 1.0;
}

/** The eighths that carry an accent: groups of three, then twos (4/4: 3 + 3 + 2). */
std::vector<int> accentSteps(int steps)
{
    std::vector<int> accents;
    for (int step = 0; step < steps;)
    {
        accents.push_back(step);
        const auto remaining = steps - step;
        step += remaining >= 5 || remaining == 3 ? 3 : 2;
    }
    return accents;
}

enum class Hit { rest, damp, mute, chug, accent, stab, down, up };
struct Stroke
{
    Hit hit = Hit::rest;
    double level = 0.0;
};

/** What the rhythm guitar does on an eighth of the bar. */
Stroke guitarStroke(Energy energy, int step, int steps, const std::vector<int>& accents, bool variation)
{
    const auto group = std::upper_bound(accents.begin(), accents.end(), step) - accents.begin() - 1;
    const auto groupStart = accents[static_cast<size_t>(group)];
    const auto groupEnd = static_cast<size_t>(group) + 1 < accents.size() ? accents[static_cast<size_t>(group) + 1] : steps;
    const auto accented = step == groupStart;
    switch (energy)
    {
        case Energy::verse:
            if (accented)
                return { Hit::accent, 0.95 };
            if (variation && step == steps - 1)
                return { Hit::accent, 0.85 };       // a push into the next bar
            return { Hit::mute, 0.8 };
        case Energy::chorus:
            if (steps == 8)
            {
                // d . d u . u d u
                static const Stroke plain[] { { Hit::down, 1.0 }, {}, { Hit::down, 0.85 }, { Hit::up, 0.6 }, {}, { Hit::up, 0.62 }, { Hit::down, 0.9 }, { Hit::up, 0.6 } };
                if (variation && step == 4)
                    return { Hit::down, 0.8 };
                return plain[step];
            }
            if (accented)
                return { Hit::down, step == 0 ? 1.0 : 0.9 };
            if (step == groupEnd - 1)
                return { Hit::up, 0.6 };
            return variation ? Stroke { Hit::down, 0.8 } : Stroke {};
        case Energy::drive:
            if (accented || (variation && step >= steps - 2))
                return { Hit::accent, 0.95 };
            return { Hit::chug, 0.78 };
        case Energy::ending:
            break;
    }
    return {};
}

/** The fifth of the chord as played in a power chord (diminished and augmented chords keep theirs). */
int powerFifth(const ChordTones& chord)
{
    const auto has = [&](int interval) { return std::find(chord.intervals.begin(), chord.intervals.end(), interval) != chord.intervals.end(); };
    return has(7) ? 7 : has(6) ? 6 : has(8) ? 8 : 7;
}

//------------------------------------------------------------------------------
// Riffs in 4/4, written on sixteenths: two bars that answer each other and a
// third that ends a phrase.
//   X open accent (three strings)   x open downstroke (two strings)   S stab: an accent, choked at once
//   m palm mute   n a lighter palm mute (the quick notes of a gallop)
//   D d downstroke across the chord (strong, lighter)   U upstroke on the high strings
//   - nothing new: what was struck rings on   _ the hand stops the strings
struct Riff
{
    const char* a;
    const char* b;
    const char* ending;
};
constexpr int kickRiff = 3; // verse: accents wherever the kick drum hits

const Riff& verseRiff(int riff)
{
    static const Riff riffs[] {
        { "X-m-m-X-m-m-X-m-", "X-m-m-X-m-m-X-m-", "X-m-m-X-m-m-X-X-" },   // 3 + 3 + 2
        { "X-mnm-mnX-mnm-mn", "X-mnm-mnX-m-X-m-", "X-mnm-mnX-mnX-X-" },   // gallop
        { "S--S--S-m-m-m-m-", "S--S--S-m-mnm-X-", "S--S--S-_---X-X-" },   // syncopated stabs and a stop
        { "X-m-m-m-X-X-m-m-", "X-m-m-m-X-X-m-m-", "X-m-m-m-X-X-X-X-" },   // with the kick (used when no kick is known)
        { "X-----m-m-mnX---", "X-----m-mnm-X-X-", "X-----m-X-m-X-X-" },   // a held chord answered by palm mutes
    };
    return riffs[static_cast<size_t>(juce::jlimit(0, 4, riff))];
}

const Riff& chorusRiff(int riff)
{
    static const Riff riffs[] {
        { "D---d-U---U-D-U-", "D---d-U---U-D-U-", "D---d-U-d-U-D-U-" },   // down . down up . up down up
        { "D---U-D---U-D-U-", "D---U-D---U-D-U-", "D---U-D-d-U-D-U-" },   // 3 + 3 + 2, open
        { "D-dU-UdUD-dU-UdU", "D-dU-UdUD-dU-UdU", "D-dU-UdUD-D-D-D-" },   // sixteenth strumming
        { "D-----------d-U-", "D-------D---d-U-", "D-------D-d-D-D-" },   // big chords
    };
    static const int ofVerse[] { 0, 1, 2, 1, 3 };
    return riffs[static_cast<size_t>(ofVerse[juce::jlimit(0, 4, riff)])];
}

const Riff& driveRiff(int riff)
{
    static const Riff riffs[] {
        { "X-x-x-x-X-x-x-x-", "X-x-x-x-X-x-x-x-", "X-x-x-x-X-x-X-X-" },   // straight downstrokes
        { "X-x-x-X-x-x-X-x-", "X-x-x-X-x-x-X-x-", "X-x-x-X-x-x-X-X-" },   // accents 3 + 3 + 2
        { "X-xxx-xxX-xxx-xx", "X-xxx-xxX-x-X-x-", "X-xxx-xxX-X-X-X-" },   // open gallop
    };
    static const int ofVerse[] { 0, 1, 2, 1, 0 };
    return riffs[static_cast<size_t>(ofVerse[juce::jlimit(0, 4, riff)])];
}

Stroke strokeOf(char symbol, int step)
{
    switch (symbol)
    {
        case 'X': return { Hit::accent, 0.95 };
        case 'x': return { Hit::chug, 0.78 };
        case 'S': return { Hit::stab, 0.95 };
        case 'm': return { Hit::mute, 0.8 };
        case 'n': return { Hit::mute, 0.66 };
        case 'D': return { Hit::down, step == 0 ? 1.0 : 0.9 };
        case 'd': return { Hit::down, 0.84 };
        case 'U': return { Hit::up, 0.6 };
        case '_': return { Hit::damp, 0.0 };
        default: break;
    }
    return {};
}

bool bit(juce::uint64 mask, int step) noexcept
{
    return step >= 0 && step < 64 && ((mask >> step) & 1u) != 0;
}

/** Kick and snare of a bar when no drum track says otherwise: the rock grooves of the drum auto mode. */
juce::uint64 usualKick(Energy energy, int steps, const std::vector<int>& accents)
{
    if (steps == 16)
        return energy == Energy::verse ? 0x0501u : 0x0541u; // 1, 3, 3+  /  1, 2+, 3, 3+
    juce::uint64 mask = 0;
    for (const auto accent : accents)
        mask |= juce::uint64 { 1 } << (accent * 2);
    return mask;
}

/** The guitar on a sixteenth of a 4/4 bar. */
Stroke riffStroke(Energy energy, int riff, int step, bool second, bool variation, juce::uint64 kick)
{
    if (energy == Energy::verse && riff == kickRiff && kick != 0)
    {
        const auto accent = [&](int at) { return at == 0 || at == 16 || bit(kick, at) || (variation && at >= 12 && at % 2 == 0); };
        if (step % 2 == 1)
        {
            if (bit(kick, step) && ! bit(kick, step - 1) && ! bit(kick, step + 1))
                return { Hit::mute, 0.8 };          // a syncopated kick
            // The answering bar runs into its accents: chug, chug, chugga - chord.
            return second && ! variation && accent(step + 1) && ! accent(step - 1) ? Stroke { Hit::mute, 0.66 } : Stroke {};
        }
        return accent(step) ? Stroke { Hit::accent, 0.95 } : Stroke { Hit::mute, 0.8 };
    }
    const auto& pattern = energy == Energy::verse ? verseRiff(riff) : energy == Energy::chorus ? chorusRiff(riff) : driveRiff(riff);
    return strokeOf((variation ? pattern.ending : second ? pattern.b : pattern.a)[step], step);
}

MidiNotes generateRock(const std::vector<ChordSymbol>& chords, const AccompanimentStyle& style, double quartersPerBar, double fromBar, const SongForm* form)
{
    MidiNotes notes;
    const auto guitar = style.layer == AccompanimentStyle::Layer::guitar;
    const auto eighths = std::max(2, static_cast<int>(std::llround(quartersPerBar * 2.0)));
    const auto accents = accentSteps(eighths);
    // The bass moves on sixteenths, the guitar too where riffs are written (4/4); else on eighths.
    const auto sixteenths = juce::jlimit(4, 64, eighths * 2);
    const auto riffs = eighths == 8;
    const auto steps = ! guitar || riffs ? sixteenths : eighths;
    const auto stepQuarters = quartersPerBar / steps;
    const auto eighthBars = 0.5 / quartersPerBar;
    const auto toQuarters = [&](double bar) { return (bar - fromBar) * quartersPerBar; };
    const auto energyAt = [&](int bar)
    {
        const auto energy = form != nullptr ? form->at(bar) : Energy::verse;
        if (energy == Energy::ending || ! guitar)
            return energy;
        return style.rhythm == 0 ? Energy::verse : style.rhythm == 2 ? Energy::chorus : energy;
    };
    // The song's dynamics: how hard the hands play, and below which level they play less or rest.
    const auto dynamic = form != nullptr && form->hasDynamics();
    const auto levelAt = [&](double bar) { return dynamic ? form->level(bar) : 1.0; };
    const auto force = [&](double bar) { return dynamic ? 0.8 + 0.28 * levelAt(bar) : 1.0; };
    const auto steadyAt = [&](int bar) { return dynamic ? form->steadyLevel(bar) : 1.0; };
    const auto second = style.take % 2 == 1; // the doubling guitar comes in later
    const auto rests = [&](int bar)
    {
        return dynamic && form->at(bar) != Energy::ending && (steadyAt(bar) < dynamicsSilent || (guitar && second && steadyAt(bar) < dynamicsSparse));
    };
    const auto drumsKnown = form != nullptr && form->drumSteps == sixteenths;
    const auto kickAt = [&](int bar, Energy energy)
    {
        const auto played = drumsKnown ? form->kick(bar) : 0;
        return played != 0 ? played : usualKick(energy, sixteenths, accents);
    };

    for (const auto& symbol : chords)
    {
        const auto chord = parse(symbol.name);
        if (! chord || symbol.length <= 0.0)
            continue;
        const auto chordEnd = toQuarters(symbol.end());
        const auto fifth = powerFifth(*chord);
        const auto guitarRoot = 40 + ((chord->root - 40) % 12 + 12) % 12;   // E2 ... D#3: the two low strings
        const auto bassRoot = 28 + ((chord->bass - 28) % 12 + 12) % 12;     // E1 ... D#2
        std::vector<size_t> ringing; // open guitar notes of this chord

        const auto bassNote = [&](double position, int pitch, double level, double length)
        {
            const auto id = static_cast<juce::int64>(std::llround(position * 960.0));
            const auto at = std::max(0.0, toQuarters(position) + 0.004 * noise(style.take + 16, id, 0));
            notes.push_back({ at, std::max(0.05, std::min(length, chordEnd - chordLift - at)), pitch,
                              openVelocity(level * force(position) * (1.0 + 0.06 * noise(style.take + 16, id, 1))) });
        };
        const auto play = [&](double position, Stroke stroke, bool ending)
        {
            if (stroke.hit == Hit::rest)
                return;
            const auto id = static_cast<juce::int64>(std::llround(position * 960.0));
            const auto time = toQuarters(position);
            const auto muted = stroke.hit == Hit::mute;
            const auto at = std::max(0.0, time + 0.011 * 0.5 * (noise(style.take, id, 0) + noise(style.take, id, 1)));
            if (muted || stroke.hit == Hit::damp)
            {
                // The palm on the bridge stops whatever still rings.
                for (const auto index : ringing)
                    notes[index].length = std::max(0.05, std::min(notes[index].length, at - strokeGap - notes[index].start));
                ringing.clear();
                if (! muted)
                    return;
            }
            // Strings in the order the pick crosses them.
            std::vector<int> strings { guitarRoot, guitarRoot + fifth };
            if (stroke.hit == Hit::accent || stroke.hit == Hit::down || stroke.hit == Hit::stab)
                strings.push_back(guitarRoot + 12);
            else if (stroke.hit == Hit::up)
                strings = { guitarRoot + 12, guitarRoot + fifth };
            const auto spread = stroke.hit == Hit::down ? (ending ? 0.02 : 0.018) : stroke.hit == Hit::up ? 0.012
                              : stroke.hit == Hit::accent || stroke.hit == Hit::stab ? 0.01 : 0.006;
            const auto level = stroke.level * force(position) * (1.0 + 0.09 * noise(style.take, id, 2));
            for (size_t string = 0; string < strings.size(); ++string)
            {
                const auto start = at + spread * static_cast<double>(string) / static_cast<double>(strings.size() - 1);
                // The pick loses force across the strings.
                const auto force = level * std::pow(0.92, static_cast<double>(string)) * (1.0 + 0.03 * noise(style.take, id, 3 + static_cast<int>(string)));
                if (muted)
                {
                    notes.push_back({ start, 0.45, strings[string], mutedVelocity(force) });
                    continue;
                }
                // A string that is struck again starts anew.
                for (auto index = ringing.begin(); index != ringing.end();)
                {
                    if (notes[*index].pitch != strings[string])
                    {
                        ++index;
                        continue;
                    }
                    notes[*index].length = std::max(0.05, std::min(notes[*index].length, start - notes[*index].start));
                    index = ringing.erase(index);
                }
                if (stroke.hit == Hit::stab)
                    notes.push_back({ start, std::max(0.05, std::min(stabLength, chordEnd - chordLift - start)), strings[string], openVelocity(force) });
                else
                {
                    ringing.push_back(notes.size());
                    notes.push_back({ start, std::max(0.05, chordEnd - chordLift - start), strings[string], openVelocity(force) });
                }
            }
            if (stroke.hit == Hit::stab)
            {
                // The fretting hand lets go: nothing rings past the stab.
                for (const auto index : ringing)
                    notes[index].length = std::max(0.05, std::min(notes[index].length, at + stabLength - notes[index].start));
                ringing.clear();
            }
        };
        const auto strong = [&](Energy energy) -> Stroke
        {
            return energy == Energy::chorus || energy == Energy::ending ? Stroke { Hit::down, energy == Energy::ending ? 1.0 : 0.95 } : Stroke { Hit::accent, 0.95 };
        };

        // A chord between the steps is struck where it stands.
        const auto firstStep = symbol.bar * steps;
        const auto offGrid = std::abs(firstStep - std::round(firstStep)) > 1.0e-4;
        if (offGrid && ! rests(static_cast<int>(std::floor(symbol.bar))))
        {
            const auto energy = energyAt(static_cast<int>(std::floor(symbol.bar)));
            if (guitar)
                play(symbol.bar, strong(energy), energy == Energy::ending);
            else
                bassNote(symbol.bar, bassRoot, 0.95, energy == Energy::ending ? chordEnd : stepQuarters * 2.0);
        }
        for (auto bar = static_cast<int>(std::floor(symbol.bar + gridTolerance)); bar < symbol.end() - gridTolerance; ++bar)
        {
            const auto energy = energyAt(bar);
            const auto variation = form != nullptr && form->variation(bar);
            const auto inChord = [&](int step)
            {
                const auto position = bar + static_cast<double>(step) / steps;
                return position >= symbol.bar - gridTolerance && position < symbol.end() - gridTolerance
                    && ! (offGrid && position < symbol.bar + 0.6 / steps);
            };
            const auto isFirst = [&](int step) { return ! offGrid && bar + static_cast<double>(step) / steps < symbol.bar + gridTolerance; };

            if (rests(bar))
            {
                // Nothing rings into a bar of rest.
                const auto stop = toQuarters(std::max(symbol.bar, static_cast<double>(bar)));
                for (const auto index : ringing)
                    notes[index].length = std::max(0.05, std::min(notes[index].length, stop - chordLift - notes[index].start));
                ringing.clear();
                continue;
            }
            const auto lift = dynamic && form->lift(bar);
            if (dynamic && energy != Energy::ending && steadyAt(bar) < dynamicsSparse)
            {
                // Hardly there: the guitar chugs softly on the beats (a ringing chord through the amp would be
                // as loud as anything), the bass holds its note. Into a louder part both wake up with eighths.
                const auto half = steps / 2;
                for (int step = 0; step < steps; ++step)
                {
                    if (! inChord(step))
                        continue;
                    const auto rising = lift && step >= half;
                    const auto grow = rising ? static_cast<double>(step - half) / half : 0.0;
                    const auto position = bar + static_cast<double>(step) / steps;
                    if (guitar)
                    {
                        if (step % (rising ? 2 : 4) == 0 || isFirst(step))
                            play(position, { Hit::mute, 0.6 + 0.35 * grow }, false);
                    }
                    else if (rising ? step % 2 == 0 : step == 0 || isFirst(step))
                        bassNote(position, bassRoot, rising ? 0.74 + 0.16 * grow : 0.78,
                                 rising ? 2 * stepQuarters - 0.04 : ((lift ? half : steps) - step) * stepQuarters - 0.04);
                }
                continue;
            }

            if (energy == Energy::ending)
            {
                for (int step = 0; step < steps; ++step)
                    if (inChord(step) && isFirst(step))
                    {
                        if (guitar)
                            play(bar + static_cast<double>(step) / steps, strong(energy), true);
                        else
                            bassNote(bar + static_cast<double>(step) / steps, bassRoot, 0.95, chordEnd);
                    }
                continue;
            }

            if (! guitar)
            {
                // Bass: with the kick drum. Every kick is a note; what comes between depends on the part.
                const auto kick = kickAt(bar, energy);
                const auto snare = drumsKnown ? form->snare(bar) : (steps == 16 ? juce::uint64 { 0x1010 } : juce::uint64 { 0 });
                std::array<double, 64> level {};
                std::array<int, 64> interval {};
                int low = steps, high = 0;
                for (int step = 0; step < steps; ++step)
                    if (inChord(step))
                    {
                        low = std::min(low, step);
                        high = step + 1;
                    }
                if (low >= high)
                    continue;
                const auto put = [&](int step, double force, int pitch = 0)
                {
                    if (step < low || step >= high || force <= level[static_cast<size_t>(step)])
                        return;
                    level[static_cast<size_t>(step)] = force;
                    interval[static_cast<size_t>(step)] = pitch;
                };
                // Kicks on the eighths, and syncopated ones that stand alone (a double bass roll is not followed).
                for (int step = low; step < high; ++step)
                    if (bit(kick, step) && (step % 2 == 0 || (! bit(kick, step - 1) && ! bit(kick, step + 1))))
                        put(step, 0.95);
                if (isFirst(low) || low == 0)
                    put(low, 0.95);
                const auto toBarEnd = high == steps;
                if (energy == Energy::verse)
                {
                    // Space: a short lead-in before a kick that follows a pause, and into the next bar
                    // (but not on the backbeat: that is the snare's).
                    int previous = low;
                    for (int step = low + 1; step <= high; ++step)
                    {
                        const auto target = step == high ? toBarEnd : level[static_cast<size_t>(step)] > 0.9;
                        if (! target)
                            continue;
                        if (step - previous >= 6 && ! bit(snare, step - 2))
                            put(step - 2, 0.72);
                        previous = step;
                    }
                }
                else if (energy == Energy::chorus)
                    for (int step = 0; step < steps; step += 4)   // the beats carry the open chords
                        put(step, 0.84);
                else
                    for (int step = 0; step < steps; step += 2)   // driving eighths
                        put(step, step % 4 == 0 ? 0.86 : 0.78);
                if (lift)
                    for (int step = steps / 2; step < steps; step += 2)   // into a louder part: eighths that grow
                        put(step, 0.8 + 0.16 * (step - steps / 2) / (steps / 2.0));

                // A phrase ends with the fifth, and the octave where the neck allows it.
                if (variation && toBarEnd && chord->bass == chord->root)
                {
                    const auto octave = bassRoot + 12 <= 46 ? 12 : fifth;
                    if (energy == Energy::verse)
                        put(steps - 2, 0.8, fifth), interval[static_cast<size_t>(steps - 2)] = fifth;
                    else
                    {
                        put(steps - 4, 0.86, fifth), interval[static_cast<size_t>(steps - 4)] = fifth;
                        put(steps - 2, 0.88, octave), interval[static_cast<size_t>(steps - 2)] = octave;
                    }
                }
                for (int step = low; step < high; ++step)
                {
                    if (level[static_cast<size_t>(step)] <= 0.0)
                        continue;
                    auto next = step + 1;
                    while (next < high && level[static_cast<size_t>(next)] <= 0.0)
                        ++next;
                    auto length = next - step;
                    if (energy == Energy::verse)
                    {
                        // The verse leaves the backbeat to the snare.
                        for (int later = step + 1; later < next; ++later)
                            if (bit(snare, later))
                            {
                                length = later - step;
                                break;
                            }
                        length = std::min(length, 4);
                    }
                    bassNote(bar + static_cast<double>(step) / steps, bassRoot + interval[static_cast<size_t>(step)], level[static_cast<size_t>(step)],
                             std::max(stepQuarters * 0.7, length * stepQuarters - (energy == Energy::verse ? 0.06 : 0.02)));
                }
                continue;
            }

            const auto answer = form != nullptr && form->partBar(bar) % 2 == 1;
            const auto kick = kickAt(bar, energy);
            for (int step = 0; step < steps; ++step)
            {
                if (! inChord(step))
                    continue;
                const auto position = bar + static_cast<double>(step) / steps;
                const auto first = isFirst(step);
                auto stroke = riffs ? riffStroke(energy, style.riff, step, answer, variation, kick)
                                    : guitarStroke(energy, step, steps, accents, variation);
                if (lift && step >= steps / 2)
                {
                    // Into a louder part: open eighths, each a little harder than the one before.
                    const auto onEighth = ! riffs || step % 2 == 0;
                    stroke = onEighth ? Stroke { energy == Energy::chorus ? Hit::down : Hit::accent, 0.84 + 0.16 * (step - steps / 2) / (steps / 2.0) } : Stroke {};
                }
                // A quiet part stays under the palm: through the amp an open chord is loud, however softly it is struck.
                else if (dynamic && steadyAt(bar) < dynamicsQuiet
                         && (stroke.hit == Hit::accent || stroke.hit == Hit::stab || stroke.hit == Hit::down || stroke.hit == Hit::up))
                    stroke.hit = Hit::mute;
                if (first && stroke.hit != Hit::accent && stroke.hit != Hit::down && stroke.hit != Hit::stab)
                    stroke = strong(energy);    // a new chord is heard
                else if (! first && (stroke.hit == Hit::accent || stroke.hit == Hit::stab) && energy == Energy::verse
                         && position + eighthBars >= symbol.end() - gridTolerance && symbol.end() < bar + 1 - gridTolerance)
                    stroke = { Hit::mute, 0.8 }; // no accent right before a chord change within the bar
                play(position, stroke, false);
            }
        }
    }
    return notes;
}
//------------------------------------------------------------------------------
// Rock organ: the right hand of a tonewheel organ. Its keys know no force, so
// the velocity says what the rotary speaker does while the note sounds
// (organFastFromVelocity).

static_assert(organFastFromVelocity == Organ::fastFromVelocity && organFullFromVelocity == Organ::softBelowVelocity);

/** Root, third (or the suspended tone), fifth and seventh. */
std::vector<int> organClasses(const ChordTones& chord)
{
    std::vector<int> classes { chord.root % 12 };
    const auto has = [&](int interval) { return std::find(chord.intervals.begin(), chord.intervals.end(), interval) != chord.intervals.end(); };
    const auto add = [&](std::initializer_list<int> candidates)
    {
        for (const auto interval : candidates)
            if (has(interval))
            {
                if (const auto pitchClass = (chord.root + interval) % 12; std::find(classes.begin(), classes.end(), pitchClass) == classes.end())
                    classes.push_back(pitchClass);
                return;
            }
    };
    add({ 4, 3, 5, 2 });
    add({ 7, 6, 8 });
    add({ 10, 11 });
    return classes;
}

/** A close position between B3 and B5, as near to the chord before as the hand gets: above the
    power chords of the guitars (E2 ... G4), where an organ is heard next to them. */
std::vector<int> closeVoicing(const std::vector<int>& classes, const std::vector<int>& previous)
{
    const auto wanted = [&](int pitch) { return std::find(classes.begin(), classes.end(), pitch % 12) != classes.end(); };
    std::vector<int> best;
    auto bestCost = 1.0e9;
    for (int lowest = 59; lowest <= 71; ++lowest)
    {
        if (! wanted(lowest))
            continue;
        std::vector<int> notes { lowest };
        for (int pitch = lowest + 1; pitch < lowest + 12; ++pitch)
            if (wanted(pitch))
                notes.push_back(pitch);
        double mean = 0.0;
        for (const auto note : notes)
            mean += note;
        mean /= static_cast<double>(notes.size());
        auto cost = (previous.empty() ? 1.0 : 0.15) * std::abs(mean - 67.0);
        for (const auto note : notes)
        {
            auto nearest = previous.empty() ? 0 : 127;
            for (const auto old : previous)
                nearest = std::min(nearest, std::abs(note - old));
            cost += nearest;
        }
        for (const auto old : previous)
        {
            auto nearest = 127;
            for (const auto note : notes)
                nearest = std::min(nearest, std::abs(note - old));
            cost += nearest;
        }
        if (cost < bestCost - 1.0e-9)
        {
            bestCost = cost;
            best = notes;
        }
    }
    return best;
}

// Where the level of a bar (SongForm::steadyLevel) changes what the hand plays. Without dynamics
// the kind of part says it: a first verse lies, later verses and driven parts stab, the chorus is full.
constexpr double organStabsFrom = 0.5;    // from here: the full registration, short chords in a rhythm
constexpr double organBusyFrom = 0.64;    // from here: the stabs get denser
constexpr double organFullFrom = 0.78;    // from here: chords held with the octave on top, the speaker fast
constexpr double organPushFrom = 0.9;     // from here: the held chord is struck again within the bar
constexpr double organStabLength = 0.3;   // quarters
constexpr double glissandoQuarters = 0.5; // the palm runs up the keys over the last eighth before a full part
constexpr int glissandoKeys = 7;

/** The eighths of a bar on which the organ strikes, bit n = the n-th eighth: stabs below
    organFullFrom, above it the held chord struck again. Two bars make a phrase (answer: the second). */
juce::uint64 organSteps(double level, int eighths, const std::vector<int>& accents, bool answer, bool variation)
{
    const auto bits = [](std::initializer_list<int> steps)
    {
        juce::uint64 mask = 0;
        for (const auto step : steps)
            mask |= juce::uint64 { 1 } << step;
        return mask;
    };
    const auto full = level >= organFullFrom;
    if (eighths != 8)
    {
        // Other metres: on the accents of the bar.
        juce::uint64 mask = 0;
        for (size_t index = 0; index < accents.size(); ++index)
            if (full ? index == 0 || (level >= organPushFrom && index == 1) : index > 0 || level >= organBusyFrom || accents.size() == 1)
                mask |= juce::uint64 { 1 } << accents[index];
        return mask;
    }
    if (full)
        return level >= organPushFrom ? (answer ? bits({ 0, 3, 6 }) : bits({ 0, 3 })) : (answer ? bits({ 0, 3 }) : bits({ 0 }));
    // Off the beat while there is room, the 3-3-2 of rock when it gets busy; a phrase ends with a push.
    const auto steps = level >= organBusyFrom ? (answer ? bits({ 0, 3, 5 }) : bits({ 0, 3, 6 })) : (answer ? bits({ 3, 5 }) : bits({ 3, 6 }));
    return variation ? steps | bits({ 6, 7 }) : steps;
}

MidiNotes generateOrgan(const std::vector<ChordSymbol>& chords, const AccompanimentStyle& style, double quartersPerBar, double fromBar, const SongForm* form)
{
    MidiNotes notes;
    const auto eighths = juce::jlimit(2, 64, static_cast<int>(std::llround(quartersPerBar * 2.0)));
    const auto accents = accentSteps(eighths);
    const auto toQuarters = [&](double bar) { return (bar - fromBar) * quartersPerBar; };
    const auto energyAt = [&](int bar)
    {
        const auto energy = form != nullptr ? form->at(bar) : Energy::verse;
        if (energy == Energy::ending)
            return energy;
        return style.rhythm == 0 ? Energy::verse : style.rhythm == 2 ? Energy::chorus : energy;
    };
    const auto dynamic = form != nullptr && form->hasDynamics();

    // The voicings first: a glissando leads to the chord that follows.
    std::vector<std::vector<int>> voicings(chords.size());
    {
        std::vector<int> previous;
        auto previousEnd = -1.0e9;
        for (size_t index = 0; index < chords.size(); ++index)
        {
            const auto chord = parse(chords[index].name);
            if (! chord || chords[index].length <= 0.0)
            {
                previous.clear();
                continue;
            }
            if (std::abs(chords[index].bar - previousEnd) > gridTolerance)
                previous.clear(); // after a rest the hand starts anew
            previousEnd = chords[index].end();
            voicings[index] = previous = closeVoicing(organClasses(*chord), previous);
        }
    }

    auto louderBefore = false;
    auto scanned = 0;
    for (size_t index = 0; index < chords.size(); ++index)
    {
        const auto& symbol = chords[index];
        const auto& voicing = voicings[index];
        if (voicing.empty())
            continue;
        const auto chordEnd = toQuarters(symbol.end());
        // The same chord written again goes on: stabs do not mark it.
        const auto goesOn = index > 0 && voicings[index - 1] == voicing && std::abs(chords[index - 1].end() - symbol.bar) <= gridTolerance;
        std::vector<size_t> held;
        const auto release = [&](double at)
        {
            for (const auto key : held)
                notes[key].length = std::max(0.05, std::min(notes[key].length, at - chordLift - notes[key].start));
            held.clear();
        };
        // The three ways the hand, the drawbars and the speaker switch go together:
        // soft: the soft registration, speaker slow; built: the full registration with the octave on top,
        // speaker still slow; full: the same, and the speaker spins up.
        enum class Touch { soft, built, full };
        const auto strike = [&](double position, Touch touch, double until)
        {
            const auto at = toQuarters(position);
            release(at);
            auto pitches = voicing;
            if (touch != Touch::soft)
                pitches.push_back(voicing.front() + 12);
            for (const auto pitch : pitches)
            {
                held.push_back(notes.size());
                notes.push_back({ at, std::max(0.05, until - chordLift - at), pitch,
                                  touch == Touch::full ? organFastVelocity : touch == Touch::built ? organSlowVelocity : organSoftVelocity });
            }
        };
        // A stab: the chord with the octave on top, let go at once.
        const auto stab = [&](double position)
        {
            const auto at = toQuarters(position);
            release(at);
            auto pitches = voicing;
            pitches.push_back(voicing.front() + 12);
            for (const auto pitch : pitches)
                notes.push_back({ at, std::max(0.05, std::min(organStabLength, chordEnd - chordLift - at)), pitch, organSlowVelocity });
        };
        // The palm glissando: white keys up to just below the top of the chord that follows.
        const auto glissando = [&](double position, double until)
        {
            const auto next = index + 1 < chords.size() && ! voicings[index + 1].empty() && std::abs(chords[index + 1].bar - symbol.end()) <= gridTolerance
                                ? voicings[index + 1].front() : voicing.front();
            std::vector<int> keys;
            for (int pitch = next + 11; static_cast<int>(keys.size()) < glissandoKeys; --pitch)
                if (const auto key = pitch % 12; key == 0 || key == 2 || key == 4 || key == 5 || key == 7 || key == 9 || key == 11)
                    keys.push_back(pitch);
            const auto start = toQuarters(position), end = until - chordLift;
            release(start);
            const auto spacing = (end - start) / glissandoKeys;
            for (int key = 0; key < glissandoKeys; ++key)
            {
                const auto at = start + spacing * key;
                notes.push_back({ at, std::max(0.02, std::min(spacing * 1.5, end - at)), keys[static_cast<size_t>(glissandoKeys - 1 - key)], organFastVelocity });
            }
        };
        auto first = true;
        auto last = Touch::soft;
        for (auto bar = static_cast<int>(std::floor(symbol.bar + gridTolerance)); bar < symbol.end() - gridTolerance; ++bar)
        {
            const auto energy = energyAt(bar);
            const auto from = std::max(symbol.bar, static_cast<double>(bar)), to = std::min(symbol.end(), bar + 1.0);
            // A verse that follows a louder part keeps the drawbars of that part: the song builds.
            for (; scanned < bar; ++scanned)
                louderBefore = louderBefore || (energyAt(scanned) != Energy::verse && energyAt(scanned) != Energy::ending);
            auto touch = energy == Energy::chorus || energy == Energy::ending ? Touch::full
                       : energy == Energy::drive || louderBefore ? Touch::built : Touch::soft;
            auto level = touch == Touch::full ? 0.82 : 0.7;
            auto rests = false;
            if (dynamic && energy != Energy::ending)
            {
                // With dynamics the level says it: out, the soft registration, stabs, held and the speaker fast.
                level = form->steadyLevel(bar);
                rests = level < dynamicsSparse;
                touch = level < organStabsFrom ? Touch::soft : level < organFullFrom ? Touch::built : Touch::full;
            }
            const auto full = touch == Touch::full;
            const auto variation = form != nullptr && form->variation(bar) && energy != Energy::ending;
            // Into a part that is all out: the last beat is struck full - the rotary speaker already speeds
            // up, as an organist switches it a beat early - and the palm runs up the keys into it.
            const auto next = energyAt(bar + 1);
            const auto intoFull = dynamic ? form->lift(bar) && form->steadyLevel(bar + 1) >= organFullFrom
                                          : variation && ! full && next == Energy::chorus;
            const auto beat = bar + 1.0 - 1.0 / quartersPerBar;
            const auto runFrom = bar + 1.0 - glissandoQuarters / quartersPerBar;
            const auto run = intoFull && to > bar + 1.0 - gridTolerance && runFrom > from + gridTolerance;
            if (rests)
            {
                release(toQuarters(from));
                first = true;
                if (run)
                    glissando(runFrom, toQuarters(to)); // out of the silence
                continue;
            }
            // The last beat of a phrase is struck again where the organ is full or about to be.
            const auto pickup = variation && (full || intoFull || (! dynamic && next == Energy::ending))
                                && beat > from + gridTolerance && beat < to - gridTolerance;
            const auto until = pickup ? beat : run ? runFrom : to;
            const auto steps = organSteps(level, eighths, accents, form != nullptr && form->partBar(bar) % 2 == 1, variation);
            auto struck = from;
            const auto again = [&](int step, double& position)
            {
                position = bar + static_cast<double>(step) / eighths;
                // (not right after a chord that starts between the steps)
                return ((steps >> step) & 1) != 0 && position >= from - gridTolerance && position < until - gridTolerance && position >= struck + 0.75 / eighths;
            };
            if (touch == Touch::built && energy != Energy::ending)
            {
                // Stabs: a new chord is heard at once, then the rhythm of the bar.
                release(toQuarters(from));
                if (first && ! goesOn)
                    stab(from);
                else
                    struck = -1.0e9;
                for (int step = 0; step < eighths; ++step)
                    if (double position = 0.0; again(step, position))
                    {
                        stab(position);
                        struck = position;
                    }
            }
            else
            {
                // A soft chord is held across the bar lines; a full one is struck every bar, and again where it pushes.
                if (first || full || touch != last)
                    strike(from, touch, full && energy != Energy::ending ? toQuarters(to) : chordEnd);
                if (full && energy != Energy::ending)
                    for (int step = 1; step < eighths; ++step)
                        if (double position = 0.0; again(step, position))
                        {
                            strike(position, touch, toQuarters(to));
                            struck = position;
                        }
            }
            first = false;
            last = touch;
            if (pickup)
            {
                strike(beat, Touch::full, run ? toQuarters(runFrom) : full ? toQuarters(to) : chordEnd);
                last = Touch::full;
            }
            if (run)
            {
                glissando(runFrom, toQuarters(to));
                first = true;
            }
        }
    }
    return notes;
}
} // namespace

int mutedVelocity(double level) noexcept
{
    return juce::jlimit(1, GuitarSampler::palmMuteBelow - 1, static_cast<int>(std::lround((level - 0.4) / 0.6 * (GuitarSampler::palmMuteBelow - 1))));
}

int openVelocity(double level) noexcept
{
    return juce::jlimit(GuitarSampler::palmMuteBelow, 127,
                        GuitarSampler::palmMuteBelow + static_cast<int>(std::lround((level - 0.4) / 0.6 * (127 - GuitarSampler::palmMuteBelow))));
}

Energy SongForm::at(int bar) const noexcept
{
    const auto index = bar - firstBar;
    return juce::isPositiveAndBelow(index, static_cast<int>(bars.size())) ? bars[static_cast<size_t>(index)] : Energy::verse;
}

bool SongForm::variation(int bar) const noexcept
{
    const auto index = bar - firstBar;
    return juce::isPositiveAndBelow(index, static_cast<int>(phraseEnds.size())) && phraseEnds[static_cast<size_t>(index)];
}

int SongForm::partBar(int bar) const noexcept
{
    const auto index = bar - firstBar;
    return juce::isPositiveAndBelow(index, static_cast<int>(partBars.size())) ? partBars[static_cast<size_t>(index)] : 0;
}

double SongForm::level(double bar) const noexcept
{
    if (levels.empty())
        return 1.0;
    const auto index = juce::jlimit(0, static_cast<int>(levels.size()) - 1, static_cast<int>(std::floor(bar + 1.0e-9)) - firstBar);
    const auto within = juce::jlimit(0.0, 1.0, bar - (firstBar + index));
    return levels[static_cast<size_t>(index)] + (levelEnds[static_cast<size_t>(index)] - levels[static_cast<size_t>(index)]) * within;
}

bool SongForm::lift(int bar) const noexcept
{
    const auto index = bar - firstBar;
    return juce::isPositiveAndBelow(index, static_cast<int>(lifts.size())) && lifts[static_cast<size_t>(index)];
}

double SongForm::steadyLevel(double bar) const noexcept
{
    if (steady.empty())
        return 1.0;
    return steady[static_cast<size_t>(juce::jlimit(0, static_cast<int>(steady.size()) - 1, static_cast<int>(std::floor(bar + 1.0e-9)) - firstBar))];
}

juce::uint64 SongForm::kick(int bar) const noexcept
{
    const auto index = bar - firstBar;
    return juce::isPositiveAndBelow(index, static_cast<int>(kicks.size())) ? kicks[static_cast<size_t>(index)] : 0;
}

juce::uint64 SongForm::snare(int bar) const noexcept
{
    const auto index = bar - firstBar;
    return juce::isPositiveAndBelow(index, static_cast<int>(snares.size())) ? snares[static_cast<size_t>(index)] : 0;
}

namespace
{
/** What the first drum track with clips plays on kick and snare, bar by bar. */
void readDrums(const ArrangementState& state, SongForm& form)
{
    const Track* drums = nullptr;
    for (const auto& track : state.tracks)
        if (track.drums && ! track.clips.empty() && drums == nullptr)
            drums = &track;
    const auto steps = grooves::stepsPerBar(state);
    if (drums == nullptr || steps <= 0 || steps > 64)
        return;
    int kickLane = -1, snareLane = -1;
    for (size_t lane = 0; lane < drumLanes().size(); ++lane)
    {
        if (drumLanes()[lane].note == 36) kickLane = static_cast<int>(lane);
        if (drumLanes()[lane].note == 38) snareLane = static_cast<int>(lane);
    }
    if (kickLane < 0 || snareLane < 0)
        return;
    const auto samplesPerBar = TimeGrid::of(state).samplesPerBar();
    const auto samplesPerStep = samplesPerBar / steps;
    form.drumSteps = steps;
    form.kicks.assign(form.bars.size(), 0);
    form.snares.assign(form.bars.size(), 0);
    for (size_t index = 0; index < form.bars.size(); ++index)
        for (int step = 0; step < steps; ++step)
        {
            const auto time = static_cast<juce::int64>(std::llround((form.firstBar + static_cast<double>(index) + static_cast<double>(step) / steps) * samplesPerBar));
            for (const auto& clip : drums->clips)
            {
                if (clip.pattern < 0 || clip.pattern >= static_cast<int>(drums->patterns.size()) || time < clip.start || time >= clip.start + clip.length)
                    continue;
                const auto& pattern = drums->patterns[static_cast<size_t>(clip.pattern)];
                if (pattern.steps <= 0)
                    break;
                const auto patternStep = static_cast<size_t>(((std::llround((static_cast<double>(time - clip.start) + clip.offset) / samplesPerStep) % pattern.steps) + pattern.steps) % pattern.steps);
                if (pattern.velocity[static_cast<size_t>(kickLane)][patternStep] > 0)
                    form.kicks[index] |= juce::uint64 { 1 } << step;
                if (pattern.velocity[static_cast<size_t>(snareLane)][patternStep] > 0)
                    form.snares[index] |= juce::uint64 { 1 } << step;
                break;
            }
        }
}
} // namespace

SongForm songForm(const ArrangementState& state)
{
    SongForm form;
    auto parts = state.chordSections;
    parts.erase(std::remove_if(parts.begin(), parts.end(), [](const ChordSection& part) { return part.bars <= 0; }), parts.end());
    std::stable_sort(parts.begin(), parts.end(), [](const ChordSection& a, const ChordSection& b) { return a.firstBar < b.firstBar; });

    // The song: all parts and all chords.
    auto first = std::numeric_limits<int>::max(), end = std::numeric_limits<int>::min();
    for (const auto& part : parts)
    {
        first = std::min(first, part.firstBar);
        end = std::max(end, part.firstBar + part.bars);
    }
    const auto partsFirst = first, partsEnd = end;
    for (const auto& chord : state.chords)
    {
        first = std::min(first, static_cast<int>(std::floor(chord.bar + gridTolerance)));
        end = std::max(end, static_cast<int>(std::ceil(chord.end() - gridTolerance)));
    }
    if (first >= end)
        return form;
    form.firstBar = first;
    form.bars.assign(static_cast<size_t>(end - first), Energy::verse);
    form.phraseEnds.assign(form.bars.size(), false);
    form.partBars.assign(form.bars.size(), 0);
    readDrums(state, form);
    const auto fill = [&](int from, int count, Energy energy)
    {
        for (int bar = std::max(from, first); bar < std::min(from + count, end); ++bar)
        {
            form.bars[static_cast<size_t>(bar - first)] = energy;
            form.phraseEnds[static_cast<size_t>(bar - first)] = (bar - from) % 4 == 3 || bar == from + count - 1;
            form.partBars[static_cast<size_t>(bar - first)] = bar - from;
        }
    };

    if (parts.empty())
    {
        // As the plain drum auto mode: verse, verse, chorus, chorus.
        const auto total = end - first;
        const auto body = total >= 5 ? total - 1 : total;
        const auto phrase = body >= 16 ? 8 : 4;
        for (int index = 0, bar = first; bar < first + body; ++index, bar += phrase)
            fill(bar, std::min(phrase, first + body - bar), index % 4 >= 2 ? Energy::chorus : Energy::verse);
        if (total >= 5)
            fill(end - 1, 1, Energy::ending);
        return form;
    }

    // Bars outside the parts are played like a verse.
    fill(first, end - first, Energy::verse);
    const auto roles = grooves::partRoles(parts);
    const auto dynamic = std::any_of(parts.begin(), parts.end(), [](const ChordSection& part) { return part.hasLevel(); });
    std::vector<float> levels(form.bars.size(), -1.0f), levelEnds(form.bars.size(), -1.0f), steady(form.bars.size(), -1.0f);
    auto bar = partsFirst;
    int lastPartBars = 0;
    for (size_t index = 0; index < parts.size(); ++index)
    {
        const auto& part = parts[index];
        if (part.firstBar < bar)
            continue; // overlapping parts: the earlier one wins
        using Role = grooves::PartRole;
        const auto role = roles[index];
        // Verse and intro; chorus, and a closing part is played out; pre-chorus, bridge and further kinds drive.
        fill(part.firstBar, part.bars, role == Role::verse || role == Role::intro ? Energy::verse
                                       : role == Role::chorus || role == Role::outro ? Energy::chorus : Energy::drive);
        if (part.hasLevel())
            for (int inPart = 0; inPart < part.bars; ++inPart)
            {
                const auto at = static_cast<size_t>(part.firstBar + inPart - first);
                levels[at] = part.level + (part.endLevel() - part.level) * static_cast<float>(inPart) / static_cast<float>(part.bars);
                levelEnds[at] = part.level + (part.endLevel() - part.level) * static_cast<float>(inPart + 1) / static_cast<float>(part.bars);
                steady[at] = std::abs(part.endLevel() - part.level) < 0.12f ? (part.level + part.endLevel()) * 0.5f : levels[at];
            }
        bar = part.firstBar + part.bars;
        lastPartBars = part.bars;
    }
    if (dynamic)
    {
        // Parts without a level are as loud as their kind usually is.
        for (size_t at = 0; at < levels.size(); ++at)
        {
            if (levels[at] < 0.0f)
                levels[at] = levelEnds[at] = form.bars[at] == Energy::verse ? 0.5f : form.bars[at] == Energy::chorus ? 0.82f : 0.7f;
            if (steady[at] < 0.0f)
                steady[at] = levels[at];
            // The level decides how a bar is played, too.
            if (steady[at] < static_cast<float>(dynamicsQuiet))
                form.bars[at] = Energy::verse;
            else if (steady[at] >= static_cast<float>(dynamicsLoud) && form.bars[at] == Energy::verse)
                form.bars[at] = Energy::drive;
        }
        form.lifts.assign(levels.size(), false);
        for (size_t at = 0; at + 1 < levels.size(); ++at)
            form.lifts[at] = form.partBars[at + 1] == 0 && levels[at + 1] - levels[at] >= static_cast<float>(dynamicsLift);
        form.levels = levels;
        form.levelEnds = levelEnds;
        form.steady = steady;
    }
    // The last bar ends the song, as on the drums.
    if (partsEnd - partsFirst >= 5 && lastPartBars > 1 && partsEnd == end)
    {
        fill(end - 1, 1, Energy::ending);
        if (dynamic)
        {
            // The last chord is struck for all to hear.
            form.levels.back() = form.levelEnds.back() = form.steady.back() = std::max(form.levels.back(), 0.7f);
            form.lifts.back() = false;
            if (form.lifts.size() >= 2)
                form.lifts[form.lifts.size() - 2] = false;
        }
    }
    return form;
}

std::optional<ChordTones> parse(const juce::String& typed)
{
    const auto name = typed.trim();
    // Names the lead sheet shows in red are rests, not a guess.
    if (! edit::isChordName(name) || name.equalsIgnoreCase("N.C."))
        return std::nullopt;
    int used = 0;
    ChordTones chord;
    chord.root = noteClass(name, used);
    if (chord.root < 0)
        return std::nullopt;
    auto quality = name.substring(used);
    chord.bass = chord.root;
    if (const auto slash = quality.lastIndexOfChar('/'); slash >= 0)
    {
        int bassUsed = 0;
        if (const auto bass = noteClass(quality.substring(slash + 1), bassUsed); bass >= 0)
            chord.bass = bass;
        quality = quality.substring(0, slash);
    }

    auto third = 4, fifth = 7, seventh = -1;
    auto majorSeventh = false, diminished = false, sixth = false;
    std::set<int> extensions;
    const auto addSeventh = [&] { if (seventh < 0) seventh = majorSeventh ? 11 : diminished ? 9 : 10; };
    int position = 0;
    const auto rest = [&] { return quality.substring(position); };
    const auto take = [&](const char* token)
    {
        if (! rest().startsWith(token))
            return false;
        position += juce::String(token).length();
        return true;
    };
    while (position < quality.length())
    {
        if (take("maj") || take("Maj") || take("^") || take(juce::CharPointer_UTF8("\xce\x94")))
        {
            majorSeventh = true;
            if (position >= quality.length() || ! juce::CharacterFunctions::isDigit(quality[position]))
                addSeventh();
        }
        else if (rest().startsWith("M") && ! rest().startsWith("Mi"))
        {
            ++position;
            majorSeventh = true;
            if (position >= quality.length() || ! juce::CharacterFunctions::isDigit(quality[position]))
                addSeventh();
        }
        else if (take("min") || take("m") || take("-"))
            third = 3;
        else if (take("dim") || take(juce::CharPointer_UTF8("\xc2\xb0")))
        {
            third = 3;
            fifth = 6;
            diminished = true;
        }
        else if (take(juce::CharPointer_UTF8("\xc3\xb8")))
        {
            third = 3;
            fifth = 6;
            seventh = 10;
        }
        else if (take("aug") || take("+"))
            fifth = 8;
        else if (take("sus2"))
            third = 2;
        else if (take("sus4") || take("sus"))
            third = 5;
        else if (take("add"))
        {
            const auto number = rest().initialSectionContainingOnly("0123456789");
            position += number.length();
            switch (number.getIntValue())
            {
                case 2: case 9: extensions.insert(14); break;
                case 4: case 11: extensions.insert(17); break;
                case 6: case 13: extensions.insert(21); break;
                default: break;
            }
        }
        else if (take("b5")) fifth = 6;
        else if (take("#5")) fifth = 8;
        else if (take("b9")) { addSeventh(); extensions.insert(13); }
        else if (take("#9")) { addSeventh(); extensions.insert(15); }
        else if (take("#11")) { addSeventh(); extensions.insert(18); }
        else if (take("b13")) { addSeventh(); extensions.insert(20); }
        else if (juce::CharacterFunctions::isDigit(quality[position]))
        {
            const auto number = rest().initialSectionContainingOnly("0123456789");
            position += number.length();
            switch (number.getIntValue())
            {
                case 5: third = -1; break;               // power chord
                case 6: sixth = true; extensions.insert(9); break;
                case 7: addSeventh(); break;
                case 9: if (sixth) extensions.insert(14); else { addSeventh(); extensions.insert(14); } break;
                case 11: addSeventh(); extensions.insert(14); extensions.insert(17); break;
                case 13: addSeventh(); extensions.insert(14); extensions.insert(21); break;
                default: break;
            }
        }
        else
            ++position; // brackets, commas and what is not understood
    }
    std::set<int> intervals { 0, fifth };
    if (third >= 0)
        intervals.insert(third);
    if (seventh >= 0)
        intervals.insert(seventh);
    intervals.insert(extensions.begin(), extensions.end());
    chord.intervals.assign(intervals.begin(), intervals.end());
    return chord;
}

ChordTones coloured(ChordTones chord, int colour)
{
    const auto has = [&](int interval) { return std::find(chord.intervals.begin(), chord.intervals.end(), interval) != chord.intervals.end(); };
    const auto add = [&](int interval) { if (! has(interval)) chord.intervals.push_back(interval); };
    const auto minor = has(3), major = has(4), diminished = has(6) && ! has(7);
    const auto seventh = has(10) || has(11) || (diminished && has(9));
    const auto extended = std::any_of(chord.intervals.begin(), chord.intervals.end(), [](int i) { return i > 12; });
    if (colour >= 1 && ! diminished && ! extended && ! has(13) && ! has(15))
        add(14); // the ninth: open and floating
    if (colour >= 2 && ! diminished)
    {
        if (major && ! seventh && ! has(9))
            add(11);                 // C -> Cmaj9
        else if (minor && ! seventh)
            add(10);                 // Am -> Am9
        if (minor)
            add(17);                 // ... and the eleventh
        else if (has(10) && major && ! has(20) && ! has(21))
            add(21);                 // G7 -> G13
    }
    std::sort(chord.intervals.begin(), chord.intervals.end());
    return chord;
}

MidiNotes generate(const std::vector<ChordSymbol>& chords, const AccompanimentStyle& style, double quartersPerBar, double fromBar, const SongForm* form)
{
    if (style.isRock())
    {
        auto rock = style.layer == AccompanimentStyle::Layer::organ ? generateOrgan(chords, style, quartersPerBar, fromBar, form)
                                                                    : generateRock(chords, style, quartersPerBar, fromBar, form);
        separate(rock);
        return rock;
    }
    MidiNotes notes;
    const auto toQuarters = [&](double bar) { return (bar - fromBar) * quartersPerBar; };
    // The song's dynamics: louder and denser with the level; the shimmer and the bass rest when it is low.
    const auto dynamic = form != nullptr && form->hasDynamics();
    std::vector<int> previousPad;
    int previousBass = -1;
    double previousEnd = -1.0;
    std::map<int, size_t> sounding; // pitch -> note index of held pad/bass notes
    const auto release = [&](double at, bool ringOn)
    {
        for (const auto& [pitch, index] : sounding)
            notes[index].length = std::max(0.05, at + (ringOn ? overlap : 0.0) - notes[index].start);
        sounding.clear();
    };

    for (const auto& symbol : chords)
    {
        const auto parsed = parse(symbol.name);
        const auto start = toQuarters(symbol.bar), end = toQuarters(symbol.end());
        const auto contiguous = std::abs(start - previousEnd) < 1.0e-6;
        if (! contiguous || ! parsed)
        {
            release(previousEnd, false);
            previousPad.clear();
        }
        previousEnd = end;
        if (! parsed)
            continue;
        const auto chord = coloured(*parsed, style.colour);
        const auto level = dynamic ? form->level(symbol.bar) : 0.5;
        const auto steady = dynamic ? form->steadyLevel(symbol.bar) : 0.5;
        const auto louder = [&](int velocity, double range) { return dynamic ? static_cast<int>(std::lround(velocity * (1.0 + range * (level - 0.5) * 2.0))) : velocity; };

        if (style.layer == AccompanimentStyle::Layer::pad)
        {
            const auto voicing = voice(padClasses(chord), chord.root, previousPad, padRange(style.range));
            // Common tones keep sounding, the others ring a little into the new chord.
            std::map<int, size_t> next;
            for (const auto& [pitch, index] : sounding)
                if (std::find(voicing.begin(), voicing.end(), pitch) != voicing.end())
                    next[pitch] = index;
                else
                    notes[index].length = std::max(0.05, start + overlap - notes[index].start);
            for (const auto pitch : voicing)
                if (next.count(pitch) == 0)
                {
                    next[pitch] = notes.size();
                    notes.push_back({ start, end - start, pitch, juce::jlimit(1, 127, louder(74, 0.3) + humanise(start, pitch, 5)) });
                }
            for (const auto& [pitch, index] : next)
                notes[index].length = end - notes[index].start;
            sounding = std::move(next);
            previousPad = voicing;
        }
        else if (style.layer == AccompanimentStyle::Layer::bass)
        {
            const auto low = style.range == 0 ? 26 : style.range == 2 ? 36 : 31;
            auto pitch = low + ((chord.bass - low) % 12 + 12) % 12;
            // Stay close to the previous bass note (an octave lower if that is nearer).
            if (previousBass >= 0 && pitch - 12 >= low - 3 && std::abs(pitch - 12 - previousBass) < std::abs(pitch - previousBass))
                pitch -= 12;
            if (dynamic && steady < 0.2)
            {
                release(start, false);
                continue;
            }
            if (contiguous && sounding.count(pitch) > 0)
                notes[sounding[pitch]].length = end - notes[sounding[pitch]].start;
            else
            {
                release(start, false);
                sounding[pitch] = notes.size();
                notes.push_back({ start, end - start, pitch, juce::jlimit(1, 127, louder(92, 0.22) + humanise(start, pitch, 4)) });
            }
            previousBass = pitch;
        }
        else
        {
            // Shimmer: the chord high up, up and down in even steps, each note ringing on.
            std::vector<int> tones;
            for (const auto pitchClass : padClasses(chord))
            {
                auto pitch = 67 + style.range * 5;
                while (pitch % 12 != pitchClass)
                    ++pitch;
                tones.push_back(pitch);
            }
            std::sort(tones.begin(), tones.end());
            if (tones.size() > 4)
                tones.resize(4);
            std::vector<int> order;
            for (size_t index = 0; index < tones.size(); ++index)
                order.push_back(static_cast<int>(index));
            for (auto index = static_cast<int>(tones.size()) - 2; index > 0; --index)
                order.push_back(index);
            if (dynamic && steady < dynamicsSparse)
                continue;
            // Half as fast while the song is quiet, twice as fast when it is all out.
            auto step = style.rhythm == 0 ? 1.0 : style.rhythm == 2 ? 0.25 : 0.5;
            if (dynamic)
                step = steady < 0.48 ? std::min(1.0, step * 2.0) : steady >= 0.88 ? std::max(0.25, step * 0.5) : step;
            int count = 0;
            for (auto time = start; time < end - 1.0e-6; time += step, ++count)
            {
                const auto pitch = tones[static_cast<size_t>(order[static_cast<size_t>(count) % order.size()])];
                const auto accent = louder(count == 0 ? 66 : 50, 0.35);
                notes.push_back({ time, std::min(step * 2.5, end + step - time), pitch, juce::jlimit(1, 127, accent + humanise(time, pitch, 6)) });
            }
        }
    }
    separate(notes);
    return notes;
}

/** A drum track for the rock mode: the drum auto mode in the style "Rock",
    with the groove of each part chosen to match what the guitars play there. */
const RockGuitarRig& rockGuitarRig(int side) noexcept
{
    static const RockGuitarRig rigs[] {
        { "Helga B 6505+ Red Ch - NoBoost rock.nam", "T3K Marshall JCM900 1960 4x12 - SM57.wav", 16.0f },
        { "Tim R JCM2000 L2 G6.nam", "T3K Marshall JCM900 1960 4x12 - Sennheiser e609.wav", 9.0f },
    };
    return rigs[juce::jlimit(0, 1, side)];
}

juce::Uuid addRockDrums(ArrangementState& state)
{
    return addDrums(state, "Rock");
}

namespace
{
/** The drums of the song as it stands: sections and the patterns they need (none: no song). */
grooves::AutoResult drumsFor(const ArrangementState& state, const juce::String& genre, int variant)
{
    const auto form = songForm(state);
    if (form.bars.empty())
        return {};
    const auto steps = grooves::stepsPerBar(state);
    juce::Random random(20240417 + variant * 7919); // the same song and variant give the same drums
    const auto hasParts = std::any_of(state.chordSections.begin(), state.chordSections.end(), [](const ChordSection& part) { return part.bars > 0; });
    auto result = hasParts ? grooves::autoFill(state.chordSections, steps, random, genre)
                           : grooves::autoFill(form.firstBar, static_cast<int>(form.bars.size()), steps, random, genre);
    if (result.sections.empty())
        return {};
    const auto rock = grooves::find("Rock", steps, false);
    const auto named = [&](const char* name) -> const DrumPattern*
    {
        for (const auto* groove : rock)
            if (groove->pattern.name == text("Rock") + ": " + text(name))
                return &groove->pattern;
        return nullptr;
    };
    const auto addPattern = [&](const DrumPattern& pattern)
    {
        if (std::none_of(result.patterns.begin(), result.patterns.end(), [&](const DrumPattern& p) { return p.name == pattern.name; }))
            result.patterns.push_back(pattern);
    };
    const auto isEnding = [](const DrumSection& section) { return section.fillEvery < 0 && section.fill.isEmpty(); };
    // Rock: closed hi-hat under the palm mutes, the ride when the guitars open up.
    const auto rockGroove = [&](int bar) { return named(form.at(bar) == Energy::verse ? "Standard" : form.at(bar) == Energy::chorus ? "Ride (Refrain)" : "Treibend"); };
    if (result.genre == "Rock" && ! form.hasDynamics())
        for (auto& section : result.sections)
        {
            if (isEnding(section))
                continue;
            const auto* pattern = rockGroove(section.firstBar);
            if (pattern == nullptr)
                continue;
            section.groove = pattern->name;
            addPattern(*pattern);
        }
    if (form.hasDynamics())
    {
        // The drums follow the song's dynamics: a part becomes runs of bars that are played alike -
        // nothing, cymbals only, soft with a rim click, held back, as written, hit hard. Where a part
        // ends there is a fill, a build-up into what is much louder, and nothing before what is quieter;
        // a crash where a part starts that is not quieter than the bar before.
        const auto bandOf = [&](int bar)
        {
            const auto level = form.steadyLevel(bar);
            return level < dynamicsSilent ? 0 : level < dynamicsSparse ? 1 : level < 0.4 ? 2 : level < 0.62 ? 3 : level < 0.85 ? 4 : 5;
        };
        const auto patternNamed = [&](const juce::String& name) -> const DrumPattern*
        {
            for (const auto& pattern : result.patterns)
                if (pattern.name == name)
                    return &pattern;
            return nullptr;
        };
        std::vector<DrumSection> shaped;
        std::vector<DrumPattern> added;
        for (const auto& part : result.sections)
        {
            if (isEnding(part))
            {
                shaped.push_back(part);
                continue;
            }
            const auto partEnd = part.firstBar + part.bars;
            const auto grooveAt = [&](int bar) { const auto* rock = result.genre == "Rock" ? rockGroove(bar) : nullptr; return rock != nullptr ? rock : patternNamed(part.groove); };
            for (int bar = part.firstBar; bar < partEnd;)
            {
                const auto band = bandOf(bar);
                const auto* groove = grooveAt(bar);
                auto end = bar + 1;
                while (end < partEnd && bandOf(end) == band && grooveAt(end) == groove)
                    ++end;
                // No runs of a single bar: a change waits a bar, and a last bar alone belongs to what was before.
                end = std::min(partEnd, std::max(end, bar + 2));
                if (partEnd - end == 1)
                    end = partEnd;
                if (band > 0 && groove != nullptr)
                {
                    auto section = part;
                    section.firstBar = bar;
                    section.bars = end - bar;
                    if (bar > part.firstBar)
                        section.name = part.name + " (" + juce::String(bar - part.firstBar + 1) + ")";
                    const auto played = grooves::atLevel(*groove, band);
                    added.push_back(played);
                    section.groove = played.name;
                    const auto now = form.level(bar), last = form.level(end - 1);
                    const auto before = bar > form.firstBar ? form.level(bar - 1) : 0.0;
                    const auto next = end < form.endBar() ? form.level(end) : last;
                    if (end != partEnd || band < 2 || next < last - 0.1)
                    {
                        section.fill = {};   // nothing announces what is quieter, and a part is not cut up by fills
                        section.fillEvery = -1;
                    }
                    else
                    {
                        section.fillEvery = section.bars == part.bars ? part.fillEvery : 0;
                        if (steps == 16 && next - form.level(part.firstBar) >= 0.25)
                        {
                            const auto build = grooves::buildUp(steps, groove->swing);
                            added.push_back(build);
                            section.fill = build.name;
                            section.fillEvery = 0;
                        }
                    }
                    // A crash where the song does not get quieter: on a new part, and where the drums open up within one.
                    section.crash = bar > form.firstBar && (bar == part.firstBar ? band >= 3 && now >= before - 0.02
                                                                                 : band >= 4 && band > bandOf(bar - 1) && end - bar >= 2);
                    shaped.push_back(section);
                }
                bar = end;
            }
        }
        for (const auto& pattern : added)
            addPattern(pattern);
        result.sections = shaped;
    }

    return result;
}

/** What the drums are made from: when this changes, a linked drum track is made anew. */
juce::String drumSource(const ArrangementState& state, const juce::String& genre, int variant)
{
    juce::String text;
    text << genre << '|' << variant << '|' << grooves::stepsPerBar(state) << '|' << juce::String(TimeGrid::of(state).samplesPerBar(), 3) << '|';
    for (const auto& part : state.chordSections)
        text << part.name << ':' << part.firstBar << ':' << part.bars << ':' << juce::String(part.level, 3) << ':' << juce::String(part.levelEnd, 3) << ';';
    const auto form = songForm(state);
    text << '|' << form.firstBar << ':' << static_cast<int>(form.bars.size()) << '|';
    for (const auto energy : form.bars)
        text << static_cast<int>(energy);
    return juce::String::toHexString(text.hashCode64());
}

void writeDrums(ArrangementState& state, int index, const grooves::AutoResult& result, int variant)
{
    auto& track = state.tracks[static_cast<size_t>(index)];
    track.clips.clear();
    for (const auto& pattern : result.patterns)
        grooves::ensurePattern(track, pattern);
    track.drumSections = result.sections;
    for (const auto& section : result.sections)
        grooves::apply(state, index, section);
    auto& written = state.tracks[static_cast<size_t>(index)];
    written.drumFollow = DrumFollow { result.genre, variant, true, drumSignature(written, state.sampleRate), drumSource(state, result.genre, variant) };
}
} // namespace

juce::String drumSignature(const Track& track, double sampleRate)
{
    // Seconds instead of samples: survives a new sample rate.
    juce::String text;
    const auto seconds = [&](juce::int64 samples) { return juce::String(static_cast<double>(samples) / std::max(1.0, sampleRate), 3); };
    for (const auto& section : track.drumSections)
        text << section.name << ':' << section.firstBar << ':' << section.bars << ':' << section.groove << ':' << section.fill << ':'
             << section.fillEvery << ':' << (section.crash ? 1 : 0) << ';';
    text << '|';
    for (const auto& clip : track.clips)
        text << seconds(clip.start) << ':' << seconds(clip.length) << ':' << clip.pattern << ';';
    return juce::String::toHexString(text.hashCode64()) + "/" + juce::String(track.clips.size());
}

juce::Uuid addDrums(ArrangementState& state, const juce::String& genre, const juce::Uuid& replace, int variant)
{
    const auto result = drumsFor(state, genre, variant);
    if (result.sections.empty())
        return {};
    // An existing drum track is played anew (its mix and kit stay), else a track is added.
    auto index = replace.isNull() ? -1 : state.trackIndex(replace);
    if (index >= 0 && ! state.tracks[static_cast<size_t>(index)].drums)
        index = -1;
    if (index < 0)
    {
        auto track = edit::makeDrumTrack(state, text("Drums (") + result.genre + ")");
        track.humanise = true;
        track.mixer->volumeDb = rockDrumVolumeDb;
        index = edit::addTrack(state, std::move(track));
    }
    writeDrums(state, index, result, variant);
    return state.tracks[static_cast<size_t>(index)].id;
}

juce::StringArray riffNames()
{
    return { text("Klassisch – gedämpfte Achtel, Akzente 3 + 3 + 2"), text("Galopp – Achtel und zwei Sechzehntel"),
             text("Synkopen und Stopps – kurze Akkordschläge, Pausen"), text("Mit der Kick – Akzente, wo die Bassdrum schlägt"),
             text("Halten und Chug – stehender Akkord, gedämpfte Antwort") };
}

juce::String layerName(AccompanimentStyle::Layer layer)
{
    switch (layer)
    {
        case AccompanimentStyle::Layer::pad: return "Pad";
        case AccompanimentStyle::Layer::bass: return "Bass";
        case AccompanimentStyle::Layer::shimmer: return "Shimmer";
        case AccompanimentStyle::Layer::guitar: return text("Rhythmusgitarre");
        case AccompanimentStyle::Layer::rockBass: return text("E-Bass");
        case AccompanimentStyle::Layer::organ: return text("Orgel");
    }
    return "Pad";
}

std::vector<Clip> makeClips(const ArrangementState& state, const AccompanimentStyle& style)
{
    const auto grid = TimeGrid::of(state);
    const auto quartersPerBar = grid.samplesPerBar() / grid.samplesPerQuarter();
    const auto form = songForm(state);
    std::vector<Clip> clips;
    std::vector<ChordSymbol> run;
    const auto flush = [&]
    {
        if (run.empty())
            return;
        const auto from = run.front().bar, to = run.back().end();
        const auto start = static_cast<juce::int64>(std::llround(from * grid.samplesPerBar()));
        const auto end = static_cast<juce::int64>(std::llround(to * grid.samplesPerBar()));
        clips.push_back(edit::makeMidiClip(layerName(style.layer), start, end - start, generate(run, style, quartersPerBar, from, &form)));
        run.clear();
    };
    for (const auto& chord : state.chords)
    {
        if (! parse(chord.name))
        {
            flush(); // N.C. and unknown names are rests
            continue;
        }
        if (! run.empty() && chord.bar > run.back().end() + 1.0e-6)
            flush();
        run.push_back(chord);
    }
    flush();
    return clips;
}

juce::String signature(const Track& track, double sampleRate)
{
    // Seconds instead of samples: survives a new sample rate (musical positions are kept).
    juce::String text;
    const auto seconds = [&](double samples) { return juce::String(samples / std::max(1.0, sampleRate), 3); };
    for (const auto& clip : track.clips)
    {
        text << seconds(static_cast<double>(clip.start)) << ':' << seconds(static_cast<double>(clip.length)) << ':'
             << seconds(clip.offset) << ':' << clip.gainDb << ':' << clip.name << '[';
        if (clip.notes != nullptr)
            for (const auto& note : *clip.notes)
                text << juce::String(note.start, 4) << ',' << juce::String(note.length, 4) << ',' << note.pitch << ',' << note.velocity << ';';
        text << ']';
    }
    return juce::String::toHexString(text.hashCode64()) + "/" + juce::String(track.clips.size());
}

void regenerate(ArrangementState& state, Track& track)
{
    if (! track.accompaniment)
        return;
    auto clips = makeClips(state, track.accompaniment->style);
    for (size_t index = 0; index < clips.size() && index < track.clips.size(); ++index)
        clips[index].id = track.clips[index].id; // open piano rolls keep their clip
    if (clips.size() == track.clips.size()
        && std::equal(clips.begin(), clips.end(), track.clips.begin(), [](const Clip& a, const Clip& b)
           { return a.id == b.id && a.start == b.start && a.length == b.length && a.offset == b.offset && a.name == b.name && *a.notes == *b.notes; }))
        clips = track.clips; // unchanged: keep the shared note lists
    track.clips = std::move(clips);
    track.accompaniment->linked = true;
    track.accompaniment->signature = signature(track, state.sampleRate);
}

void update(ArrangementState& state)
{
    // The drums first: the rock bass plays with their kick drum.
    for (size_t index = 0; index < state.tracks.size(); ++index)
    {
        auto& track = state.tracks[index];
        if (! track.drums || ! track.drumFollow || ! track.drumFollow->linked)
            continue;
        if (drumSignature(track, state.sampleRate) != track.drumFollow->signature)
        {
            track.drumFollow->linked = false; // edited by hand: the drums are the user's now
            continue;
        }
        const auto genre = track.drumFollow->genre;
        const auto variant = track.drumFollow->variant;
        if (drumSource(state, genre, variant) == track.drumFollow->source)
            continue;
        if (const auto result = drumsFor(state, genre, variant); ! result.sections.empty())
            writeDrums(state, static_cast<int>(index), result, variant);
    }
    for (auto& track : state.tracks)
    {
        if (! track.accompaniment || ! track.accompaniment->linked)
            continue;
        if (signature(track, state.sampleRate) != track.accompaniment->signature)
            track.accompaniment->linked = false; // edited by hand: the notes are the user's now
        else
            regenerate(state, track);
    }
}

namespace
{
/** The synth layers of an accompaniment and, if wanted, their "Atmo-Hall" return. */
struct LayersAdded
{
    juce::Uuid newReturn;
    int spaceSlot = -1;
};

LayersAdded addSynthLayers(ArrangementState& state, const LayersRequest& request, std::vector<juce::Uuid>& ids)
{
    LayersAdded added;
    if (request.layers.empty())
        return added;
    if (request.space)
    {
        // One shared "Atmo-Hall" return; a later accompaniment uses it again.
        for (const auto& track : state.tracks)
            if (track.isReturn() && track.name.contains("Atmo"))
                added.spaceSlot = track.returnSlot;
        if (added.spaceSlot < 0)
        {
            if (auto track = edit::makeReturnTrack(state))
            {
                track->name = "Atmo-Hall";
                added.spaceSlot = track->returnSlot;
                added.newReturn = track->id;
                edit::addTrack(state, std::move(*track));
            }
            else
                added.spaceSlot = 0; // all four returns exist: Hall A
        }
    }
    for (const auto& style : request.layers)
    {
        auto track = edit::makeMidiTrack(state, layerName(style.layer) + text(" (Akkorde)"));
        const auto preset = style.layer == AccompanimentStyle::Layer::bass ? Synth::Preset::sub
                          : style.layer == AccompanimentStyle::Layer::shimmer ? Synth::Preset::glass
                          : request.swell ? Synth::Preset::swell : Synth::Preset::atmo;
        track.instrument->settings = synthInstrumentSettings(preset);
        track.mixer->volumeDb = style.layer == AccompanimentStyle::Layer::pad ? -3.0f : style.layer == AccompanimentStyle::Layer::bass ? -4.0f : -9.0f;
        if (added.spaceSlot >= 0)
            track.mixer->sendGain[static_cast<size_t>(added.spaceSlot)] = style.layer == AccompanimentStyle::Layer::bass ? 0.1f
                                                                         : style.layer == AccompanimentStyle::Layer::shimmer ? 0.8f : 0.55f;
        track.accompaniment = Accompaniment { style, true, {} };
        regenerate(state, track);
        ids.push_back(track.id);
        edit::addTrack(state, std::move(track));
    }
    return added;
}

/** The tracks of the rock band; the two guitars are returned for their amps. */
struct BandAdded
{
    juce::Uuid left, right;
};

BandAdded addBand(ArrangementState& state, const BandRequest& request, std::vector<juce::Uuid>& ids)
{
    BandAdded added;
    const auto add = [&](AccompanimentStyle::Layer layer, int take, const juce::String& name, const juce::ValueTree& instrument, float volumeDb, float pan)
    {
        auto track = edit::makeMidiTrack(state, name);
        track.instrument->settings = instrument;
        track.mixer->volumeDb = volumeDb;
        track.mixer->pan = pan;
        AccompanimentStyle style;
        style.layer = layer;
        style.rhythm = juce::jlimit(0, 2, request.rhythm);
        style.riff = request.riff;
        style.take = take;
        track.accompaniment = Accompaniment { style, true, {} };
        regenerate(state, track);
        const auto id = track.id;
        ids.push_back(id);
        edit::addTrack(state, std::move(track));
        return id;
    };
    // The drums first: the bass plays with their kick drum.
    if (request.drums)
        if (const auto id = addDrums(state, request.drumGenre.isNotEmpty() ? request.drumGenre : juce::String("Rock"), request.drumTrack, request.drumVariant);
            id != juce::Uuid() && id != request.drumTrack)
            ids.push_back(id);
    if (request.bass)
        add(AccompanimentStyle::Layer::rockBass, 0, layerName(AccompanimentStyle::Layer::rockBass) + text(" (Akkorde)"),
            GuitarSampler::settingsFor(GuitarSampler::bassBankId()), rockBassVolumeDb, 0.0f);
    if (request.guitars)
    {
        // Two takes, not one copied: only different playing left and right sounds wide.
        const auto name = layerName(AccompanimentStyle::Layer::guitar);
        added.left = add(AccompanimentStyle::Layer::guitar, 0, name + text(" L (Akkorde)"), GuitarSampler::settingsFor(GuitarSampler::guitarBankId(), 0), rockGuitarVolumeDb, -1.0f);
        added.right = add(AccompanimentStyle::Layer::guitar, 1, name + text(" R (Akkorde)"), GuitarSampler::settingsFor(GuitarSampler::guitarBankId(), 1), rockGuitarVolumeDb, 1.0f);
    }
    if (request.organ)
        add(AccompanimentStyle::Layer::organ, 0, layerName(AccompanimentStyle::Layer::organ) + text(" (Akkorde)"),
            Organ::settingsFor(request.organPreset.isNotEmpty() ? request.organPreset : Organ::rockPresetId()), rockOrganVolumeDb, 0.0f);
    return added;
}
} // namespace

JamResult buildJam(ArrangementState& state, const JamRequest& request)
{
    JamResult result;
    if (request.bpm > 0.0)
        state.bpm = juce::jlimit(20.0, 300.0, request.bpm);
    if (! request.chordSections.empty())
    {
        // A new song: the progression replaces what the lead sheet held.
        state.chords.clear();
        state.chordSections = request.chordSections;
        for (const auto& section : request.chordSections)
            harmony::apply(state, section);
    }
    if (request.band)
    {
        const auto band = addBand(state, request.rock, result.tracks);
        result.guitarLeft = band.left;
        result.guitarRight = band.right;
    }
    const auto layers = addSynthLayers(state, request.layers, result.tracks);
    result.newReturn = layers.newReturn;
    result.spaceSlot = layers.spaceSlot;
    return result;
}
} // namespace daw::accompaniment
