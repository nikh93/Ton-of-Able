#include <cmath>
#include <juce_core/juce_core.h>

#include "daw/Organ.h"

namespace
{
using namespace daw;

// The tonewheel organ (the sound core of setBfree behind daw::Organ): presets,
// pitch and drawbars, key release, percussion, the rotary speaker switched by
// the velocity, levels, and rendering independent of the block size.
class OrganTests final : public juce::UnitTest
{
public:
    OrganTests() : juce::UnitTest("Organ", "DAW") {}

    struct Note
    {
        double seconds;
        int note, velocity;
    };
    struct Stereo
    {
        std::vector<float> left, right;
    };
    static constexpr double rate = 48000.0;

    static Stereo render(Organ& organ, std::vector<Note> notes, double seconds, int block = 512)
    {
        std::sort(notes.begin(), notes.end(), [](const Note& a, const Note& b) { return a.seconds < b.seconds; });
        const auto length = static_cast<int>(seconds * rate);
        Stereo out { std::vector<float>(static_cast<size_t>(length)), std::vector<float>(static_cast<size_t>(length)) };
        organ.prepare(rate, block);
        size_t next = 0;
        for (int position = 0; position < length; position += block)
        {
            const auto count = std::min(block, length - position);
            std::vector<DrumEvent> events;
            for (; next < notes.size() && notes[next].seconds * rate < position + count; ++next)
                events.push_back({ std::max(0, static_cast<int>(notes[next].seconds * rate) - position),
                                   static_cast<juce::uint8>(notes[next].note), static_cast<juce::uint8>(notes[next].velocity) });
            organ.render(events.data(), static_cast<int>(events.size()), out.left.data() + position, out.right.data() + position, count);
        }
        return out;
    }

    static double decibels(const std::vector<float>& data, double fromSeconds, double toSeconds, bool peak = false)
    {
        double sum = 0.0, top = 0.0;
        const auto from = static_cast<size_t>(fromSeconds * rate), to = std::min(data.size(), static_cast<size_t>(toSeconds * rate));
        for (auto index = from; index < to; ++index)
        {
            sum += static_cast<double>(data[index]) * data[index];
            top = std::max(top, static_cast<double>(std::abs(data[index])));
        }
        return peak ? 20.0 * std::log10(top + 1.0e-12) : 10.0 * std::log10(sum / static_cast<double>(std::max<size_t>(1, to - from)) + 1.0e-12);
    }

    /** Level of one frequency (Goertzel), in dB. */
    static double levelAt(const std::vector<float>& data, double frequency, double fromSeconds, double toSeconds)
    {
        const auto from = static_cast<size_t>(fromSeconds * rate), to = std::min(data.size(), static_cast<size_t>(toSeconds * rate));
        const auto coefficient = 2.0 * std::cos(2.0 * juce::MathConstants<double>::pi * frequency / rate);
        double s1 = 0.0, s2 = 0.0;
        for (auto index = from; index < to; ++index)
        {
            const auto s = data[index] + coefficient * s1 - s2;
            s2 = s1;
            s1 = s;
        }
        const auto power = s1 * s1 + s2 * s2 - coefficient * s1 * s2;
        const auto count = static_cast<double>(to - from);
        return 10.0 * std::log10(power / (count * count) * 2.0 + 1.0e-20);
    }

    /** How often per second the loudness swings through its mean: the rotary speaker turning. */
    static double swingsPerSecond(const std::vector<float>& data, double fromSeconds, double toSeconds)
    {
        const auto from = static_cast<size_t>(fromSeconds * rate), to = std::min(data.size(), static_cast<size_t>(toSeconds * rate));
        std::vector<double> envelope;
        const auto smoothing = 1.0 - std::exp(-2.0 * juce::MathConstants<double>::pi * 25.0 / rate);
        double state = 0.0, mean = 0.0;
        for (auto index = from; index < to; ++index)
        {
            state += smoothing * (std::abs(data[index]) - state);
            if ((index - from) % 48 == 0)
                envelope.push_back(state);
        }
        for (const auto value : envelope)
            mean += value;
        mean /= static_cast<double>(envelope.size());
        // With some hysteresis, so that ripple does not count.
        int swings = 0;
        auto above = envelope.front() > mean;
        for (const auto value : envelope)
            if (above ? value < mean * 0.97 : value > mean * 1.03)
            {
                above = ! above;
                ++swings;
            }
        return swings / (toSeconds - fromSeconds);
    }

