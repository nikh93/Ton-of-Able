#include <set>
#include <juce_core/juce_core.h>

#include "daw/Accompaniment.h"
#include "daw/DawText.h"
#include "daw/DrumStyles.h"
#include "daw/GuitarSampler.h"
#include "daw/Harmony.h"
#include "daw/Organ.h"

namespace
{
using namespace daw;

// The rock mode of the accompaniment: the sampled DI guitar and bass, the
// rhythm guitar and bass lines written from the chords, the song form they
// share with the drums, and drum patterns played humanised.
class RockAccompanimentTests final : public juce::UnitTest
{
public:
    RockAccompanimentTests() : juce::UnitTest("Rock accompaniment", "DAW") {}

    static std::vector<float> render(GuitarSampler& sampler, const std::vector<DrumEvent>& events, int length)
    {
        std::vector<float> left(static_cast<size_t>(length)), right(static_cast<size_t>(length));
        sampler.render(events.data(), static_cast<int>(events.size()), left.data(), right.data(), length);
        return left;
    }

    static double rms(const std::vector<float>& data, int from, int to)
    {
        double sum = 0.0;
        for (int index = from; index < to; ++index)
            sum += static_cast<double>(data[static_cast<size_t>(index)]) * data[static_cast<size_t>(index)];
        return std::sqrt(sum / std::max(1, to - from));
    }

    static float peak(const std::vector<float>& data)
    {
        float value = 0.0f;
        for (const auto sample : data)
            value = std::max(value, std::abs(sample));
        return value;
    }

    static double similarity(const std::vector<float>& a, const std::vector<float>& b)
    {
        double dot = 0.0, first = 0.0, second = 0.0;
        for (size_t index = 0; index < a.size(); ++index)
        {
            dot += static_cast<double>(a[index]) * b[index];
            first += static_cast<double>(a[index]) * a[index];
            second += static_cast<double>(b[index]) * b[index];
        }
        return dot / std::sqrt(first * second + 1.0e-20);
    }

    static AccompanimentStyle guitarStyle(int rhythm = 1, int take = 0)
    {
        AccompanimentStyle style;
        style.layer = AccompanimentStyle::Layer::guitar;
        style.rhythm = rhythm;
        style.take = take;
        return style;
    }

    /** The strokes of a guitar part: notes that start within 30 thousandths of a quarter belong together. */
    static std::vector<MidiNotes> strokes(const MidiNotes& notes)
    {
        std::vector<MidiNotes> result;
        for (const auto& note : notes)
        {
            if (result.empty() || note.start - result.back().front().start > 0.1)
                result.emplace_back();
            result.back().push_back(note);
        }
        return result;
    }

    void runTest() override
    {
        const auto banks = juce::File(JAMFOUNDRY_RESOURCES_DIR).getChildFile("guitars");

        beginTest("Sample banks ship with their licence");
        expect(banks.getChildFile("FSBS-Direct/LICENSE.txt").existsAsFile());
        expect(banks.getChildFile("Picked-Bass-YR/LICENSE.txt").existsAsFile());

        for (const auto& info : GuitarSampler::bundledBanks())
        {
            beginTest(juce::String("Bank plays: ") + info.name);
            juce::String error;
            auto sampler = GuitarSampler::load(banks, GuitarSampler::settingsFor(info.id), error);
            expect(sampler != nullptr, error);
            if (sampler == nullptr)
                continue;
            sampler->prepare(48000.0, 512);
            const auto isBass = juce::String(info.id) == GuitarSampler::bassBankId();
            const auto note = isBass ? 33 : 45;

            // Every note of the playing range sounds, in tune with its name.
            for (int pitch = isBass ? 28 : 40; pitch <= (isBass ? 51 : 76); ++pitch)
            {
                const auto audio = render(*sampler, { { 0, static_cast<juce::uint8>(pitch), 110 } }, 9600);
                expectGreaterThan(peak(audio), 0.01f, "silent note " + juce::String(pitch));
                render(*sampler, { { 0, allNotesOffNote, 0 } }, 4800);
            }
            {
                // Pitch: the autocorrelation of A (110 Hz on the guitar, 55 Hz on the bass) peaks at its period.
                const auto audio = render(*sampler, { { 0, static_cast<juce::uint8>(note), 110 } }, 24000);
                const auto period = 48000.0 / (isBass ? 55.0 : 110.0);
                int best = 0;
                double bestValue = -1.0;
                for (int lag = static_cast<int>(period * 0.7); lag < static_cast<int>(period * 1.4); ++lag)
                {
                    double sum = 0.0;
                    for (int index = 4800; index < 19200; ++index)
                        sum += static_cast<double>(audio[static_cast<size_t>(index)]) * audio[static_cast<size_t>(index + lag)];
                    if (sum > bestValue)
                    {
                        bestValue = sum;
                        best = lag;
                    }
                }
                expectWithinAbsoluteError(static_cast<double>(best), period, period * 0.02);
                render(*sampler, { { 0, allNotesOffNote, 0 } }, 4800);
            }

            {
                // After the last note the sampler is exactly silent: numbers too small to hear
                // (subnormals) would make an amp model behind it cost several times as much.
                render(*sampler, { { 0, static_cast<juce::uint8>(note), 110 } }, 9600);
                render(*sampler, { { 0, allNotesOffNote, 0 } }, 96000);
                const auto rest = render(*sampler, {}, 4800);
                expect(std::all_of(rest.begin(), rest.end(), [](float value) { return value == 0.0f; }), "the sampler does not fall silent");
            }

            // An open note rings, a palm-muted one is gone after a quarter of a second.
            const auto open = render(*sampler, { { 0, static_cast<juce::uint8>(note), 110 } }, 24000);
            render(*sampler, { { 0, allNotesOffNote, 0 } }, 4800);
            const auto muted = render(*sampler, { { 0, static_cast<juce::uint8>(note), 45 } }, 24000);
            expectGreaterThan(rms(open, 12000, 14400), rms(open, 0, 2400) * 0.15, "open note dies");
            expectLessThan(rms(muted, 12000, 14400), rms(muted, 0, 2400) * 0.02, "palm mute rings");
            expectGreaterThan(rms(muted, 0, 2400), rms(open, 0, 2400) * 0.2, "palm mute has no attack");

            // A note-off damps the string.
            render(*sampler, { { 0, static_cast<juce::uint8>(note), 110 } }, 4800);
            const auto released = render(*sampler, { { 0, static_cast<juce::uint8>(note), 0 } }, 9600);
            expectLessThan(rms(released, 7200, 9600), 1.0e-4, "note-off");

            // The same note twice in a row is never the same sample.
            {
                std::vector<std::vector<float>> hits;
                for (int repeat = 0; repeat < 6; ++repeat)
                {
                    hits.push_back(render(*sampler, { { 0, static_cast<juce::uint8>(note), 110 } }, 4800));
                    render(*sampler, { { 0, allNotesOffNote, 0 } }, 4800);
                }
                for (size_t index = 1; index < hits.size(); ++index)
                    expectLessThan(similarity(hits[index - 1], hits[index]), 0.98, "round robin");
            }

            // A full stroke leaves headroom; the guitar arrives at the level amp models expect.
            {
                const auto root = isBass ? 28 : 40;
                const auto chord = isBass ? std::vector<DrumEvent> { { 0, static_cast<juce::uint8>(root), 127 } }
                                          : std::vector<DrumEvent> { { 0, static_cast<juce::uint8>(root), 127 }, { 200, static_cast<juce::uint8>(root + 7), 122 },
                                                                     { 400, static_cast<juce::uint8>(root + 12), 118 } };
                const auto audio = render(*sampler, chord, 24000);
                logMessage(juce::String(info.name) + ": full stroke peak " + juce::String(juce::Decibels::gainToDecibels(peak(audio)), 1) + " dBFS");
                expectLessThan(peak(audio), isBass ? 0.9f : 0.35f);
                expectGreaterThan(peak(audio), isBass ? 0.1f : 0.04f);
                render(*sampler, { { 0, allNotesOffNote, 0 } }, 4800);
            }

            // Two takes of the same part are different performances.
            auto second = GuitarSampler::load(banks, GuitarSampler::settingsFor(info.id, 1), error);
            expect(second != nullptr, error);
            if (second != nullptr && ! isBass)
            {
                second->prepare(48000.0, 512);
                auto first = GuitarSampler::load(banks, GuitarSampler::settingsFor(info.id, 0), error);
                first->prepare(48000.0, 512);
                double total = 0.0;
                for (int repeat = 0; repeat < 8; ++repeat)
                {
                    total += similarity(render(*first, { { 0, 45, 110 } }, 4800), render(*second, { { 0, 45, 110 } }, 4800));
                    render(*first, { { 0, allNotesOffNote, 0 } }, 4800);
                    render(*second, { { 0, allNotesOffNote, 0 } }, 4800);
                }
                expectLessThan(total / 8.0, 0.9, "takes");
            }

            // Export copies and other sample rates.
            auto copy = std::static_pointer_cast<GuitarSampler>(sampler->createOfflineCopy());
            copy->prepare(44100.0, 256);
            expectGreaterThan(peak(render(*copy, { { 0, static_cast<juce::uint8>(note), 110 } }, 4410)), 0.01f);
        }

        beginTest("Instrument settings");
        expectEquals(GuitarSampler::settingsFor(GuitarSampler::guitarBankId(), 1)["type"].toString(), juce::String("guitar"));
        expect(GuitarSampler::findBank(GuitarSampler::bassBankId()) != nullptr);
        {
            juce::String error;
            expect(GuitarSampler::load(banks, GuitarSampler::settingsFor("nothing"), error) == nullptr);
            expect(error.isNotEmpty());
        }

        beginTest("Verse: palm-muted eighths with open accents (3 + 3 + 2)");
        {
            const auto notes = accompaniment::generate({ { 0.0, 1.0, "Am" } }, guitarStyle(), 4.0);
            const auto played = strokes(notes);
            expectEquals(static_cast<int>(played.size()), 8);
            for (size_t step = 0; step < played.size() && played.size() == 8; ++step)
            {
                const auto accent = step == 0 || step == 3 || step == 6;
                const auto& stroke = played[step];
                expectEquals(static_cast<int>(stroke.size()), accent ? 3 : 2);
                expectWithinAbsoluteError(stroke.front().start, static_cast<double>(step) * 0.5, 0.02);
                // A power chord on the low strings: A2, E3 (and A3).
                expectEquals(stroke[0].pitch, 45);
                expectEquals(stroke[1].pitch, 52);
                if (accent)
                    expectEquals(stroke[2].pitch, 57);
                for (size_t string = 0; string < stroke.size(); ++string)
                {
                    expect((stroke[string].velocity < GuitarSampler::palmMuteBelow) != accent, "articulation of step " + juce::String(static_cast<int>(step)));
                    if (string > 0)
                        expectGreaterThan(stroke[string].start, stroke[string - 1].start); // the pick crosses the strings
                }
            }
            // No note sounds into the next note of its pitch, and the chord is let go at its end.
            for (size_t index = 0; index < notes.size(); ++index)
            {
                expectGreaterOrEqual(notes[index].start, 0.0);
                expectLessOrEqual(notes[index].end(), 4.0);
                for (size_t later = index + 1; later < notes.size(); ++later)
                    if (notes[later].pitch == notes[index].pitch)
                    {
                        expectLessOrEqual(notes[index].end(), notes[later].start + 1.0e-9);
                        break;
                    }
            }
            // Open accents stop before the palm mute that follows them.
            expectLessThan(played[0][2].end(), played[1][0].start);
        }

        beginTest("Chorus: open strumming, upstrokes on the high strings");
        {
            const auto played = strokes(accompaniment::generate({ { 0.0, 1.0, "E" } }, guitarStyle(2), 4.0));
            expectEquals(static_cast<int>(played.size()), 6); // d . d u . u d u
            const double times[] { 0.0, 1.0, 1.5, 2.5, 3.0, 3.5 };
            const bool up[] { false, false, true, true, false, true };
            for (size_t index = 0; index < played.size() && played.size() == 6; ++index)
            {
                const auto& stroke = played[index];
                expectWithinAbsoluteError(stroke.front().start, times[index], 0.02);
                expectEquals(static_cast<int>(stroke.size()), up[index] ? 2 : 3);
                expectEquals(stroke.front().pitch, up[index] ? 52 : 40); // E2 power chord; the upstroke starts on the octave
                for (const auto& note : stroke)
                    expectGreaterOrEqual(note.velocity, GuitarSampler::palmMuteBelow);
                if (up[index])
                    expectLessThan(stroke.front().velocity, played[0].front().velocity);
            }
            // The root rings through the upstrokes until the next downstroke.
            expectWithinAbsoluteError(played[1][0].end(), played[4][0].start, 0.02);
        }

        beginTest("Chords: quality, changes within the bar, rests, other time signatures");
        {
            // Minor and major share the power chord; a diminished chord keeps its fifth.
            expectEquals(strokes(accompaniment::generate({ { 0.0, 1.0, "Hdim" } }, guitarStyle(), 4.0))[0][1].pitch, 47 + 6);
            expectEquals(strokes(accompaniment::generate({ { 0.0, 1.0, "F#m7" } }, guitarStyle(), 4.0))[0][0].pitch, 42);
            // Two chords in a bar: each starts with an open accent, no accent right before the change.
            const auto played = strokes(accompaniment::generate({ { 0.0, 0.5, "C" }, { 0.5, 0.5, "G" } }, guitarStyle(), 4.0));
            expectEquals(static_cast<int>(played.size()), 8);
            if (played.size() == 8)
            {
                expectEquals(played[0][0].pitch, 48);
                expectEquals(played[4][0].pitch, 43);
                expectEquals(static_cast<int>(played[4].size()), 3);
                expectEquals(static_cast<int>(played[3].size()), 2);
                expectLessThan(played[3][0].velocity, GuitarSampler::palmMuteBelow);
                // The left hand lets go before the new chord.
                for (const auto& note : played[3])
                    expectLessThan(note.end(), played[4][0].start);
            }
            // N.C. is a rest.
            const auto rest = accompaniment::generate({ { 0.0, 1.0, "N.C." }, { 1.0, 1.0, "D" } }, guitarStyle(), 4.0);
            expect(! rest.empty());
            for (const auto& note : rest)
                expectGreaterOrEqual(note.start, 4.0 - 0.02);
            // 3/4 and 6/8: six eighths, accents on one and four.
            for (const auto quarters : { 3.0 })
            {
                const auto waltz = strokes(accompaniment::generate({ { 0.0, 1.0, "Am" } }, guitarStyle(), quarters));
                expectEquals(static_cast<int>(waltz.size()), 6);
                if (waltz.size() == 6)
                    for (size_t step = 0; step < 6; ++step)
                        expectEquals(static_cast<int>(waltz[step].size()), step % 3 == 0 ? 3 : 2);
            }
        }

        beginTest("Two takes: the same part, played differently; the same take is repeatable");
        {
            const std::vector<ChordSymbol> chords { { 0.0, 1.0, "Am" }, { 1.0, 1.0, "F" }, { 2.0, 1.0, "C" }, { 3.0, 1.0, "G" } };
            const auto left = accompaniment::generate(chords, guitarStyle(1, 0), 4.0);
            const auto right = accompaniment::generate(chords, guitarStyle(1, 1), 4.0);
            expect(left == accompaniment::generate(chords, guitarStyle(1, 0), 4.0));
            expectEquals(left.size(), right.size());
            int sameTime = 0, sameVelocity = 0;
            double furthest = 0.0;
            for (size_t index = 0; index < left.size() && index < right.size(); ++index)
            {
                expectEquals(left[index].pitch, right[index].pitch);
                sameTime += std::abs(left[index].start - right[index].start) < 1.0e-6 ? 1 : 0;
                sameVelocity += left[index].velocity == right[index].velocity ? 1 : 0;
                furthest = std::max(furthest, std::abs(left[index].start - right[index].start));
            }
            expectLessThan(sameTime, static_cast<int>(left.size()) / 4);
            expectLessThan(sameVelocity, static_cast<int>(left.size()) * 3 / 4);
            expectLessThan(furthest, 0.03); // tight: a few milliseconds apart
            expectGreaterThan(furthest, 0.004);
        }

        beginTest("Riffs: two bars that answer each other, sixteenths, stabs and stops");
        {
            expectEquals(accompaniment::riffNames().size(), 5);
            ArrangementState state;
            for (int bar = 0; bar < 8; ++bar)
                edit::setChord(state, bar, 1.0, "E5");
            const auto form = accompaniment::songForm(state); // verse, verse (the eighth bar ends the song)
            const auto barOf = [](const MidiNotes& notes, int bar)
            {
                MidiNotes result;
                for (auto note : notes)
                    if (note.start >= bar * 4.0 - 0.03 && note.start < bar * 4.0 + 3.97)
                    {
                        note.start -= bar * 4.0;
                        result.push_back(note);
                    }
                return result;
            };
            const auto onsets = [&](const MidiNotes& bar)
            {
                juce::String text;
                for (const auto& stroke : strokes(bar))
                    text << static_cast<int>(std::llround(stroke.front().start * 4.0)) << (stroke.front().velocity < GuitarSampler::palmMuteBelow ? "m " : "o ");
                return text.trimEnd();
            };
            std::set<juce::String> different;
            for (int riff = 0; riff < 5; ++riff)
            {
                auto style = guitarStyle();
                style.riff = riff;
                const auto notes = accompaniment::generate(state.chords, style, 4.0, 0.0, &form);
                different.insert(onsets(barOf(notes, 0)));
                expectEquals(onsets(barOf(notes, 4)), onsets(barOf(notes, 0)), "riff " + juce::String(riff) + " repeats");
                expect(onsets(barOf(notes, 3)) != onsets(barOf(notes, 0)), "riff " + juce::String(riff) + " varies the fourth bar");
                for (size_t index = 0; index < notes.size(); ++index)
                    for (size_t later = index + 1; later < notes.size(); ++later)
                        if (notes[later].pitch == notes[index].pitch)
                        {
                            expectLessOrEqual(notes[index].end(), notes[later].start + 1.0e-9, "riff " + juce::String(riff) + ": a string sounds once");
                            break;
                        }
            }
            expectEquals(static_cast<int>(different.size()), 5);

            auto gallop = guitarStyle();
            gallop.riff = 1;
            expectEquals(onsets(barOf(accompaniment::generate(state.chords, gallop, 4.0, 0.0, &form), 0)),
                         juce::String("0o 2m 3m 4m 6m 7m 8o 10m 11m 12m 14m 15m"));
            auto stops = guitarStyle();
            stops.riff = 2;
            const auto stabs = accompaniment::generate(state.chords, stops, 4.0, 0.0, &form);
            expectEquals(onsets(barOf(stabs, 0)), juce::String("0o 3o 6o 8m 10m 12m 14m"));
            for (const auto& note : barOf(stabs, 0))
                if (note.start < 1.9)
                    expectLessThan(note.length, 0.4); // choked
            // The phrase ends with a stop: silence from the third beat to the last accents.
            for (const auto& note : barOf(stabs, 3))
                expect(note.start > 2.9 || note.end() < 2.05);
            // The answering bar of a riff differs where it is written differently.
            auto held = guitarStyle();
            held.riff = 4;
            const auto answer = accompaniment::generate(state.chords, held, 4.0, 0.0, &form);
            expect(onsets(barOf(answer, 1)) != onsets(barOf(answer, 0)));
            // Other time signatures keep the eighth-note patterns.
            for (const auto& stroke : strokes(accompaniment::generate({ { 0.0, 1.0, "E5" } }, gallop, 3.0)))
                expectWithinAbsoluteError(stroke.front().start * 2.0, std::round(stroke.front().start * 2.0), 0.05);
        }

        beginTest("Bass: with the kick drum, the slash bass, phrase endings");
        {
            AccompanimentStyle bass;
            bass.layer = AccompanimentStyle::Layer::rockBass;
            const auto steps = [](const MidiNotes& notes, int bar)
            {
                juce::String text;
                for (const auto& note : notes)
                    if (note.start >= bar * 4.0 - 0.03 && note.start < bar * 4.0 + 3.97)
                        text << static_cast<int>(std::llround((note.start - bar * 4.0) * 4.0)) << ' ';
                return text.trimEnd();
            };
            // No drums: the kick of a plain rock groove (1, 3, 3+), short lead-ins, nothing on the backbeat.
            const auto notes = accompaniment::generate({ { 0.0, 1.0, "Am" }, { 1.0, 1.0, "G/H" } }, bass, 4.0);
            expectEquals(steps(notes, 0), juce::String("0 6 8 10 14"));
            expectEquals(steps(notes, 1), juce::String("0 6 8 10 14"));
            for (const auto& note : notes)
            {
                expectEquals(note.pitch, note.start < 3.9 ? 33 : 35); // A1, then B1 under G/H
                expectGreaterOrEqual(note.velocity, GuitarSampler::palmMuteBelow); // never palm-muted
                const auto inBar = std::fmod(note.start + 0.03, 4.0);
                expect(! (inBar < 1.0 && note.end() - std::floor((note.start + 0.03) / 4.0) * 4.0 > 1.0), "the snare has the backbeat");
            }

            // A drum track: every kick is a bass note, in every part.
            ArrangementState state;
            for (int bar = 0; bar < 16; ++bar)
                edit::setChord(state, bar, 1.0, bar % 2 == 0 ? "E" : "A");
            state.chordSections = { { "Strophe", 0, 8, "E", {} }, { "Refrain", 8, 8, "A", {} } };
            auto drums = edit::makeDrumTrack(state, "Drums");
            DrumPattern pattern;
            pattern.steps = 16;
            for (int step : { 0, 3, 6, 10 })
                pattern.velocity[0][static_cast<size_t>(step)] = 110;
            pattern.velocity[1][4] = pattern.velocity[1][12] = 100;
            drums.patterns = { pattern };
            const auto barSamples = TimeGrid::of(state).samplesPerBar();
            drums.clips = { edit::makePatternClip(0, "Groove", 0, static_cast<juce::int64>(std::llround(barSamples * 16))) };
            edit::addTrack(state, std::move(drums));
            const auto form = accompaniment::songForm(state);
            expectEquals(form.drumSteps, 16);
            expect(form.kick(0) == 0x0449u && form.snare(5) == 0x1010u);
            const auto song = accompaniment::generate(state.chords, bass, 4.0, 0.0, &form);
            for (int bar = 0; bar < 15; ++bar)
                for (int step : { 0, 3, 6, 10 })
                    expect((" " + steps(song, bar) + " ").contains(" " + juce::String(step) + " "), "kick " + juce::String(step) + " of bar " + juce::String(bar));
            expectEquals(steps(song, 0), juce::String("0 3 6 10 14"));       // verse: the kicks and a lead-in
            expectEquals(steps(song, 8), juce::String("0 3 4 6 8 10 12"));   // chorus: and the beats
            // The fourth bar of a part ends with the fifth, the last bar is one long note.
            MidiNotes fourth, eleventh, last;
            for (const auto& note : song)
            {
                if (note.start >= 12.0 - 0.02 && note.start < 16.0 - 0.02) fourth.push_back(note);
                if (note.start >= 44.0 - 0.02 && note.start < 48.0 - 0.02) eleventh.push_back(note);
                if (note.start >= 60.0 - 0.02) last.push_back(note);
            }
            expect(! fourth.empty() && fourth.front().pitch == 33 && fourth.back().pitch == 33 + 7);
            expect(eleventh.size() > 2 && eleventh[eleventh.size() - 2].pitch == 33 + 7 && eleventh.back().pitch == 33 + 12);
            expectEquals(static_cast<int>(last.size()), 1);
            if (last.size() == 1)
                expectGreaterThan(last[0].length, 3.5);

            // Linked tracks follow the drums: another kick, another bass line (and a guitar that plays with the kick).
            auto bassTrack = edit::makeMidiTrack(state, "Bass");
            bassTrack.accompaniment = Accompaniment { bass, true, {} };
            accompaniment::regenerate(state, bassTrack);
            auto guitarStyleWithKick = guitarStyle();
            guitarStyleWithKick.riff = 3;
            auto guitarTrack = edit::makeMidiTrack(state, "Gitarre");
            guitarTrack.accompaniment = Accompaniment { guitarStyleWithKick, true, {} };
            accompaniment::regenerate(state, guitarTrack);
            const auto bassIndex = edit::addTrack(state, std::move(bassTrack));
            const auto guitarIndex = edit::addTrack(state, std::move(guitarTrack));
            const auto before = *state.tracks[static_cast<size_t>(bassIndex)].clips[0].notes;
            const auto guitarBefore = *state.tracks[static_cast<size_t>(guitarIndex)].clips[0].notes;
            expectEquals(steps(before, 0), juce::String("0 3 6 10 14"));
            {
                // The guitar's open accents of the first bar stand on the kicks.
                juce::String accents;
                for (const auto& stroke : strokes(guitarBefore))
                    if (stroke.front().start < 3.9 && stroke.front().velocity >= GuitarSampler::palmMuteBelow)
                        accents << static_cast<int>(std::llround(stroke.front().start * 4.0)) << ' ';
                expectEquals(accents.trimEnd(), juce::String("0 6 10"));
            }
            for (auto& track : state.tracks)
                if (track.drums)
                {
                    track.patterns[0].velocity[0][3] = 0;
                    track.patterns[0].velocity[0][8] = 110;
                }
            accompaniment::update(state);
            expect(state.tracks[static_cast<size_t>(bassIndex)].accompaniment->linked);
            expectEquals(steps(*state.tracks[static_cast<size_t>(bassIndex)].clips[0].notes, 0), juce::String("0 6 8 10 14"));
            expect(*state.tracks[static_cast<size_t>(guitarIndex)].clips[0].notes != guitarBefore);
        }

        beginTest("Organ: held chords in close position, the rotary speaker follows the song");
        {
            AccompanimentStyle organ;
            organ.layer = AccompanimentStyle::Layer::organ;
            expect(organ.isRock());
            const auto chordAt = [](const MidiNotes& notes, double quarter)
            {
                std::vector<int> pitches;
                for (const auto& note : notes)
                    if (note.start <= quarter && note.end() > quarter)
                        pitches.push_back(note.pitch);
                std::sort(pitches.begin(), pitches.end());
                return pitches;
            };
            // Without a form: every chord once, held to its end, the speaker slow.
            const auto plain = accompaniment::generate({ { 0.0, 2.0, "C" }, { 2.0, 1.0, "F" }, { 3.0, 1.0, "G7" }, { 5.0, 1.0, "E5" } }, organ, 4.0);
            expectEquals(static_cast<int>(plain.size()), 3 + 3 + 4 + 2);
            expect(chordAt(plain, 1.0) == std::vector<int> { 64, 67, 72 });   // E4 G4 C5: above the guitars' power chords
            expect(chordAt(plain, 7.0) == chordAt(plain, 1.0));               // held across the bar line
            expect(chordAt(plain, 9.0) == std::vector<int> { 65, 69, 72 });   // F4 A4 C5: the C stays, the others move a step
            expect(chordAt(plain, 13.0) == std::vector<int> { 65, 67, 71, 74 }); // F4 G4 B4 D5: the F stays
            expect(chordAt(plain, 16.5).empty());                             // the rest
            expectEquals(static_cast<int>(chordAt(plain, 21.0).size()), 2);   // a power chord has no third
            for (const auto& note : plain)
            {
                expectLessThan(note.velocity, accompaniment::organFullFromVelocity);
                expect(note.pitch >= 59 && note.pitch <= 83);
            }
            for (size_t index = 0; index < plain.size(); ++index)
                for (size_t later = index + 1; later < plain.size(); ++later)
                    if (plain[later].pitch == plain[index].pitch)
                    {
                        expectLessThan(plain[index].end(), plain[later].start); // the key is let go before it is struck again
                        break;
                    }

            // With a form: verse held and slow, chorus struck every bar with the octave on top and fast.
            ArrangementState state;
            for (int bar = 0; bar < 16; bar += 2)
                edit::setChord(state, bar, 2.0, bar % 4 == 0 ? "Am" : "F");
            state.chordSections = { { "Strophe", 0, 8, "Am", {} }, { "Refrain", 8, 8, "F", {} } };
            const auto form = accompaniment::songForm(state);
            const auto song = accompaniment::generate(state.chords, organ, 4.0, 0.0, &form);
            const auto startsIn = [&](double from, double to)
            {
                MidiNotes result;
                for (const auto& note : song)
                    if (note.start >= from - 1.0e-6 && note.start < to - 1.0e-6)
                        result.push_back(note);
                return result;
            };
            expectEquals(static_cast<int>(startsIn(0.0, 4.0).size()), 3);
            expect(startsIn(4.0, 8.0).empty());                               // the verse chord lasts two bars
            expectEquals(static_cast<int>(chordAt(song, 6.0).size()), 3);
            for (const auto& note : startsIn(0.0, 31.0))
                expectEquals(note.velocity, accompaniment::organSoftVelocity);    // the soft registration, the speaker slow
            // The last beat of the verse: struck again, and the speaker speeds up for the chorus ...
            const auto pickup = startsIn(31.0, 31.5);
            expectEquals(static_cast<int>(pickup.size()), 4);
            for (const auto& note : pickup)
            {
                expectEquals(note.velocity, accompaniment::organFastVelocity);
                expectLessThan(note.end(), 31.5);                             // the hand leaves the chord
            }
            // ... then the palm runs up the white keys into it: a glissando over the last eighth, to just below the top of the chorus chord.
            const auto run = startsIn(31.5, 32.0);
            expectEquals(static_cast<int>(run.size()), 7);
            for (size_t index = 0; index < run.size(); ++index)
            {
                const auto key = run[index].pitch % 12;
                expect(key == 0 || key == 2 || key == 4 || key == 5 || key == 7 || key == 9 || key == 11);
                expectEquals(run[index].velocity, accompaniment::organFastVelocity);
                expectLessThan(run[index].end(), 32.0);
                if (index > 0)
                {
                    expectGreaterThan(run[index].pitch, run[index - 1].pitch);
                    expectGreaterThan(run[index].start, run[index - 1].start);
                }
            }
            if (! run.empty() && ! chordAt(song, 33.0).empty())
            {
                expectLessThan(run.back().pitch, chordAt(song, 33.0).back());
                expectGreaterOrEqual(run.back().pitch, chordAt(song, 33.0).back() - 2);
            }
            for (int bar = 8; bar < 15; ++bar)
            {
                const auto struck = startsIn(bar * 4.0, bar * 4.0 + 1.0);
                expectEquals(static_cast<int>(struck.size()), 4, "chorus bar " + juce::String(bar));
                if (struck.size() == 4)
                    expectEquals(struck.back().pitch - struck.front().pitch, 12);
                for (const auto& note : struck)
                    expectEquals(note.velocity, accompaniment::organFastVelocity);
            }
            expectEquals(static_cast<int>(startsIn(47.0, 48.0).size()), 4);   // the fourth bar of the chorus: the last beat again, no glissando within it
            expectEquals(static_cast<int>(startsIn(36.0, 40.0).size()), 4 + 4); // every second bar the held chord is pushed on the "and" of two
            expectEquals(static_cast<int>(startsIn(37.5, 38.0).size()), 4);
            const auto ending = startsIn(60.0, 64.0);
            expectEquals(static_cast<int>(ending.size()), 4);
            for (const auto& note : ending)
                expectGreaterThan(note.length, 3.5);
            // As in a verse throughout: nothing fast but the final chord.
            organ.rhythm = 0;
            for (const auto& note : accompaniment::generate(state.chords, organ, 4.0, 0.0, &form))
                expect(note.velocity == accompaniment::organSoftVelocity || note.start >= 60.0 - 1.0e-6);

            // The song builds: a verse after the chorus keeps the full registration, the speaker slow again.
            organ.rhythm = 1;
            ArrangementState longer;
            for (int bar = 0; bar < 24; bar += 2)
                edit::setChord(longer, bar, 2.0, bar % 4 == 0 ? "Am" : "F");
            longer.chordSections = { { "Strophe", 0, 8, "Am", {} }, { "Refrain", 8, 8, "F", {} }, { "Strophe", 16, 8, "Am", {} } };
            const auto longerForm = accompaniment::songForm(longer);
            int built = 0;
            for (const auto& note : accompaniment::generate(longer.chords, organ, 4.0, 0.0, &longerForm))
                if (note.start >= 64.0 - 1.0e-6 && note.start < 80.0)
                {
                    expectEquals(note.velocity, accompaniment::organSlowVelocity);
                    expect(note.velocity >= accompaniment::organFullFromVelocity && note.velocity < accompaniment::organFastFromVelocity);
                    ++built;
                }
                else if (note.start < 28.0)
                    expectEquals(note.velocity, accompaniment::organSoftVelocity);
            expectGreaterThan(built, 5);
            // ... and is played in stabs: short chords with the octave on top in the 3-3-2 of rock, nothing held.
            const auto later = accompaniment::generate(longer.chords, organ, 4.0, 0.0, &longerForm);
            for (const auto& note : later)
                if (note.start >= 64.0 - 1.0e-6 && note.start < 80.0)
                    expectLessThan(note.length, 0.5);
            std::vector<double> stabs;
            for (const auto& note : later)
                if (note.start >= 64.0 - 1.0e-6 && note.start < 72.0 && (stabs.empty() || note.start - 64.0 > stabs.back() + 1.0e-6))
                    stabs.push_back(note.start - 64.0);
            expect(stabs == std::vector<double> { 0.0, 1.5, 3.0, 4.0, 5.5, 6.5 });

            // Other metres: stabs on the accents of the bar (6/8: two groups of three).
            for (const auto& note : accompaniment::generate(longer.chords, organ, 3.0, 0.0, &longerForm))
                if (note.start >= 48.0 - 1.0e-6 && note.start < 60.0)
                {
                    const auto inBar = std::fmod(note.start, 3.0);
                    expect(std::abs(inBar) < 1.0e-6 || std::abs(inBar - 1.5) < 1.0e-6 || inBar >= 2.0 - 1.0e-6, juce::String(note.start));
                }
        }

        beginTest("Organ: the dynamics choose between held chords, stabs and the full organ");
        {
            AccompanimentStyle organ;
            organ.layer = AccompanimentStyle::Layer::organ;
            const auto played = [&](float level, float levelEnd, float after)
            {
                ArrangementState state;
                state.chordSections = { { "Strophe", 0, 4, "A | D | A | D", {}, level, levelEnd }, { "Refrain", 4, 4, "E | D | E | D", {}, after, after },
                                        { "Outro", 8, 4, "A", {}, after, after } };
                for (const auto& section : state.chordSections)
                    harmony::apply(state, section);
                const auto form = accompaniment::songForm(state);
                return accompaniment::generate(state.chords, organ, 4.0, 0.0, &form);
            };
            const auto starts = [](const MidiNotes& notes, int bar)
            {
                std::vector<double> found;
                for (const auto& note : notes)
                    if (note.start >= bar * 4.0 - 1.0e-6 && note.start < bar * 4.0 + 4.0 - 1.0e-6 && (found.empty() || note.start - bar * 4.0 > found.back() + 1.0e-6))
                        found.push_back(note.start - bar * 4.0);
                return found;
            };
            const auto longest = [](const MidiNotes& notes, int fromBar, int toBar)
            {
                double length = 0.0;
                for (const auto& note : notes)
                    if (note.start >= fromBar * 4.0 - 1.0e-6 && note.start < toBar * 4.0 - 1.0e-6)
                        length = std::max(length, note.length);
                return length;
            };
            using Starts = std::vector<double>;
            // Soft: one chord a bar, held.
            const auto soft = played(0.4f, 0.4f, 0.45f);
            expect(starts(soft, 0) == Starts { 0.0 } && starts(soft, 1) == Starts { 0.0 });
            expectGreaterThan(longest(soft, 0, 4), 3.5);
            // A little more: stabs off the beat - a new chord is heard on the one, then the "and" of two and the four (the three and: every second bar).
            const auto sparse = played(0.55f, 0.55f, 0.55f);
            expect(starts(sparse, 0) == Starts { 0.0, 1.5, 3.0 });
            expect(starts(sparse, 1) == Starts { 0.0, 1.5, 2.5 });
            expect(starts(sparse, 3) == Starts { 0.0, 1.5, 2.5, 3.0, 3.5 });      // the phrase ends with a push
            expectLessThan(longest(sparse, 0, 4), 0.5);
            // A chord that lasts: the following bars have no stab on the one.
            expect(starts(sparse, 9) == Starts { 1.5, 2.5 });
            // Busier: the 3-3-2.
            const auto busy = played(0.7f, 0.7f, 0.7f);
            expect(starts(busy, 0) == Starts { 0.0, 1.5, 3.0 } && starts(busy, 1) == Starts { 0.0, 1.5, 2.5 });
            expect(starts(busy, 10) == Starts { 0.0, 1.5, 3.0 });
            for (const auto& note : busy)
                if (note.start < 44.0 - 1.0e-6)
                    expectEquals(note.velocity, accompaniment::organSlowVelocity);    // the full registration, the speaker slow
            // All out: held, and struck again within the bar; no glissando where it does not get louder.
            const auto full = played(0.95f, 0.95f, 0.95f);
            expect(starts(full, 0) == Starts { 0.0, 1.5 } && starts(full, 1) == Starts { 0.0, 1.5, 3.0 });
            expectGreaterThan(longest(full, 0, 3), 2.0);
            // A build-up into the chorus: stabs that get denser, the last beat full, then the glissando.
            const auto build = played(0.5f, 0.76f, 0.95f);
            expect(starts(build, 0) == Starts { 0.0, 1.5, 3.0 });
            const auto last = starts(build, 3);
            expectEquals(static_cast<int>(last.size()), 3 + 1 + 7);
            expect(last.size() == 11 && std::abs(last[3] - 3.0) < 1.0e-6 && std::abs(last[4] - 3.5) < 1.0e-6);
            for (const auto& note : build)
                if (note.start >= 15.0 - 1.0e-6 && note.start < 16.0)
                {
                    expectEquals(note.velocity, accompaniment::organFastVelocity);
                    expectLessThan(note.end(), 16.0);
                }
        }

        beginTest("Song form: verse, chorus and ending as on the drums");
        {
            using accompaniment::Energy;
            ArrangementState state;
            for (int bar = 0; bar < 16; ++bar)
                edit::setChord(state, bar, 1.0, "E");
            // Without parts: phrases of four bars - verse, verse, chorus, chorus - and the last bar ends the song.
            auto form = accompaniment::songForm(state);
            expectEquals(form.firstBar, 0);
            expectEquals(static_cast<int>(form.bars.size()), 16);
            expect(form.at(0) == Energy::verse && form.at(7) == Energy::verse);
            expect(form.at(8) == Energy::chorus && form.at(14) == Energy::chorus);
            expect(form.at(15) == Energy::ending);
            expect(form.variation(3) && form.variation(7) && ! form.variation(4));

            // With the parts of the chord editor: the first kind is the verse, the second the chorus, a third drives.
            state.chordSections = { { "Strophe 1", 0, 4, "E", {} }, { "Refrain", 4, 4, "A", {} }, { "Strophe 2", 8, 4, "E", {} },
                                    { "Bridge", 12, 2, "D", {} }, { "Refrain 2", 14, 2, "A", {} } };
            form = accompaniment::songForm(state);
            expect(form.at(0) == Energy::verse && form.at(4) == Energy::chorus && form.at(8) == Energy::verse);
            expect(form.at(12) == Energy::drive && form.at(14) == Energy::chorus && form.at(15) == Energy::ending);

            // The guitar follows: palm mutes in the verse, none in the chorus, one ringing chord at the end.
            const auto notes = accompaniment::generate(state.chords, guitarStyle(), 4.0, 0.0, &form);
            int mutedInVerse = 0, mutedInChorus = 0, inEnding = 0;
            for (const auto& note : notes)
            {
                const auto muted = note.velocity < GuitarSampler::palmMuteBelow;
                if (note.start < 16.0 - 0.02) mutedInVerse += muted ? 1 : 0;
                else if (note.start < 32.0 - 0.02) mutedInChorus += muted ? 1 : 0;
                if (note.start >= 60.0 - 0.02)
                {
                    ++inEnding;
                    expectGreaterThan(note.length, 3.5);
                }
            }
            expectGreaterThan(mutedInVerse, 20);
            expectEquals(mutedInChorus, 0);
            expectEquals(inEnding, 3);
            // "Always palm mutes" and "always open" override the parts (not the ending).
            for (const auto& note : accompaniment::generate(state.chords, guitarStyle(2), 4.0, 0.0, &form))
                expectGreaterOrEqual(note.velocity, GuitarSampler::palmMuteBelow);

            beginTest("Rock drums follow the same form");
            const auto id = accompaniment::addRockDrums(state);
            expect(id != juce::Uuid());
            const auto* drums = state.findTrack(id);
            expect(drums != nullptr && drums->drums && drums->humanise);
            if (drums != nullptr)
            {
                expectEquals(static_cast<int>(drums->drumSections.size()), 6); // five parts and the ending
                const auto grooveAt = [&](int bar)
                {
                    for (const auto& section : drums->drumSections)
                        if (bar >= section.firstBar && bar < section.firstBar + section.bars)
                            return section.groove;
                    return juce::String();
                };
                expectEquals(grooveAt(0), juce::String("Rock: Standard"));
                expectEquals(grooveAt(4), juce::String("Rock: Ride (Refrain)"));
                expectEquals(grooveAt(8), juce::String("Rock: Standard"));
                expectEquals(grooveAt(12), juce::String("Rock: Treibend"));
                expect(! drums->clips.empty());
                const auto end = drums->clips.back().start + drums->clips.back().length;
                expectEquals(end, static_cast<juce::int64>(std::llround(16 * TimeGrid::of(state).samplesPerBar())));
            }
            // The same song gives the same drums.
            auto again = state;
            again.tracks.clear();
            const auto* repeated = again.findTrack(accompaniment::addRockDrums(again));
            expect(repeated != nullptr && drums != nullptr && repeated->drumSections == drums->drumSections);

            beginTest("Rock tracks are saved and stay linked");
            auto track = edit::makeMidiTrack(state, "Gitarre R");
            track.instrument->settings = GuitarSampler::settingsFor(GuitarSampler::guitarBankId(), 1);
            track.accompaniment = Accompaniment { guitarStyle(0, 1), true, {} };
            accompaniment::regenerate(state, track);
            edit::addTrack(state, std::move(track));
            const auto loaded = fromValueTree(toValueTree(state, {}), {});
            const auto* saved = loaded.findTrack(id);
            expect(saved != nullptr && saved->humanise);
            int guitar = -1;
            for (size_t index = 0; index < loaded.tracks.size(); ++index)
                if (loaded.tracks[index].accompaniment)
                    guitar = static_cast<int>(index);
            expect(guitar >= 0);
            if (guitar >= 0)
            {
                const auto& restored = loaded.tracks[static_cast<size_t>(guitar)];
                expect(restored.accompaniment->style == guitarStyle(0, 1));
                expectEquals(restored.instrument->settings["type"].toString(), juce::String("guitar"));
                expectEquals(static_cast<int>(restored.instrument->settings["take"]), 1);
                auto changed = loaded;
                changed.chordSections[1].name = "Strophe 3"; // the chorus becomes a verse
                accompaniment::update(changed);
                expect(changed.tracks[static_cast<size_t>(guitar)].accompaniment->linked);
                expect(*changed.tracks[static_cast<size_t>(guitar)].clips[0].notes == *restored.clips[0].notes); // always palm mutes: unchanged
            }
        }

        beginTest("Jam track: as much as asked for - chords only, with drums, the whole band");
        {
            using Jam = accompaniment::JamRequest;
            juce::Random random(7);
            const auto rolled = harmony::autoFill(0, 16, random, 4, harmony::Mode::aeolian);
            expect(! rolled.sections.empty());

            // Only a chord progression: it replaces the lead sheet, no track is made.
            ArrangementState state;
            edit::setChord(state, 30, 1.0, "C"); // what stood there before
            Jam chordsOnly;
            chordsOnly.chordSections = rolled.sections;
            auto made = accompaniment::buildJam(state, chordsOnly);
            expect(made.tracks.empty() && state.tracks.empty());
            expect(state.chordSections == rolled.sections);
            expect(! state.chords.empty());
            for (const auto& chord : state.chords)
                expect(chord.bar < 16.0);
            expectWithinAbsoluteError(state.bpm, 120.0, 0.001); // no tempo asked for

            // Chords and drums in another style, with a tempo.
            ArrangementState withDrums;
            Jam drums = chordsOnly;
            drums.bpm = 96.0;
            drums.band = true;
            drums.rock = {};
            drums.rock.guitars = drums.rock.bass = drums.rock.organ = false;
            drums.rock.drums = true;
            drums.rock.drumGenre = "Funk";
            made = accompaniment::buildJam(withDrums, drums);
            expectEquals(static_cast<int>(made.tracks.size()), 1);
            expectWithinAbsoluteError(withDrums.bpm, 96.0, 0.001);
            if (const auto* track = made.tracks.empty() ? nullptr : withDrums.findTrack(made.tracks.front()); track != nullptr)
            {
                expect(track->drums && track->humanise && ! track->clips.empty());
                expect(track->name.contains("Funk"));
                expect(! track->drumSections.empty());
                int inStyle = 0;
                for (const auto& section : track->drumSections)
                {
                    expect(! section.groove.startsWith("Rock"), section.groove);
                    inStyle += section.groove.startsWith("Funk") ? 1 : 0;
                }
                expectGreaterThan(inStyle, 0);
            }
            else
                expect(false, "no drum track");

            // The whole band on chords that are there already: they stay.
            ArrangementState band;
            for (int bar = 0; bar < 8; ++bar)
                edit::setChord(band, bar, 1.0, bar % 2 == 0 ? "E" : "A");
            const auto before = band.chords;
            Jam whole;
            whole.band = true;
            whole.rock.drums = whole.rock.bass = whole.rock.guitars = whole.rock.organ = true;
            whole.rock.organPreset = "blues";
            made = accompaniment::buildJam(band, whole);
            expect(band.chords == before);
            expectEquals(static_cast<int>(made.tracks.size()), 5); // drums, bass, two guitars, organ
            expect(made.guitarLeft != juce::Uuid() && made.guitarRight != juce::Uuid() && made.guitarLeft != made.guitarRight);
            int linked = 0;
            for (const auto& track : band.tracks)
            {
                if (track.accompaniment)
                {
                    ++linked;
                    expect(! track.clips.empty(), track.name);
                    if (track.accompaniment->style.layer == AccompanimentStyle::Layer::organ)
                        expect(Organ::settingsFor("blues").isEquivalentTo(track.instrument->settings));
                }
            }
            expectEquals(linked, 4);

            // Synth layers with their shared room; nothing asked for makes nothing.
            ArrangementState atmo = band;
            atmo.tracks.clear();
            Jam layers;
            for (const auto layer : { AccompanimentStyle::Layer::pad, AccompanimentStyle::Layer::bass })
            {
                AccompanimentStyle style;
                style.layer = layer;
                layers.layers.layers.push_back(style);
            }
            layers.layers.space = true;
            made = accompaniment::buildJam(atmo, layers);
            expectEquals(static_cast<int>(made.tracks.size()), 2);
            expect(made.newReturn != juce::Uuid() && made.spaceSlot >= 0);
            expectEquals(static_cast<int>(atmo.tracks.size()), 3);
            ArrangementState untouched;
            made = accompaniment::buildJam(untouched, Jam {});
            expect(made.tracks.empty() && untouched.tracks.empty() && untouched.chords.empty());
        }

        beginTest("Dynamics: the song's curve shapes every generated track");
        {
            using accompaniment::Energy;
            ArrangementState state;
            state.chordSections = { { "Intro", 0, 4, "E", {}, 0.2f, 0.28f }, { "Strophe", 4, 4, "E | A | E | A", {}, 0.42f, 0.44f },
                                    { "Pre-Chorus", 8, 4, "A | H | A | H", {}, 0.5f, 0.74f }, { "Refrain", 12, 4, "E | A | H | A", {}, 0.9f, 0.9f },
                                    { "Bridge", 16, 4, "A", {}, 0.05f, 0.05f }, { "Refrain 2", 20, 4, "E | A | H | E", {}, 1.0f, 1.0f } };
            for (const auto& section : state.chordSections)
                harmony::apply(state, section);
            auto plain = state; // the same song without dynamics
            for (auto& section : plain.chordSections)
                section.level = section.levelEnd = -1.0f;

            // The form: a level for every position, the way of playing follows it, and the bars that lead into something louder.
            const auto form = accompaniment::songForm(state);
            const auto plainForm = accompaniment::songForm(plain);
            expect(form.hasDynamics() && ! plainForm.hasDynamics());
            expectWithinAbsoluteError(form.level(0.0), 0.2, 1.0e-4);
            expectWithinAbsoluteError(form.level(10.0), 0.62, 1.0e-4);
            expectWithinAbsoluteError(form.level(13.5), 0.9, 1.0e-4);
            expectWithinAbsoluteError(plainForm.level(3.0), 1.0, 1.0e-9);
            expect(form.at(0) == Energy::verse && form.at(4) == Energy::verse && form.at(8) == Energy::drive && form.at(12) == Energy::chorus);
            expect(form.at(16) == Energy::verse && plainForm.at(16) == Energy::drive); // a quiet bridge is not driven
            expect(form.at(23) == Energy::ending);
            expect(form.lift(3) && form.lift(11) && form.lift(19));   // into the verse, the chorus, the last chorus
            expect(! form.lift(7) && ! form.lift(10) && ! form.lift(15) && ! form.lift(22)); // hardly louder, within a part, into something quieter, the ending

            const auto in = [](const MidiNotes& notes, int fromBar, int toBar)
            {
                MidiNotes found;
                for (const auto& note : notes)
                    if (note.start >= fromBar * 4.0 - 0.05 && note.start < toBar * 4.0 - 0.05)
                        found.push_back(note);
                return found;
            };
            const auto force = [](const MidiNotes& notes)
            {
                double sum = 0.0;
                for (const auto& note : notes)
                    sum += note.velocity;
                return sum / std::max<size_t>(1, notes.size());
            };

            // Guitars: one of them chugs softly on the beats in the intro (eighths into the verse), the doubling comes in with the verse; both rest in the bridge.
            const auto left = accompaniment::generate(state.chords, guitarStyle(1, 0), 4.0, 0.0, &form);
            const auto right = accompaniment::generate(state.chords, guitarStyle(1, 1), 4.0, 0.0, &form);
            expectEquals(static_cast<int>(in(left, 0, 4).size()), 36); // three bars of quarters, one with eighths in its second half, on two strings
            for (const auto& note : in(left, 0, 4))
                expectLessThan(note.velocity, GuitarSampler::palmMuteBelow);
            expect(in(right, 0, 4).empty() && ! in(right, 4, 8).empty());
            expect(in(left, 16, 20).empty() && in(right, 16, 20).empty());
            for (const auto& note : in(left, 0, 4))
                expect(note.start + note.length <= 16.0 + 1.0e-6); // nothing rings into the verse ... and into the bridge:
            for (const auto& note : in(left, 12, 16))
                expect(note.start + note.length <= 64.0 + 1.0e-6);
            // The verse is played as without dynamics, only softer; the last chorus harder than the first.
            const auto plainLeft = accompaniment::generate(plain.chords, guitarStyle(1, 0), 4.0, 0.0, &plainForm);
            expectEquals(static_cast<int>(in(left, 4, 7).size()), static_cast<int>(in(plainLeft, 4, 7).size()));
            expectLessThan(force(in(left, 4, 7)), force(in(plainLeft, 4, 7)) - 2.0);
            expectGreaterThan(force(in(left, 20, 23)), force(in(left, 4, 7)) + 8.0);
            // The bar before the chorus builds up: open eighths in its second half, each harder.
            const auto strokeAt = [&](double quarter)
            {
                MidiNotes found;
                for (const auto& note : left)
                    if (std::abs(note.start - quarter) < 0.06 && note.velocity >= GuitarSampler::palmMuteBelow)
                        found.push_back(note);
                return found;
            };
            for (const auto quarter : { 46.0, 46.5, 47.0, 47.5 })
                expectEquals(static_cast<int>(strokeAt(quarter).size()), 3, juce::String(quarter));
            expectGreaterThan(force(strokeAt(47.5)), force(strokeAt(46.0)));

            // Bass: a long note a bar in the intro, nothing in the bridge, eighths into the chorus.
            AccompanimentStyle bassStyle;
            bassStyle.layer = AccompanimentStyle::Layer::rockBass;
            const auto bass = accompaniment::generate(state.chords, bassStyle, 4.0, 0.0, &form);
            expectEquals(static_cast<int>(in(bass, 0, 3).size()), 3);
            for (const auto& note : in(bass, 0, 3))
                expectGreaterThan(note.length, 3.0);
            expectEquals(static_cast<int>(in(bass, 3, 4).size()), 5); // into the verse: half a bar held, then eighths
            expect(in(bass, 16, 20).empty());
            int rising = 0;
            for (const auto& note : bass)
                rising += note.start > 45.9 && note.start < 47.9 ? 1 : 0;
            expectGreaterOrEqual(rising, 4);

            // Organ: it waits for the verse and plays it softly, the full registration towards the chorus, the speaker fast in it, silent in the bridge.
            AccompanimentStyle organStyle;
            organStyle.layer = AccompanimentStyle::Layer::organ;
            const auto organ = accompaniment::generate(state.chords, organStyle, 4.0, 0.0, &form);
            for (const auto& note : in(organ, 4, 8))
                expectEquals(note.velocity, accompaniment::organSoftVelocity);
            expect(in(organ, 0, 4).empty() && ! in(organ, 4, 8).empty() && in(organ, 16, 19).empty());
            for (const auto& note : in(organ, 12, 16))
                expectEquals(note.velocity, accompaniment::organFastVelocity);
            // The pre-chorus is played in stabs; its last beat is full, and a glissando runs into the chorus.
            for (const auto& note : in(organ, 8, 11))
            {
                expectEquals(note.velocity, accompaniment::organSlowVelocity);
                expectLessThan(note.length, 0.5);
            }
            int runs = 0;
            for (const auto& note : in(organ, 11, 12))
                runs += note.start >= 47.5 - 1.0e-6 ? 1 : 0;
            expectEquals(runs, 7);
            // Out of the silent bridge only the glissando into the last chorus is heard.
            expectEquals(static_cast<int>(in(organ, 19, 20).size()), 7);
            for (const auto& note : in(organ, 19, 20))
                expect(note.start >= 79.5 - 1.0e-6 && note.start + note.length < 80.0);
            for (const auto& note : in(organ, 12, 16))
                expect(note.start + note.length <= 64.0 + 1.0e-6);

            // Synth layers: the pad louder in the chorus, the shimmer rests while it is quiet and runs faster when all is out.
            AccompanimentStyle padStyle, shimmerStyle;
            shimmerStyle.layer = AccompanimentStyle::Layer::shimmer;
            const auto pad = accompaniment::generate(state.chords, padStyle, 4.0, 0.0, &form);
            expectGreaterThan(force(in(pad, 12, 16)), force(in(pad, 4, 8)) + 10.0);
            const auto shimmer = accompaniment::generate(state.chords, shimmerStyle, 4.0, 0.0, &form);
            const auto plainShimmer = accompaniment::generate(plain.chords, shimmerStyle, 4.0, 0.0, &plainForm);
            expect(in(shimmer, 0, 4).empty() && in(shimmer, 16, 20).empty());
            expectEquals(static_cast<int>(in(plainShimmer, 4, 8).size()), 32);   // eighths
            expectEquals(static_cast<int>(in(shimmer, 4, 8).size()), 16);        // quarters while quiet
            expectEquals(static_cast<int>(in(shimmer, 20, 23).size()), 48);      // sixteenths all out

            // Drums: cymbals only, the verse held back, the pre-chorus driven and opening up into a snare build-up,
            // the chorus hit hard with a crash and no fill before the quiet bridge, where the drums rest.
            const auto* drums = state.findTrack(accompaniment::addDrums(state, "Rock"));
            expect(drums != nullptr);
            if (drums != nullptr)
            {
                const auto at = [&](int bar) -> const DrumSection*
                {
                    for (const auto& section : drums->drumSections)
                        if (bar >= section.firstBar && bar < section.firstBar + section.bars)
                            return &section;
                    return nullptr;
                };
                juce::String all; // what was made, for a failure's message
                for (const auto& section : drums->drumSections)
                    all << section.firstBar << "+" << section.bars << " " << section.groove << " [" << section.fill << " " << section.fillEvery << (section.crash ? " crash] " : "] ");
                expect(at(0) != nullptr && at(0)->groove.endsWith(text("(nur Becken)")) && ! at(0)->crash, all);
                expect(at(4) != nullptr && at(4)->groove == text("Rock: Standard (verhalten)") && at(4)->fillEvery == 0 && at(4)->bars == 4, all); // a fill into the pre-chorus
                expect(at(8) != nullptr && at(8)->groove == text("Rock: Treibend (verhalten)") && at(8)->fillEvery < 0 && at(8)->bars == 2, all);
                expect(at(10) != nullptr && at(10)->groove == juce::String("Rock: Treibend") && at(10)->fill == text("Steigerung (Snare)") && at(10)->crash && at(10)->bars == 2, all); // it opens up half way
                expect(at(12) != nullptr && at(12)->groove == text("Rock: Ride (Refrain) (laut)") && at(12)->crash && at(12)->fillEvery < 0, all);
                expect(at(16) == nullptr && at(19) == nullptr, all);
                expect(at(20) != nullptr && at(20)->crash && at(23) != nullptr && at(23)->groove == text("Schluss (Kick + Crash)"), all);
                const auto samplesPerBar = TimeGrid::of(state).samplesPerBar();
                for (const auto& clip : drums->clips)
                    expect(clip.end() <= std::llround(16 * samplesPerBar) || clip.start >= std::llround(20 * samplesPerBar)); // no clip in the bridge
                // The bar before the chorus is the build-up.
                const auto* build = static_cast<const Clip*>(nullptr);
                for (const auto& clip : drums->clips)
                    if (clip.start == std::llround(11 * samplesPerBar))
                        build = &clip;
                expect(build != nullptr && drums->patterns[static_cast<size_t>(build->pattern)].name == text("Steigerung (Snare)"));
            }
            // The grooves at a level.
            const auto rock = grooves::find("Rock", 16, false).front()->pattern; // kick, snare, closed hi-hat
            const auto soft = grooves::atLevel(rock, 2), cymbals = grooves::atLevel(rock, 1), back = grooves::atLevel(rock, 3), loud = grooves::atLevel(rock, 5);
            expect(grooves::atLevel(rock, 4).name == rock.name && grooves::atLevel(rock, 4).velocity == rock.velocity);
            expect(back.velocity[1][4] > 0 && back.velocity[1][4] < rock.velocity[1][4] && back.velocity[2][4] == 0);
            // A level that only drifts does not change the playing in the middle of a part.
            {
                ArrangementState drifting;
                drifting.chordSections = { { "Strophe", 0, 8, "E", {}, 0.36f, 0.44f }, { "Refrain", 8, 8, "A", {}, 0.9f, 0.9f } };
                for (const auto& section : drifting.chordSections)
                    harmony::apply(drifting, section);
                const auto* track = drifting.findTrack(accompaniment::addDrums(drifting, "Rock"));
                expect(track != nullptr && track->drumSections.size() == 3 && track->drumSections[0].bars == 8 && track->drumSections[0].fill == text("Steigerung (Snare)"));
            }
            // The song's parts moved in the strip: the lead sheet follows, chords typed over a part that stays are kept,
            // and the drums are made anew on their track instead of a second one.
            {
                ArrangementState song;
                harmony::setSections(song, { { "Strophe", 0, 4, "E | A", {}, 0.4f, 0.4f }, { "Refrain", 4, 4, "C | G", {}, 0.9f, 0.9f } });
                expect(edit::chordAt(song, 0.0) != nullptr && edit::chordAt(song, 5.0) != nullptr && edit::chordAt(song, 5.0)->name == "G");
                edit::setChord(song, 1.0, 1.0, "D"); // by hand, in the verse
                auto moved = song.chordSections;
                moved[1].firstBar = 6;
                harmony::setSections(song, moved);
                expect(edit::chordAt(song, 1.0)->name == "D");
                expect(edit::chordAt(song, 4.0) == nullptr && edit::chordAt(song, 5.0) == nullptr);
                expect(edit::chordAt(song, 6.0) != nullptr && edit::chordAt(song, 6.0)->name == "C" && edit::chordAt(song, 9.0)->name == "G");
                moved.pop_back();
                harmony::setSections(song, moved);
                expect(edit::chordAt(song, 6.0) == nullptr && song.chordSections.size() == 1);

                harmony::setSections(song, { { "Strophe", 0, 4, "E | A", {}, 0.4f, 0.4f }, { "Refrain", 4, 4, "C | G", {}, 0.9f, 0.9f } });
                const auto id = accompaniment::addDrums(song, "Rock");
                const auto tracks = song.tracks.size();
                const auto clips = song.findTrack(id)->clips.size();
                expect(accompaniment::addDrums(song, "Rock", id) == id && song.tracks.size() == tracks && song.findTrack(id)->clips.size() == clips);
                // The drum track follows the song's parts like the other generated tracks: a part that moves takes its drums along,
                // another variant is another roll that stays, and an edit by hand ends the link.
                {
                    auto following = song;
                    const auto* drums = following.findTrack(id);
                    expect(drums->drumFollow && drums->drumFollow->linked && drums->drumFollow->genre == "Rock");
                    const auto endOf = [&](const ArrangementState& state)
                    {
                        juce::int64 end = 0;
                        for (const auto& clip : state.findTrack(id)->clips)
                            end = std::max(end, clip.start + clip.length);
                        return end;
                    };
                    const auto sameClips = [](const std::vector<Clip>& a, const std::vector<Clip>& b)
                    {
                        return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](const Clip& x, const Clip& y)
                               { return x.start == y.start && x.length == y.length && x.pattern == y.pattern; });
                    };
                    const auto before = endOf(following);
                    accompaniment::update(following); // nothing changed: nothing is made anew
                    expect(sameClips(following.findTrack(id)->clips, song.findTrack(id)->clips));
                    auto parts = following.chordSections;
                    parts[1].firstBar += 4;
                    harmony::setSections(following, parts);
                    accompaniment::update(following);
                    expect(following.findTrack(id)->drumFollow->linked);
                    expectGreaterThan(endOf(following), before);
                    const auto movedEnd = endOf(following);
                    following.bpm *= 2.0; // the tempo too
                    accompaniment::update(following);
                    expect(following.findTrack(id)->drumFollow->linked);
                    expectLessThan(endOf(following), movedEnd);
                    expect(accompaniment::addDrums(following, "Rock", id, 3) == id && following.findTrack(id)->drumFollow->variant == 3);
                    parts[1].firstBar -= 2;
                    harmony::setSections(following, parts);
                    accompaniment::update(following);
                    expect(following.findTrack(id)->drumFollow->linked && following.findTrack(id)->drumFollow->variant == 3);
                    // By hand: a section removed in the drum editor.
                    auto edited = following.findTrack(id)->drumSections;
                    edited.pop_back();
                    grooves::setSections(following, following.trackIndex(id), edited);
                    accompaniment::update(following);
                    expect(! following.findTrack(id)->drumFollow->linked);
                    const auto kept = following.findTrack(id)->clips;
                    parts[1].firstBar += 8;
                    harmony::setSections(following, parts);
                    accompaniment::update(following);
                    expect(sameClips(following.findTrack(id)->clips, kept));
                    // Saved and loaded with the project.
                    const auto loaded = fromValueTree(toValueTree(song, {}), {});
                    expect(loaded.findTrack(id) != nullptr && loaded.findTrack(id)->drumFollow == song.findTrack(id)->drumFollow);
                }
                // A drum section that goes away leaves its bars empty; the others stay.
                const auto index = song.trackIndex(id);
                auto sections = song.findTrack(id)->drumSections;
                const auto gone = sections.back();
                sections.pop_back();
                grooves::setSections(song, index, sections);
                const auto perBar = TimeGrid::of(song).samplesPerBar();
                for (const auto& clip : song.findTrack(id)->clips)
                    expect(clip.start + clip.length <= std::llround(gone.firstBar * perBar) + 1);
                expect(! song.findTrack(id)->clips.empty() && song.findTrack(id)->drumSections.size() == sections.size());
            }
            expectEquals(static_cast<int>(soft.velocity[1][4]), 0);     // no snare ...
            expectGreaterThan(static_cast<int>(soft.velocity[2][4]), 0); // ... a rim click
            expectLessThan(static_cast<int>(soft.velocity[4][0]), static_cast<int>(rock.velocity[4][0]));
            expectEquals(static_cast<int>(cymbals.velocity[1][4] + cymbals.velocity[2][4] + cymbals.velocity[0][8]), 0);
            expectGreaterThan(static_cast<int>(cymbals.velocity[0][0]), 0);
            expectGreaterThan(static_cast<int>(loud.velocity[1][4]), static_cast<int>(rock.velocity[1][4]));
            const auto build = grooves::buildUp(16, 0.0f);
            expectGreaterThan(static_cast<int>(build.velocity[1][15]), static_cast<int>(build.velocity[1][0]) + 40);
            expect(build.velocity[1][1] == 0 && build.velocity[1][9] > 0); // eighths, then sixteenths