    static Organ::Settings only(std::array<int, 9> drawbars)
    {
        Organ::Settings settings;
        settings.drawbars = settings.soft = drawbars;
        settings.rotary = Organ::Rotary::stop;
        return settings;
    }

    void runTest() override
    {
        beginTest("Presets and settings");
        {
            expect(Organ::presets().size() >= 5);
            for (const auto& preset : Organ::presets())
            {
                const auto tree = Organ::settingsFor(preset.id);
                expectEquals(tree["type"].toString(), juce::String("organ"));
                expect(Organ::settingsFrom(tree) == preset.settings, preset.id);
                expect(Organ(tree).name().isNotEmpty());
            }
            expectEquals(Organ::settingsFor("no such preset")["preset"].toString(), Organ::rockPresetId());
            const auto rock = Organ::settingsFrom(Organ::settingsFor(Organ::rockPresetId()));
            expectEquals(Organ::drawbarText(rock.soft), juce::String("888000000"));
            expectEquals(Organ::drawbarLabel(rock.drawbars), juce::String("88 8800 000"));
            expectEquals(Organ::presetIdOf(rock), Organ::rockPresetId());
            // A project that knows one registration only: the same for soft keys.
            auto old = Organ::settingsFor(Organ::rockPresetId());
            old.removeProperty("soft", nullptr);
            expect(Organ::settingsFrom(old).soft == rock.drawbars);
            Organ::Settings own;
            own.drawbars = { 0, 0, 7, 6, 5, 4, 3, 2, 1 };
            own.soft = { 1, 2, 3, 0, 0, 0, 0, 0, 8 };
            expect(Organ::presetIdOf(own).isEmpty());
            expect(Organ(Organ::settingsFor(own)).name().contains("00 7654 321"));
            own.percussion = 3;
            own.vibrato = 4;
            own.rotary = Organ::Rotary::fast;
            own.drive = 2;
            expect(Organ::settingsFrom(Organ::settingsFor(own)) == own);
        }

        beginTest("A key sounds at its pitch; the drawbars are its harmonics");
        {
            // A3 on the 8' drawbar alone: 220 Hz.
            Organ eight(Organ::settingsFor(only({ 0, 0, 8, 0, 0, 0, 0, 0, 0 })));
            const auto a = render(eight, { { 0.1, 57, 100 } }, 1.5);
            expectGreaterThan(decibels(a.left, 0.5, 1.5), -40.0);
            const auto fundamental = levelAt(a.left, 220.0, 0.5, 1.5);
            expectGreaterThan(fundamental, levelAt(a.left, 110.0, 0.5, 1.5) + 20.0);
            expectGreaterThan(fundamental, levelAt(a.left, 440.0, 0.5, 1.5) + 15.0);
            expectGreaterThan(fundamental, levelAt(a.left, 233.1, 0.5, 1.5) + 20.0);
            // The 16' drawbar sounds an octave below, the 4' an octave above.
            Organ sixteen(Organ::settingsFor(only({ 8, 0, 0, 0, 0, 0, 0, 0, 0 })));
            const auto low = render(sixteen, { { 0.1, 57, 100 } }, 1.5);
            expectGreaterThan(levelAt(low.left, 110.0, 0.5, 1.5), levelAt(low.left, 220.0, 0.5, 1.5) + 15.0);
            Organ four(Organ::settingsFor(only({ 0, 0, 0, 8, 0, 0, 0, 0, 0 })));
            const auto high = render(four, { { 0.1, 57, 100 } }, 1.5);
            expectGreaterThan(levelAt(high.left, 440.0, 0.5, 1.5), levelAt(high.left, 220.0, 0.5, 1.5) + 15.0);
            // A drawbar pushed in is silent, one pulled half way is softer.
            Organ none(Organ::settingsFor(only({ 0, 0, 0, 0, 0, 0, 0, 0, 0 })));
            expectLessThan(decibels(render(none, { { 0.1, 57, 100 } }, 1.5).left, 0.5, 1.5), decibels(a.left, 0.5, 1.5) - 30.0);
            Organ half(Organ::settingsFor(only({ 0, 0, 4, 0, 0, 0, 0, 0, 0 })));
            const auto softer = decibels(render(half, { { 0.1, 57, 100 } }, 1.5).left, 0.5, 1.5) - decibels(a.left, 0.5, 1.5);
            expect(softer < -6.0 && softer > -20.0, "four steps softer: " + juce::String(softer, 1) + " dB");
            // Notes below and above the manual are played in its nearest octave.
            Organ folded(Organ::settingsFor(only({ 0, 0, 8, 0, 0, 0, 0, 0, 0 })));
            const auto deep = render(folded, { { 0.1, 33, 100 } }, 1.5); // A1 sounds as A2
            expectGreaterThan(levelAt(deep.left, 110.0, 0.5, 1.5), levelAt(deep.left, 55.0, 0.5, 1.5) + 20.0);
        }

        beginTest("Keys: the velocity changes nothing but the speaker, a released key is silent");
        {
            Organ soft(Organ::settingsFor(only({ 8, 8, 8, 0, 0, 0, 0, 0, 0 }))), hard(Organ::settingsFor(only({ 8, 8, 8, 0, 0, 0, 0, 0, 0 })));
            const auto quiet = render(soft, { { 0.1, 60, Organ::softBelowVelocity }, { 1.0, 60, 0 } }, 2.0);
            const auto loud = render(hard, { { 0.1, 60, 127 }, { 1.0, 60, 0 } }, 2.0);
            expectWithinAbsoluteError(decibels(quiet.left, 0.3, 0.9), decibels(loud.left, 0.3, 0.9), 0.1);
            expectLessThan(decibels(quiet.left, 1.5, 2.0), decibels(quiet.left, 0.3, 0.9) - 50.0);
            // The transport stops: every key is let go.
            Organ stopped(Organ::settingsFor(only({ 8, 8, 8, 0, 0, 0, 0, 0, 0 })));
            const auto cut = render(stopped, { { 0.1, 60, 100 }, { 0.1, 64, 100 }, { 0.1, 67, 100 }, { 1.0, allNotesOffNote, 0 } }, 2.0);
            expectLessThan(decibels(cut.left, 1.5, 2.0), decibels(cut.left, 0.3, 0.9) - 50.0);
        }

        beginTest("Two registrations: soft keys pull the soft drawbars and ease the swell pedal");
        {
            auto settings = only({ 0, 0, 8, 8, 0, 0, 0, 0, 0 });
            settings.soft = { 0, 0, 8, 0, 0, 0, 0, 0, 0 };
            // A3 soft, let go, struck again loud, then a soft key joins: the drawbars move for all keys.
            Organ organ(Organ::settingsFor(settings));
            const auto out = render(organ, { { 0.1, 57, Organ::softBelowVelocity - 1 }, { 1.0, 57, 0 }, { 1.1, 57, Organ::softBelowVelocity }, { 2.1, 45, 20 } }, 3.2);
            const auto octave = [&](double from, double to) { return levelAt(out.left, 440.0, from, to) - levelAt(out.left, 220.0, from, to); };
            expectLessThan(octave(0.4, 0.9), -25.0);        // the 4' drawbar is pushed in
            expectGreaterThan(octave(1.4, 2.0), -8.0);      // pulled
            expectLessThan(octave(2.5, 3.1), -15.0);        // pushed in again, also for the key still held (the new A2 adds a little 440 Hz of its own)
            // The same drawbars soft and loud: only the swell pedal, about 2.5 dB.
            Organ same(Organ::settingsFor(only({ 0, 0, 8, 0, 0, 0, 0, 0, 0 })));
            const auto pedal = render(same, { { 0.1, 57, 30 }, { 1.0, 57, 0 }, { 1.1, 57, 100 } }, 2.0);
            const auto difference = decibels(pedal.left, 1.4, 2.0) - decibels(pedal.left, 0.4, 0.9);
            expect(difference > 1.5 && difference < 4.0, "swell: " + juce::String(difference, 2) + " dB");
        }

        beginTest("Changes while the organ sounds: drawbars, percussion, vibrato, speaker");
        {
            auto settings = only({ 0, 0, 8, 0, 0, 0, 0, 0, 0 });
            Organ organ(Organ::settingsFor(settings));
            organ.prepare(rate, 512);
            std::vector<float> left(static_cast<size_t>(rate * 3.0)), right(left.size());
            auto* playing = &organ;
            const auto run = [&](double fromSeconds, double toSeconds, const DrumEvent* event = nullptr)
            {
                for (auto position = static_cast<size_t>(fromSeconds * rate); position < static_cast<size_t>(toSeconds * rate); position += 480)
                {
                    playing->render(event, event != nullptr ? 1 : 0, left.data() + position, right.data() + position, 480);
                    event = nullptr;
                }
            };
            const DrumEvent on { 0, 57, 100 };
            run(0.0, 1.0, &on);
            settings.drawbars = { 0, 0, 8, 8, 0, 0, 0, 0, 0 };
            expect(organ.change(settings));
            expectEquals(organ.currentSettings()["drawbars"].toString(), juce::String("008800000"));
            run(1.0, 2.0);
            expectLessThan(levelAt(left, 440.0, 0.4, 0.9) - levelAt(left, 220.0, 0.4, 0.9), -25.0);
            expectGreaterThan(levelAt(left, 440.0, 1.4, 1.9) - levelAt(left, 220.0, 1.4, 1.9), -8.0);
            // The soft registration changed while the full one is pulled: nothing to hear.
            settings.soft = { 8, 8, 8, 8, 8, 8, 8, 8, 8 };
            expect(organ.change(settings));
            run(2.0, 2.5);
            expectWithinAbsoluteError(decibels(left, 2.1, 2.5), decibels(left, 1.5, 1.9), 0.5);
            // The speaker: from standing to fast (a high key on one drawbar, so that only the speaker moves the loudness).
            Organ high(Organ::settingsFor(only({ 0, 0, 8, 0, 0, 0, 0, 0, 0 })));
            high.prepare(rate, 512);
            playing = &high;
            left.assign(static_cast<size_t>(rate * 8.0), 0.0f);
            right.assign(left.size(), 0.0f);
            const DrumEvent c6 { 0, 84, 100 };
            run(0.0, 2.0, &c6);
            auto turning = only({ 0, 0, 8, 0, 0, 0, 0, 0, 0 });
            turning.rotary = Organ::Rotary::fast;
            expect(high.change(turning));
            run(2.0, 8.0);
            expectLessThan(swingsPerSecond(left, 1.0, 2.0), 0.5);
            expectGreaterThan(swingsPerSecond(left, 5.0, 8.0), 25.0);
            playing = &organ;
            // Another overdrive is another instrument.
            settings.drive = 2;
            expect(! organ.change(settings));
            expectEquals(static_cast<int>(organ.currentSettings()["drive"]), 0);
        }

        beginTest("Percussion: a short third harmonic on the first key");
        {
            auto settings = only({ 0, 0, 8, 0, 0, 0, 0, 0, 0 });
            Organ plain(Organ::settingsFor(settings));
            settings.percussion = 3;
            Organ struck(Organ::settingsFor(settings));
            const auto without = render(plain, { { 0.1, 57, 100 } }, 2.0);
            const auto with = render(struck, { { 0.1, 57, 100 } }, 2.0);
            // 660 Hz right after the key, gone a second later.
            const auto early = levelAt(with.left, 660.0, 0.11, 0.2), late = levelAt(with.left, 660.0, 1.5, 2.0);
            expectGreaterThan(early, levelAt(without.left, 660.0, 0.11, 0.2) + 15.0);
            expectGreaterThan(early, late + 20.0);
        }

        beginTest("Rotary speaker: slow, fast and switched by the velocity");
        {
            // One key on one drawbar: a single tone, so that only the speaker moves the loudness.
            auto settings = only({ 0, 0, 8, 0, 0, 0, 0, 0, 0 });
            settings.rotary = Organ::Rotary::slow;
            Organ slow(Organ::settingsFor(settings));
            settings.rotary = Organ::Rotary::fast;
            Organ fast(Organ::settingsFor(settings));
            settings.rotary = Organ::Rotary::stop;
            Organ still(Organ::settingsFor(settings));
            const std::vector<Note> chord { { 0.1, 84, 100 } };
            const auto slowSwings = swingsPerSecond(render(slow, chord, 8.0).left, 4.0, 8.0);
            const auto fastSwings = swingsPerSecond(render(fast, chord, 8.0).left, 4.0, 8.0);
            const auto stillSwings = swingsPerSecond(render(still, chord, 8.0).left, 4.0, 8.0);
            logMessage("rotary swings per second: stop " + juce::String(stillSwings, 2) + ", slow " + juce::String(slowSwings, 2) + ", fast " + juce::String(fastSwings, 2));
            // The horn throws the tone in several lobes, so a turn is more than one swing:
            // what counts is still, slow, and fast about eight times quicker (48 and 400 turns a minute).
            expectLessThan(stillSwings, 0.3);
            expectGreaterThan(slowSwings, 1.0);
            expectLessThan(slowSwings, 8.0);
            expectGreaterThan(fastSwings, 25.0);
            expect(fastSwings > 5.0 * slowSwings && fastSwings < 14.0 * slowSwings);

            // By velocity: a soft key is the slow speaker, a hard one the fast, and it takes its time to get there.
            settings.rotary = Organ::Rotary::byVelocity;
            Organ softKeys(Organ::settingsFor(settings)), hardKeys(Organ::settingsFor(settings)), switched(Organ::settingsFor(settings));
            auto softChord = chord, hardChord = chord;
            for (auto& note : softChord) note.velocity = Organ::fastFromVelocity - 1;
            for (auto& note : hardChord) note.velocity = Organ::fastFromVelocity;
            expectWithinAbsoluteError(swingsPerSecond(render(softKeys, softChord, 8.0).left, 4.0, 8.0), slowSwings, 1.5);
            expectGreaterThan(swingsPerSecond(render(hardKeys, hardChord, 8.0).left, 4.0, 8.0), 25.0);
            auto both = softChord;
            both.push_back({ 3.9, 84, 0 });
            both.push_back({ 4.0, 84, 127 }); // struck again, hard, after four seconds
            const auto turned = render(switched, both, 10.0).left;
            expectLessThan(swingsPerSecond(turned, 1.0, 3.9), 8.0);
            expectGreaterThan(swingsPerSecond(turned, 7.0, 10.0), 25.0);
            // Left and right are two microphones: not the same signal.
            const auto stereo = render(fast, chord, 2.0);
            double difference = 0.0;
            for (size_t index = 48000; index < stereo.left.size(); ++index)
                difference += std::abs(stereo.left[index] - stereo.right[index]);
            expectGreaterThan(difference / 48000.0, 1.0e-4);
        }

        beginTest("Presets: levels that leave headroom, the overdrive adds harmonics");
        {
            const std::vector<Note> chord { { 0.1, 45, 100 }, { 0.1, 57, 100 }, { 0.1, 60, 100 }, { 0.1, 64, 100 }, { 0.1, 69, 100 } };
            for (const auto& preset : Organ::presets())
            {
                Organ organ(Organ::settingsFor(preset.id));
                const auto out = render(organ, chord, 3.0);
                const auto peakLevel = decibels(out.left, 0.0, 3.0, true), rmsLevel = decibels(out.left, 1.0, 3.0);
                logMessage(juce::String(preset.id) + ": peak " + juce::String(peakLevel, 1) + " dBFS, rms " + juce::String(rmsLevel, 1) + " dBFS");
                expectLessThan(peakLevel, -3.0, preset.id);
                expectGreaterThan(rmsLevel, -30.0, preset.id);
                for (const auto sample : out.left)
                    if (! std::isfinite(sample))
                    {
                        expect(false, "not a number");
                        break;
                    }
            }
            // One key on the 8' drawbar: the clean organ has next to nothing at 5 x 220 Hz, the hot one has.
            auto settings = only({ 0, 0, 8, 0, 0, 0, 0, 0, 0 });
            Organ clean(Organ::settingsFor(settings));
            settings.drive = 2;
            Organ hot(Organ::settingsFor(settings));
            const auto cleanOut = render(clean, { { 0.1, 57, 100 } }, 2.0), hotOut = render(hot, { { 0.1, 57, 100 } }, 2.0);
            const auto cleanThird = levelAt(cleanOut.left, 660.0, 1.0, 2.0) - levelAt(cleanOut.left, 220.0, 1.0, 2.0);
            const auto hotThird = levelAt(hotOut.left, 660.0, 1.0, 2.0) - levelAt(hotOut.left, 220.0, 1.0, 2.0);
            logMessage("third harmonic of one key: clean " + juce::String(cleanThird, 1) + " dB, hot " + juce::String(hotThird, 1) + " dB");
            expectGreaterThan(hotThird, cleanThird + 6.0);
        }

        beginTest("Notes start with the next fragment, whatever the block size; offline copies; other sample rates");
        {
            // The key click is random, so two renderings are alike but not equal.
            const std::vector<Note> notes { { 0.05, 48, 80 }, { 0.2512, 60, 110 }, { 0.6, 48, 0 }, { 0.9, 64, 100 }, { 1.2, 60, 0 }, { 1.4, 64, 0 } };
            Organ a(Organ::settingsFor("rock")), b(Organ::settingsFor("rock"));
            const auto first = render(a, notes, 2.0, 512), second = render(b, notes, 2.0, 37);
            const auto firstSound = [](const std::vector<float>& data)
            {
                for (size_t index = 0; index < data.size(); ++index)
                    if (std::abs(data[index]) > 1.0e-4f)
                        return static_cast<double>(index) / rate;
                return -1.0;
            };
            for (const auto* out : { &first, &second })
            {
                const auto onset = firstSound(out->left);
                expect(onset >= 0.05 && onset < 0.05 + 2.0 * 128.0 / rate + 0.002, "onset at " + juce::String(onset, 4) + " s");
            }
            for (const auto [from, to] : { std::pair { 0.1, 0.25 }, std::pair { 0.3, 0.6 }, std::pair { 0.95, 1.2 } })
                expectWithinAbsoluteError(decibels(first.left, from, to), decibels(second.left, from, to), 1.0);
            expectLessThan(decibels(first.left, 1.8, 2.0), -60.0);
            expectLessThan(decibels(second.left, 1.8, 2.0), -60.0);
            const auto copy = a.createOfflineCopy();
            expect(copy != nullptr && copy->name() == a.name());
            if (auto* organ = dynamic_cast<Organ*>(copy.get()))
            {
                const auto again = render(*organ, notes, 2.0, 512);
                expectWithinAbsoluteError(decibels(again.left, 0.3, 0.6), decibels(first.left, 0.3, 0.6), 1.0);
            }
            // 44.1 kHz: the same pitch.
            Organ other(Organ::settingsFor(only({ 0, 0, 8, 0, 0, 0, 0, 0, 0 })));
            other.prepare(44100.0, 512);
            std::vector<float> left(44100), right(44100);
            const DrumEvent on { 0, 57, 100 };
            other.render(&on, 1, left.data(), right.data(), 512);
            for (int position = 512; position + 512 <= 44100; position += 512)
                other.render(nullptr, 0, left.data() + position, right.data() + position, 512);
            const auto at = [&](double frequency)
            {
                const auto coefficient = 2.0 * std::cos(2.0 * juce::MathConstants<double>::pi * frequency / 44100.0);
                double s1 = 0.0, s2 = 0.0;
                for (size_t index = 11025; index < 44032; ++index)
                {
                    const auto s = left[index] + coefficient * s1 - s2;
                    s2 = s1;
                    s1 = s;
                }
                return 10.0 * std::log10(s1 * s1 + s2 * s2 - coefficient * s1 * s2 + 1.0e-20);
            };
            expectGreaterThan(at(220.0), at(233.1) + 20.0);
            expectGreaterThan(at(220.0), at(207.7) + 20.0);
        }
    }
};

OrganTests organTests;
} // namespace