            // Saved with the project.
            const auto loaded = fromValueTree(toValueTree(state, {}), {});
            expect(loaded.chordSections == state.chordSections);
        }

        beginTest("Humanised drum patterns: a little off the grid, the same every time");
        {
            DrumPattern pattern;
            pattern.steps = 16;
            for (int step = 0; step < 16; step += 2)
                pattern.velocity[2][static_cast<size_t>(step)] = 90;  // hi-hat eighths
            pattern.velocity[0][0] = 110;
            pattern.velocity[1][4] = 105;
            const auto samplesPerStep = 6000.0;
            const auto clipLength = static_cast<juce::int64>(samplesPerStep * 32);
            const auto collect = [&](bool humanise, int block)
            {
                std::vector<std::tuple<juce::int64, int, int>> events;
                std::vector<DrumEvent> buffer(256);
                for (juce::int64 position = 0; position < clipLength + 12000; position += block)
                {
                    const auto count = collectPatternEvents(pattern, samplesPerStep, 0, clipLength, 0.0, position, block, buffer.data(), 256, humanise);
                    for (int index = 0; index < count; ++index)
                        if (buffer[static_cast<size_t>(index)].velocity > 0)
                            events.emplace_back(position + buffer[static_cast<size_t>(index)].offset, buffer[static_cast<size_t>(index)].note, buffer[static_cast<size_t>(index)].velocity);
                }
                std::sort(events.begin(), events.end());
                return events;
            };
            const auto exact = collect(false, 512);
            const auto human = collect(true, 512);
            expectEquals(human.size(), exact.size()); // no hit is lost, not even the first of the clip
            expect(human == collect(true, 480));      // independent of the block size
            expect(human == collect(true, 4096));
            int moved = 0, softened = 0;
            auto sorted = human;
            for (const auto& [time, note, velocity] : human)
            {
                const auto grid = std::llround(static_cast<double>(time) / samplesPerStep) * static_cast<juce::int64>(samplesPerStep);
                expectLessOrEqual(static_cast<double>(std::abs(time - grid)), samplesPerStep * 0.05);
                moved += time != grid ? 1 : 0;
                softened += velocity != 90 && velocity != 110 && velocity != 105 ? 1 : 0;
                expect(time >= 0 && time < clipLength);
            }
            expectGreaterThan(moved, static_cast<int>(human.size()) / 2);
            expectGreaterThan(softened, static_cast<int>(human.size()) / 2);
            // Off by default: nothing changes for existing projects.
            for (const auto& [time, note, velocity] : exact)
                expectEquals(time % static_cast<juce::int64>(samplesPerStep), static_cast<juce::int64>(0));
        }
    }
};

RockAccompanimentTests rockAccompanimentTests;
} // namespace
