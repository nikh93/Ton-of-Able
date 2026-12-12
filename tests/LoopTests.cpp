#include <cmath>
#include <random>

#include <juce_gui_basics/juce_gui_basics.h>

#include "../src/daw/Arrangement.h"
#include "../src/daw/ArrangementController.h"
#include "../src/daw/LoopTempo.h"

namespace
{
using namespace daw;

constexpr double rate = 48000.0;

/** A plucked note: a tone with a sharp attack that dies away in decay seconds. */
void pluck(juce::AudioBuffer<float>& buffer, double at, double decay, float level = 0.5f, double frequency = 196.0)
{
    const auto begin = static_cast<int>(std::llround(at * rate));
    for (int i = std::max(0, begin); i < buffer.getNumSamples(); ++i)
    {
        const auto time = static_cast<double>(i - begin) / rate;
        const auto envelope = std::exp(-time / decay) * std::min(1.0, time / 0.002);
        if (envelope < 1.0e-4 && time > 0.01)
            break;
        buffer.addSample(0, i, level * static_cast<float>(envelope * std::sin(juce::MathConstants<double>::twoPi * frequency * time)));
    }
}

AudioDataPtr recording(double seconds, const std::function<void(juce::AudioBuffer<float>&)>& play)
{
    auto data = std::make_shared<AudioData>();
    data->sampleRate = rate;
    data->samples.setSize(1, static_cast<int>(std::llround(seconds * rate)));
    data->samples.clear();
    play(data->samples);
    // A little noise, as every input has.
    std::mt19937 random(7);
    std::uniform_real_distribution<float> noise(-0.0015f, 0.0015f);
    for (int i = 0; i < data->samples.getNumSamples(); ++i)
        data->samples.addSample(0, i, noise(random));
    data->computePeaks();
    return data;
}

double secondsOf(juce::int64 samples) { return static_cast<double>(samples) / rate; }

/** An audio device that does nothing: recording only needs one to be open (the tests feed the engine themselves). */
class SilentDevice final : public juce::AudioIODevice
{
public:
    SilentDevice() : AudioIODevice("Silent", "Silent") {}
    juce::StringArray getOutputChannelNames() override { return { "L", "R" }; }
    juce::StringArray getInputChannelNames() override { return { "In" }; }
    juce::Array<double> getAvailableSampleRates() override { return { rate }; }
    juce::Array<int> getAvailableBufferSizes() override { return { 256 }; }
    int getDefaultBufferSize() override { return 256; }
    juce::String open(const juce::BigInteger&, const juce::BigInteger&, double, int) override { opened = true; return {}; }
    void close() override { opened = false; }
    bool isOpen() override { return opened; }
    void start(juce::AudioIODeviceCallback* callback) override { if (callback != nullptr) callback->audioDeviceAboutToStart(this); playing = true; }
    void stop() override { playing = false; }
    bool isPlaying() override { return playing; }
    juce::String getLastError() override { return {}; }
    int getCurrentBufferSizeSamples() override { return 256; }
    double getCurrentSampleRate() override { return rate; }
    int getCurrentBitDepth() override { return 24; }
    juce::BigInteger getActiveOutputChannels() const override { juce::BigInteger channels; channels.setRange(0, 2, true); return channels; }
    juce::BigInteger getActiveInputChannels() const override { juce::BigInteger channels; channels.setRange(0, 1, true); return channels; }
    int getOutputLatencyInSamples() override { return 0; }
    int getInputLatencyInSamples() override { return 0; }

private:
    bool opened = false, playing = false;
};

class SilentDeviceType final : public juce::AudioIODeviceType
{
public:
    SilentDeviceType() : AudioIODeviceType("Silent") {}
    void scanForDevices() override {}
    juce::StringArray getDeviceNames(bool) const override { return { "Silent" }; }
    int getDefaultDeviceIndex(bool) const override { return 0; }
    int getIndexOfDevice(juce::AudioIODevice* device, bool) const override { return device != nullptr ? 0 : -1; }
    bool hasSeparateInputsAndOutputs() const override { return false; }
    juce::AudioIODevice* createDevice(const juce::String&, const juce::String&) override { return new SilentDevice(); }
};

class LoopTempoTests final : public juce::UnitTest
{
public:
    LoopTempoTests() : UnitTest("Free loops: tempo and bars from the playing", "DAW") {}

    void runTest() override
    {
        beginTest("A loop is counted in whole bars at a usual tempo");
        {
            expect(looptempo::counts(8.0, 4, 4).front() == looptempo::Count { 4, 120.0 });
            expect(looptempo::counts(2.0, 4, 4).front() == looptempo::Count { 1, 120.0 });
            expect(looptempo::counts(16.0, 4, 4).front() == looptempo::Count { 8, 120.0 });
            expect(looptempo::counts(6.0, 3, 4).front() == looptempo::Count { 4, 120.0 });
            expectWithinAbsoluteError(looptempo::counts(5.0, 4, 4).front().bpm, 96.0, 1.0e-9);
            // The other ways to count stay on offer.
            const auto all = looptempo::counts(8.0, 4, 4);
            expect(std::find(all.begin(), all.end(), looptempo::Count { 2, 60.0 }) != all.end());
            // Twelve seconds: four bars at 80 - unless the playing has a pulse of 120.
            expectEquals(looptempo::counts(12.0, 4, 4).front().bars, 4);
            expectEquals(looptempo::counts(12.0, 4, 4, 0.5).front().bars, 6);
            // Far too long or short for any count in range: the nearest one, never nothing.
            expect(! looptempo::counts(0.4, 4, 4).empty());
            expect(! looptempo::counts(900.0, 4, 4).empty());
            expectWithinAbsoluteError(looptempo::tempoFor(384000, rate, 4, 4, 4), 120.0, 1.0e-9);
            expectWithinAbsoluteError(looptempo::tempoFor(288000, rate, 2, 6, 8), 60.0, 1.0e-9);
        }

        beginTest("Played into the stop: the loop is what was pressed");
        {
            // Sixteen ringing notes from the first sample, stopped on the next "one" (as with a foot switch).
            const auto audio = recording(8.0, [](auto& buffer) { for (int beat = 0; beat < 16; ++beat) pluck(buffer, beat * 0.5, 1.2); });
            const auto loop = looptempo::analyse(*audio, 0, audio->length(), 4, 4);
            expectEquals(loop.start, static_cast<juce::int64>(0));
            expectEquals(loop.length, audio->length());
            expect(! loop.pulse);
            expect(loop.counts.front() == looptempo::Count { 4, 120.0 });
        }

        beginTest("Started late and stopped late: whole bars of the pulse, from the first note");
        {
            // 1.3 s to get the hand to the guitar, four bars at 120, 1.7 s until the stop is pressed.
            const auto audio = recording(11.0, [](auto& buffer) { for (int beat = 0; beat < 16; ++beat) pluck(buffer, 1.3 + beat * 0.5, 0.12); });
            const auto loop = looptempo::analyse(*audio, 0, audio->length(), 4, 4);
            expect(loop.pulse);
            expectWithinAbsoluteError(secondsOf(loop.start), 1.3, 0.03);
            expectWithinAbsoluteError(secondsOf(loop.length), 8.0, 0.03);
            expectEquals(loop.counts.front().bars, 4);
            expectWithinAbsoluteError(loop.counts.front().bpm, 120.0, 0.5);
            // The latency of the recording lies before "from": the result does not depend on it.
            const auto later = looptempo::analyse(*audio, 4800, audio->length(), 4, 4);
            expectWithinAbsoluteError(secondsOf(later.start), 1.3, 0.03);
            expectWithinAbsoluteError(secondsOf(later.length), 8.0, 0.03);
        }

        beginTest("The last note may be the one of the next round, or ring for a whole bar");
        {
            const auto landing = recording(10.4, [](auto& buffer) { for (int beat = 0; beat <= 16; ++beat) pluck(buffer, 0.9 + beat * 0.5, 0.12); });
            const auto first = looptempo::analyse(*landing, 0, landing->length(), 4, 4);
            expectWithinAbsoluteError(secondsOf(first.length), 8.0, 0.03);
            // Three bars of eighths, then one chord over the fourth bar; stopped after it has faded.
            const auto ringing = recording(10.5, [](auto& buffer)
            {
                for (int eighth = 0; eighth < 24; ++eighth) pluck(buffer, 0.9 + eighth * 0.25, 0.08);
                pluck(buffer, 0.9 + 6.0, 0.5);
            });
            const auto second = looptempo::analyse(*ringing, 0, ringing->length(), 4, 4);
            expectWithinAbsoluteError(secondsOf(second.length), 8.0, 0.03);
            expectEquals(second.counts.front().bars, 4);
        }

        beginTest("Human timing at an odd tempo");
        {
            // Two bars at 92 BPM, every note up to 15 ms early or late, some left out.
            const auto beat = 60.0 / 92.0;
            std::mt19937 random(3);
            std::uniform_real_distribution<double> jitter(-0.015, 0.015);
            const auto audio = recording(0.9 + beat * 8.0 + 1.0, [&](auto& buffer)
            {
                for (int eighth = 0; eighth < 16; ++eighth)
                    if (eighth != 5 && eighth != 11)
                        pluck(buffer, 0.9 + eighth * beat * 0.5 + (eighth == 0 ? 0.0 : jitter(random)), 0.1, eighth % 2 == 0 ? 0.5f : 0.3f);
            });
            const auto loop = looptempo::analyse(*audio, 0, audio->length(), 4, 4);
            expect(loop.pulse);
            expectWithinAbsoluteError(secondsOf(loop.length), beat * 8.0, 0.04);
            expectEquals(loop.counts.front().bars, 2);
            expectWithinAbsoluteError(loop.counts.front().bpm, 92.0, 1.0);
        }

        beginTest("Three-four time is counted in the time signature set");
        {
            const auto audio = recording(8.5, [](auto& buffer) { for (int beat = 0; beat < 12; ++beat) pluck(buffer, 1.0 + beat * 0.5, 0.12, beat % 3 == 0 ? 0.6f : 0.35f); });
            const auto loop = looptempo::analyse(*audio, 0, audio->length(), 3, 4);
            expectWithinAbsoluteError(secondsOf(loop.length), 6.0, 0.03);
            expectEquals(loop.counts.front().bars, 4);
            expectWithinAbsoluteError(loop.counts.front().bpm, 120.0, 0.5);
        }

        beginTest("Without a pulse: to the stop, or to the end of the sound after a long silence");
        {
            const auto swell = [](auto& buffer)
            {
                for (int i = 0; i < static_cast<int>(3.0 * rate); ++i)
                    buffer.addSample(0, static_cast<int>(0.5 * rate) + i, 0.4f * static_cast<float>(std::sin(juce::MathConstants<double>::pi * i / (3.0 * rate))
                                                                                                          * std::sin(juce::MathConstants<double>::twoPi * 110.0 * i / rate)));
            };
            const auto soon = looptempo::analyse(*recording(4.0, swell), 0, static_cast<juce::int64>(4.0 * rate), 4, 4);
            expect(! soon.pulse);
            expectWithinAbsoluteError(secondsOf(soon.start + soon.length), 4.0, 0.001);
            const auto late = looptempo::analyse(*recording(7.0, swell), 0, static_cast<juce::int64>(7.0 * rate), 4, 4);
            expect(secondsOf(late.start) > 0.4 && secondsOf(late.start) < 0.9);
            expect(secondsOf(late.start + late.length) > 3.0 && secondsOf(late.start + late.length) < 3.6);
            // Nothing played at all: from the press to the stop.
            const auto silence = looptempo::analyse(*recording(3.0, [](auto&) {}), 0, static_cast<juce::int64>(3.0 * rate), 4, 4);
            expectEquals(silence.length, static_cast<juce::int64>(3.0 * rate));
            expect(! silence.counts.empty());
        }
    }
};

LoopTempoTests loopTempoTests;

class LoopEditTests final : public juce::UnitTest
{
public:
    LoopEditTests() : UnitTest("Loop editing: repeat, tempo from the loop, the first loop", "DAW") {}

    static AudioDataPtr silence(int length)
    {
        auto data = std::make_shared<AudioData>();
        data->sampleRate = rate;
        data->samples.setSize(1, length);
        data->samples.clear();
        data->computePeaks();
        return data;
    }

    void runTest() override
    {
        beginTest("Repeating sets copies behind, several clips as one block");
        {
            ArrangementState state;
            edit::addTrack(state, edit::makeTrack(state, "A"));
            edit::addTrack(state, edit::makeTrack(state, "B"));
            auto first = edit::makeClip({}, silence(1000), 2000);
            const auto one = edit::insert(state, first, 0);
            auto other = edit::makeClip({}, silence(600), 2600);
            const auto two = edit::insert(state, other, 1);
            const auto single = edit::repeat(state, { one }, 3);
            expectEquals(static_cast<int>(single.size()), 3);
            expectEquals(static_cast<int>(state.tracks[0].clips.size()), 4);
            for (int index = 0; index < 4; ++index)
                expectEquals(state.tracks[0].clips[static_cast<size_t>(index)].start, static_cast<juce::int64>(2000 + index * 1000));
            expect(edit::repeat(state, { one }, 0).empty());
            // Two clips: the block from the first start to the last end (2000 ... 3200) repeats.
            ArrangementState block;
            edit::addTrack(block, edit::makeTrack(block, "A"));
            edit::addTrack(block, edit::makeTrack(block, "B"));
            const auto a = edit::insert(block, first, 0);
            const auto b = edit::insert(block, other, 1);
            juce::ignoreUnused(two);
            expectEquals(static_cast<int>(edit::repeat(block, { a, b }, 2).size()), 4);
            expectEquals(block.tracks[0].clips[2].start, static_cast<juce::int64>(2000 + 2 * 1200));
            expectEquals(block.tracks[1].clips[1].start, static_cast<juce::int64>(2600 + 1200));
            expect(block.tracks[0].clips[1].id != a);
        }

        beginTest("The loop sets the tempo and the grid moves onto it");
        {
            ArrangementState state;
            state.sampleRate = rate;
            edit::addTrack(state, edit::makeTrack(state, "A"));
            edit::insert(state, edit::makeClip({}, silence(220000), 10000), 0);
            state.loopStart = 10000;
            state.loopEnd = 230000;
            expect(! state.followsTempo() && ! state.isBlank());
            const auto shift = edit::fitTempoToLoop(state, 2, 4, 4);
            expect(shift.has_value());
            expectEquals(*shift, static_cast<juce::int64>(-10000));
            expectWithinAbsoluteError(state.bpm, rate * 60.0 * 4.0 / 110000.0, 1.0e-9);
            expectWithinAbsoluteError(TimeGrid::of(state).samplesPerBar(), 110000.0, 1.0e-6);
            expectEquals(state.tracks[0].clips[0].start, static_cast<juce::int64>(0));
            expectEquals(state.loopStart, static_cast<juce::int64>(0));
            expectEquals(state.loopEnd, static_cast<juce::int64>(220000));
            // Counted as four bars: twice the tempo, nothing moves.
            expectEquals(edit::fitTempoToLoop(state, 4, 4, 4).value_or(-1), static_cast<juce::int64>(0));
            expectWithinAbsoluteError(TimeGrid::of(state).samplesPerBar(), 55000.0, 1.0e-6);
            // A clip before the loop: everything moves right to the next bar line rather than before the start.
            ArrangementState early;
            early.sampleRate = rate;
            edit::addTrack(early, edit::makeTrack(early, "A"));
            edit::insert(early, edit::makeClip({}, silence(20000), 0), 0);
            early.loopStart = 30000;
            early.loopEnd = 250000;
            expectEquals(edit::fitTempoToLoop(early, 2, 4, 4).value_or(-1), static_cast<juce::int64>(80000));
            expectEquals(early.tracks[0].clips[0].start, static_cast<juce::int64>(80000));
            expectEquals(early.loopStart, static_cast<juce::int64>(110000));
            // Chords are counted in bars: there the tempo leads, the loop cannot set it.
            edit::setChord(early, 0.0, 1.0, "Am");
            expect(early.followsTempo());
            expect(! edit::fitTempoToLoop(early, 4, 4, 4).has_value());
            // Out of range.
            ArrangementState tiny;
            tiny.loopEnd = 1000;
            expect(! edit::fitTempoToLoop(tiny, 4, 4, 4).has_value());
        }

        beginTest("A tempo change keeps the loop on its bars, unless there is only audio");
        {
            ArrangementState state;
            state.sampleRate = rate;
            const auto bar = static_cast<juce::int64>(TimeGrid::of(state).samplesPerBar()); // 96000 at 120
            state.loopStart = 2 * bar;
            state.loopEnd = 6 * bar;
            auto before = TimeGrid::of(state);
            state.bpm = 60.0;
            edit::keepLoopOnGrid(state, before);
            expectEquals(state.loopStart, 4 * bar);
            expectEquals(state.loopEnd, 12 * bar);
            // Another time signature: the same bars.
            before = TimeGrid::of(state);
            state.beatsPerBar = 3;
            edit::keepLoopOnGrid(state, before);
            expectEquals(state.loopStart, static_cast<juce::int64>(std::llround(2.0 * TimeGrid::of(state).samplesPerBar())));
            expectEquals(state.loopEnd, static_cast<juce::int64>(std::llround(6.0 * TimeGrid::of(state).samplesPerBar())));
            // Half a bar in: the loop keeps its quarter notes.
            state.beatsPerBar = 4;
            state.bpm = 120.0;
            state.loopStart = bar / 2;
            state.loopEnd = bar / 2 + bar;
            before = TimeGrid::of(state);
            state.bpm = 240.0;
            edit::keepLoopOnGrid(state, before);
            expectEquals(state.loopStart, bar / 4);
            expectEquals(state.loopEnd, bar / 4 + bar / 2);
            // Only audio: the loop stays on what it plays.
            edit::addTrack(state, edit::makeTrack(state, "A"));
            edit::insert(state, edit::makeClip({}, silence(1000), 0), 0);
            before = TimeGrid::of(state);
            state.bpm = 120.0;
            edit::keepLoopOnGrid(state, before);
            expectEquals(state.loopStart, bar / 4);
        }

        beginTest("A free recording becomes the first loop");
        {
            ArrangementState state;
            state.sampleRate = rate;
            edit::addTrack(state, edit::makeTrack(state, "A"));
            edit::addTrack(state, edit::makeTrack(state, "B"));
            expect(state.isBlank());
            const auto source = silence(500000), shortSource = silence(300000);
            const auto start = edit::placeFreeLoop(state, { { 0, {}, source, 62400, "A Loop" }, { 1, {}, shortSource, 60000, "B Loop" } }, 384000, 4, 100);
            expectEquals(start, static_cast<juce::int64>(0));
            expectWithinAbsoluteError(state.bpm, 120.0, 1.0e-9);
            expect(state.loopEnabled);
            expectEquals(state.loopStart, static_cast<juce::int64>(0));
            expectEquals(state.loopEnd, static_cast<juce::int64>(384000));
            const auto& clip = state.tracks[0].clips[0];
            expectEquals(clip.start, static_cast<juce::int64>(0));
            expectEquals(clip.length, static_cast<juce::int64>(384000));
            expectWithinAbsoluteError(clip.offset, 62400.0, 1.0e-9);
            expect(clip.fadeIn > 0 && clip.fadeOut > 0);
            // The second take ends before the loop does: its clip is shorter, the loop is not.
            expectEquals(state.tracks[1].clips[0].length, static_cast<juce::int64>(240000));
            expect(! state.isBlank() && ! state.followsTempo());
            // Recorded from further in: the loop starts on the bar line before.
            ArrangementState later;
            later.sampleRate = rate;
            edit::addTrack(later, edit::makeTrack(later, "A"));
            expectEquals(edit::placeFreeLoop(later, { { 0, {}, source, 0, "A" } }, 384000, 4, 200000), static_cast<juce::int64>(192000));
        }

        beginTest("The loop is not part of the history, unless the step itself moves it");
        {
            const juce::ScopedJuceInitialiser_GUI gui;
            juce::AudioDeviceManager devices;
            ArrangementEngine engine;
            ArrangementController controller(engine, devices, [] { return 0; });
            expect(controller.isTempoFree());
            controller.perform("Clip", [](ArrangementState& state) { edit::insert(state, edit::makeClip({}, silence(220000), 10000), 0); });
            expect(! controller.isTempoFree());
            controller.setLoop(true, 10000, 230000);
            controller.perform("Clip 2", [](ArrangementState& state) { edit::insert(state, edit::makeClip({}, silence(1000), 400000), 0); });
            controller.setLoop(true, 20000, 120000);
            expect(controller.undo());
            expectEquals(controller.state().loopStart, static_cast<juce::int64>(20000)); // the loop stays where it was put last
            expectEquals(static_cast<int>(controller.state().tracks[0].clips.size()), 1);
            expect(controller.redo());
            expectEquals(controller.state().loopEnd, static_cast<juce::int64>(120000));
            expect(controller.undo());

            // Moving, halving and doubling.
            controller.setLoop(true, 10000, 230000);
            controller.shiftLoop(1);
            expectEquals(controller.state().loopStart, static_cast<juce::int64>(230000));
            controller.shiftLoop(-1);
            controller.shiftLoop(-1); // would start before the song: stays
            expectEquals(controller.state().loopStart, static_cast<juce::int64>(10000));
            controller.scaleLoop(0.5);
            expectEquals(controller.state().loopEnd, static_cast<juce::int64>(120000));
            controller.scaleLoop(2.0);
            expectEquals(controller.state().loopEnd, static_cast<juce::int64>(230000));

            // The tempo from the loop moves clips and loop together; undo takes both back.
            expect(! controller.loopCounts().empty());
            expect(controller.fitTempoToLoop(2));
            expectEquals(controller.state().loopStart, static_cast<juce::int64>(0));
            expectEquals(controller.state().tracks[0].clips[0].start, static_cast<juce::int64>(0));
            expect(controller.undo());
            expectEquals(controller.state().loopStart, static_cast<juce::int64>(10000));
            expectEquals(controller.state().tracks[0].clips[0].start, static_cast<juce::int64>(10000));
            expectWithinAbsoluteError(controller.state().bpm, 120.0, 1.0e-9);

            // With chords the tempo leads: no counts on offer, and a new tempo keeps the loop on its bars.
            controller.perform("Chord", [](ArrangementState& state) { edit::setChord(state, 0.0, 1.0, "Am"); });
            expect(controller.loopCounts().empty());
            expect(! controller.fitTempoToLoop(4));
            controller.setLoop(true, 96000, 192000);
            controller.setTempo(60.0, 4, 4);
            expectEquals(controller.state().loopStart, static_cast<juce::int64>(192000));
            expectEquals(controller.state().loopEnd, static_cast<juce::int64>(384000));
            expect(controller.undo());
            expectEquals(controller.state().loopStart, static_cast<juce::int64>(96000));
        }
    }
};

LoopEditTests loopEditTests;

class FreeRecordingTests final : public juce::UnitTest
{
public:
    FreeRecordingTests() : UnitTest("Free recording: from REC to the first loop", "DAW") {}

    void runTest() override
    {
        beginTest("Without click and tempo the first recording sets tempo, bars and loop");
        const juce::ScopedJuceInitialiser_GUI gui;
        juce::AudioDeviceManager devices;
        devices.addAudioDeviceType(std::make_unique<SilentDeviceType>());
        devices.setCurrentAudioDeviceType("Silent", true);
        juce::AudioDeviceManager::AudioDeviceSetup setup;
        setup.outputDeviceName = setup.inputDeviceName = "Silent";
        setup.sampleRate = rate;
        setup.bufferSize = 256;
        const auto opened = devices.setAudioDeviceSetup(setup, true);
        expect(opened.isEmpty() && devices.getCurrentAudioDevice() != nullptr, opened);
        if (devices.getCurrentAudioDevice() == nullptr)
            return;

        constexpr int block = 256;
        ArrangementEngine engine;
        engine.prepare(rate, block);
        ArrangementController controller(engine, devices, [] { return 0; });
        const auto folder = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("JamFoundryLoop-" + juce::Uuid().toString());
        expect(controller.saveAs(folder.getChildFile("Loop.tonproj")).wasOk());
        juce::StringArray messages;
        controller.onMessage = [&messages](const juce::String& message) { messages.add(message); };
        int foundBars = 0;
        controller.onFreeLoop = [&foundBars](int bars, double) { foundBars = bars; };
        controller.modify([](ArrangementState& state) { state.tracks[1].armed = true; }); // "DI / Mikro", device input 1
        controller.setCountIn(true); // a bar at 120 would be counted in - not in free tempo
        expect(controller.isTempoFree());

        // A second to get the hand to the guitar, two bars at 100 BPM, stopped 1.2 s after the last note.
        const auto beat = 0.6;
        const auto played = recording(1.0 + 8.0 * beat + 1.2, [beat](auto& buffer) { for (int index = 0; index < 8; ++index) pluck(buffer, 1.0 + index * beat, 0.12); });
        const auto play = [&]
        {
            juce::AudioBuffer<float> out(2, block);
            for (int at = 0; at + block <= static_cast<int>(played->length()); at += block)
            {
                const float* inputs[] { played->samples.getReadPointer(0, at) };
                out.clear();
                engine.process(inputs, 1, nullptr, nullptr, out.getWritePointer(0), out.getWritePointer(1), block);
                if ((at / block) % 32 == 31)
                    juce::Thread::sleep(5); // far faster than real time: give the disk writer a moment
            }
        };
        const auto waitFor = [](const std::function<bool()>& done)
        {
            for (int round = 0; round < 400 && ! done(); ++round)
                juce::MessageManager::getInstance()->runDispatchLoopUntil(20);
        };

        controller.toggleRecord(1);
        expect(controller.isRecordingFree());
        expectEquals(engine.position(), static_cast<juce::int64>(0)); // no count-in
        controller.setLoop(true, 0, 96000); // ignored while recording
        expect(! controller.state().hasLoop());
        play();
        controller.toggleRecord(1); // REC again closes the loop; the transport runs on
        expect(engine.isPlaying() && ! engine.isRecording());
        waitFor([&] { return ! controller.state().isBlank(); });

        const auto& state = controller.state();
        expect(! state.isBlank(), messages.joinIntoString(" | "));
        expect(! messages.joinIntoString(" | ").contains("Warnung"), messages.joinIntoString(" | "));
        expectEquals(foundBars, 2);
        expectWithinAbsoluteError(state.bpm, 100.0, 1.0);
        expect(state.loopEnabled);
        expectEquals(state.loopStart, static_cast<juce::int64>(0));
        expectWithinAbsoluteError(secondsOf(state.loopEnd), 8.0 * beat, 0.04);
        expectEquals(static_cast<int>(state.tracks[1].clips.size()), 1);
        if (! state.tracks[1].clips.empty())
        {
            const auto& clip = state.tracks[1].clips[0];
            expectEquals(clip.start, static_cast<juce::int64>(0));
            expectEquals(clip.length, state.loopEnd);
            expectWithinAbsoluteError(clip.offset / rate, 1.0, 0.03); // the silence before the first note is cut off
        }
        expectEquals(engine.position(), static_cast<juce::int64>(0)); // the loop plays from its start
        expect(! controller.isTempoFree());
        expectEquals(TimelineBars(state), 2.0);

        // The loop can be counted otherwise: as four bars the tempo doubles, nothing moves.
        expect(controller.fitTempoToLoop(4));
        expectWithinAbsoluteError(controller.state().bpm, 200.0, 2.0);
        expectEquals(controller.state().tracks[1].clips[0].start, static_cast<juce::int64>(0));
        expect(controller.undo());

        // Undo takes the loop, its clip and the tempo back: free again.
        controller.stop();
        expect(controller.undo());
        expect(controller.state().isBlank());
        expect(! controller.state().loopEnabled);
        expectWithinAbsoluteError(controller.state().bpm, 120.0, 1.0e-9);
        expect(controller.isTempoFree());

        // A typed tempo is kept (until that is undone), and so is the tempo while the click is on.
        controller.setTempo(90.0, 4, 4);
        expect(! controller.isTempoFree());
        expect(controller.undo());
        expect(controller.isTempoFree());
        engine.setMetronome(true);
        expect(! controller.isTempoFree());
        engine.setPosition(0);
        controller.toggleRecord(1);
        expect(! controller.isRecordingFree());
        expectEquals(engine.position(), static_cast<juce::int64>(-96000)); // one bar of count-in
        play();
        controller.stop();
        waitFor([&] { return ! controller.state().isBlank(); });
        expectWithinAbsoluteError(controller.state().bpm, 120.0, 1.0e-9);
        expect(! controller.state().loopEnabled);
        expectEquals(static_cast<int>(controller.state().tracks[1].clips.size()), 1);
        folder.deleteRecursively();
    }

    static double TimelineBars(const ArrangementState& state)
    {
        return std::round(static_cast<double>(state.loopEnd - state.loopStart) / TimeGrid::of(state).samplesPerBar() * 1000.0) / 1000.0;
    }
};

FreeRecordingTests freeRecordingTests;

// A chain that halves the signal, counts its calls and can be slowed down.
struct CountingChain final : TrackProcessor
{
    void prepare(double, int) override {}
    void process(float* mono, float* left, float* right, int numSamples) noexcept override
    {
        ++calls;
        if (const auto wait = delayMs.load(); wait > 0)
            juce::Thread::sleep(wait);
        for (int sample = 0; sample < numSamples; ++sample)
            left[sample] = right[sample] = mono[sample] * 0.5f;
    }
    int latencySamples() const override { return 0; }
    std::atomic<int> calls { 0 };
    static inline std::atomic<int> delayMs { 0 };
};

class AutoFreezeTests final : public juce::UnitTest
{
public:
    AutoFreezeTests() : UnitTest("Automatic freeze: recordings rest frozen", "DAW") {}

    void runTest() override
    {
        beginTest("A recording through a chain is frozen as it is recorded, keeps its dry original and stays editable");
        const juce::ScopedJuceInitialiser_GUI gui;
        juce::AudioDeviceManager devices;
        devices.addAudioDeviceType(std::make_unique<SilentDeviceType>());
        devices.setCurrentAudioDeviceType("Silent", true);
        juce::AudioDeviceManager::AudioDeviceSetup setup;
        setup.outputDeviceName = setup.inputDeviceName = "Silent";
        setup.sampleRate = rate;
        setup.bufferSize = 256;
        const auto opened = devices.setAudioDeviceSetup(setup, true);
        expect(opened.isEmpty() && devices.getCurrentAudioDevice() != nullptr, opened);
        if (devices.getCurrentAudioDevice() == nullptr)
            return;

        constexpr int block = 256;
        ArrangementEngine engine;
        engine.prepare(rate, block);
        ArrangementController controller(engine, devices, [] { return 0; });
        const auto folder = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("JamFoundryFreeze-" + juce::Uuid().toString());
        expect(controller.saveAs(folder.getChildFile("Freeze.tonproj")).wasOk());
        juce::StringArray messages;
        controller.onMessage = [&messages](const juce::String& message) { messages.add(message); };
        controller.setAutoFreezeDelayMs(100);
        controller.setCountIn(false);
        controller.setTempo(120.0, 4, 4); // a typed tempo: no free recording
        CountingChain::delayMs = 0;
        std::vector<std::shared_ptr<CountingChain>> chains;
        controller.setTrackFxHandlers([&chains] { chains.push_back(std::make_shared<CountingChain>()); return chains.back(); },
                                      [](TrackProcessor&, const juce::ValueTree&) {});
        const auto id = controller.state().tracks[1].id; // "DI / Mikro", device input 1
        controller.setTrackFx(id, juce::ValueTree("Sound"), true, false);
        expect(chains.size() == 1);
        if (chains.empty())
            return;
        auto& chain = *chains.front();
        const auto track = [&]() -> const Track& { return *controller.state().findTrack(id); };
        const auto freezeFiles = [&] { return folder.getChildFile("Audio/Freeze").findChildFiles(juce::File::findFiles, false, "*.wav"); };

        const auto played = recording(1.5, [](auto& buffer) { for (int index = 0; index < 4; ++index) pluck(buffer, 0.1 + index * 0.3, 0.12); });
        const auto run = [&](bool withInput)
        {
            juce::AudioBuffer<float> out(2, block);
            float peak = 0.0f;
            for (int at = 0; at + block <= static_cast<int>(played->length()); at += block)
            {
                const float* inputs[] { played->samples.getReadPointer(0, at) };
                out.clear();
                engine.process(inputs, withInput ? 1 : 0, nullptr, nullptr, out.getWritePointer(0), out.getWritePointer(1), block);
                peak = std::max(peak, out.getMagnitude(0, block));
                if ((at / block) % 32 == 31)
                    juce::Thread::sleep(5); // far faster than real time: give the disk writer a moment
            }
            return peak;
        };
        const auto waitFor = [](const std::function<bool()>& done)
        {
            for (int round = 0; round < 500 && ! done(); ++round)
                juce::MessageManager::getInstance()->runDispatchLoopUntil(20);
            return done();
        };

        // REC with no track armed takes the selected one - and lets go of it again.
        controller.toggleRecord(1);
        expect(engine.isRecording() && track().armed);
        const auto recordCalls = chain.calls.load();
        run(true);
        controller.stop();
        expectGreaterThan(chain.calls.load(), recordCalls); // heard through the chain while it records
        expect(! track().armed);
        expect(waitFor([&] { return ! track().clips.empty(); }), messages.joinIntoString(" | "));
        if (track().clips.empty())
            return;

        // What was heard is the recording, frozen from the start: no render, no waiting.
        // The dry original lies beside it.
        const auto printFile = track().clips[0].file;
        const auto dryFile = track().clips[0].dryFile;
        expect(track().clips.size() == 1 && track().clips[0].hasOriginal() && printFile.existsAsFile() && dryFile.existsAsFile() && printFile != dryFile);
        expect(track().clips[0].source != nullptr && track().clips[0].source->numChannels() == 2);
        expect(controller.isTrackFrozen(id) && track().restsOnPrints() && ! track().originals && ! track().keepLive);
        expect(track().recordedSound.isValid() && track().fx->enabled.load());
        expectEquals(freezeFiles().size(), 0);

        // Playback plays the recording: the chain rests.
        auto calls = chain.calls.load();
        controller.togglePlay();
        const auto printPeak = run(false);
        controller.stop();
        expectGreaterThan(printPeak, 0.01f);
        expectEquals(chain.calls.load(), calls);
        juce::MessageManager::getInstance()->runDispatchLoopUntil(400); // and no render starts while the transport rests
        expect(! controller.isFreezing(id));
        expectEquals(freezeFiles().size(), 0);

        // One undo takes the take away, redo brings it back frozen.
        expect(controller.undo());
        expect(track().clips.empty());
        expect(controller.redo());
        expect(controller.isTrackFrozen(id));

        // Armed, the input is still heard through the chain.
        controller.modify([&](ArrangementState& state) { state.findTrack(id)->armed = true; });
        calls = chain.calls.load();
        run(true);
        expectGreaterThan(chain.calls.load(), calls);
        controller.modify([&](ArrangementState& state) { state.findTrack(id)->armed = false; });

        // Thawed, the dry original plays through the chain - and sounds like the recording.
        controller.unfreezeTrack(id);
        expect(track().originals && track().keepLive && ! controller.isTrackFrozen(id), messages.joinIntoString(" | "));
        expect(waitFor([&] { return track().clips[0].dry != nullptr; }), messages.joinIntoString(" | "));
        calls = chain.calls.load();
        controller.togglePlay();
        const auto livePeak = run(false);
        controller.stop();
        expectGreaterThan(chain.calls.load(), calls);
        expectWithinAbsoluteError(livePeak, printPeak, 0.02f);

        // Thawing is an undo step: back on the recording the chain rests again.
        expect(controller.undo());
        expect(controller.isTrackFrozen(id));
        calls = chain.calls.load();
        controller.togglePlay();
        expectWithinAbsoluteError(run(false), printPeak, 0.02f);
        controller.stop();
        expectEquals(chain.calls.load(), calls);
        expect(controller.redo());
        expect(track().originals && ! controller.isTrackFrozen(id));

        // Frozen again unchanged, the track simply plays the recording again.
        controller.freezeTrack(id);
        expect(controller.isTrackFrozen(id) && track().restsOnPrints() && ! track().keepLive && ! controller.isFreezing(id));
        expect(track().clips[0].dry == nullptr); // the original rests on disk
        expectEquals(freezeFiles().size(), 0);

        // With a changed chain, freezing renders the originals through it.
        controller.unfreezeTrack(id);
        auto changed = juce::ValueTree("Sound");
        changed.setProperty("gain", 3, nullptr);
        controller.setTrackFx(id, changed, true, false);
        expect(waitFor([&] { return track().clips[0].dry != nullptr; }));
        controller.freezeTrack(id);
        expect(waitFor([&] { return track().isFrozen(controller.state()); }), messages.joinIntoString(" | "));
        expect(track().originals && ! track().keepLive && track().clips[0].file == printFile);
        expectEquals(freezeFiles().size(), 1);
        calls = chain.calls.load();
        controller.togglePlay();
        expectGreaterThan(run(false), 0.01f);
        controller.stop();
        expectEquals(chain.calls.load(), calls);

        // Recording on the frozen track needs no thawing: it runs live while it records and is frozen anew.
        engine.setPosition(0);
        const auto firstRender = track().frozen != nullptr ? track().frozen->file : juce::File();
        controller.toggleRecord(1);
        expect(engine.isRecording());
        run(true);
        controller.stop();
        expectGreaterThan(chain.calls.load(), calls);
        expect(waitFor([&] { return ! track().clips.empty() && track().clips[0].file != printFile; }), messages.joinIntoString(" | "));
        expect(track().clips[0].hasOriginal());
        expect(waitFor([&] { return track().isFrozen(controller.state()) && track().frozen->file != firstRender; }), messages.joinIntoString(" | "));
        expect(! firstRender.existsAsFile()); // the render it replaced is gone
        expectEquals(freezeFiles().size(), 1);

        // An edit thaws; the new freeze gives way the moment playback starts and comes back afterwards.
        CountingChain::delayMs = 2;
        changed.setProperty("gain", 4, nullptr);
        controller.setTrackFx(id, changed, true, false);
        expect(! controller.isTrackFrozen(id));
        expect(waitFor([&] { return controller.isFreezing(id); }));
        controller.togglePlay();
        expect(engine.isPlaying() && ! controller.isFreezing(id) && ! controller.isTrackFrozen(id));
        expect(engine.currentSnapshot()->tracks[1].processor != nullptr); // the chain is back before the first block
        expectEquals(freezeFiles().size(), 1);                             // the broken-off render left no file
        CountingChain::delayMs = 0;
        expectGreaterThan(run(false), 0.01f);
        controller.stop();
        expect(waitFor([&] { return controller.isTrackFrozen(id); }), messages.joinIntoString(" | "));
        expectEquals(freezeFiles().size(), 1);

        // Thawed by hand, the track stays live until it is frozen by hand.
        controller.unfreezeTrack(id);
        expect(track().keepLive && ! controller.isTrackFrozen(id));
        juce::MessageManager::getInstance()->runDispatchLoopUntil(600);
        expect(! controller.isTrackFrozen(id) && ! controller.isFreezing(id));
        controller.freezeTrack(id);
        expect(waitFor([&] { return controller.isTrackFrozen(id); }), messages.joinIntoString(" | "));
        expect(! track().keepLive);

        // Saved and opened again, the recording still rests beside its original.
        expect(controller.save().wasOk());
        expect(controller.openProject(folder.getChildFile("Freeze.tonproj")).wasOk());
        expect(track().clips.size() == 1 && track().clips[0].hasOriginal() && track().clips[0].dryFile.existsAsFile());
        expect(track().originals && track().recordedSound.isValid());
        expect(waitFor([&] { return controller.isTrackFrozen(id); }), messages.joinIntoString(" | "));

        // Switched off, nothing freezes by itself, and a recording is the dry take as before.
        controller.setAutoFreeze(false);
        controller.setTrackFx(id, juce::ValueTree("Sound"), true, false);
        juce::MessageManager::getInstance()->runDispatchLoopUntil(600);
        expect(! controller.isTrackFrozen(id) && ! controller.isFreezing(id));
        engine.setPosition(0);
        const auto before = track().clips[0].file;
        controller.toggleRecord(1);
        run(true);
        controller.stop();
        expect(waitFor([&] { return ! track().clips.empty() && track().clips[0].file != before && track().clips[0].source != nullptr; }), messages.joinIntoString(" | "));
        expect(! track().clips[0].hasOriginal() && track().clips[0].source != nullptr && track().clips[0].source->numChannels() == 1);
        folder.deleteRecursively();

        rigRecording();
    }

    // The usual recording: the live rig on a Rig track.
    void rigRecording()
    {
        beginTest("A recording of the rig keeps the dry guitar and the rig's sound; thawed, the track plays them");
        juce::AudioDeviceManager devices;
        devices.addAudioDeviceType(std::make_unique<SilentDeviceType>());
        devices.setCurrentAudioDeviceType("Silent", true);
        juce::AudioDeviceManager::AudioDeviceSetup setup;
        setup.outputDeviceName = setup.inputDeviceName = "Silent";
        setup.sampleRate = rate;
        setup.bufferSize = 256;
        devices.setAudioDeviceSetup(setup, true);
        if (devices.getCurrentAudioDevice() == nullptr)
            return;

        constexpr int block = 256;
        ArrangementEngine engine;
        engine.prepare(rate, block);
        ArrangementController controller(engine, devices, [] { return 0; });
        const auto folder = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("JamFoundryRig-" + juce::Uuid().toString());
        expect(controller.saveAs(folder.getChildFile("Rig.tonproj")).wasOk());
        juce::StringArray messages;
        controller.onMessage = [&messages](const juce::String& message) { messages.add(message); };
        controller.setAutoFreezeDelayMs(100);
        controller.setCountIn(false);
        controller.setTempo(120.0, 4, 4);
        CountingChain::delayMs = 0;
        std::vector<std::shared_ptr<CountingChain>> chains;
        juce::StringArray configured;
        controller.setTrackFxHandlers([&chains] { chains.push_back(std::make_shared<CountingChain>()); return chains.back(); },
                                      [&configured](TrackProcessor&, const juce::ValueTree& settings) { configured.add(settings.getProperty("amp").toString()); });
        controller.setRigSound([]
        {
            juce::ValueTree sound("Sound");
            sound.setProperty("amp", "Plexi", nullptr);
            return sound;
        });
        const auto id = controller.state().tracks[0].id; // "Gitarre (Rig)"
        expect(controller.state().tracks[0].inputChannel < 0);
        const auto track = [&]() -> const Track& { return *controller.state().findTrack(id); };
        const auto freezeFiles = [&] { return folder.getChildFile("Audio/Freeze").findChildFiles(juce::File::findFiles, false, "*.wav"); };

        // The "rig" doubles its input; the track chain (CountingChain) halves.
        const auto played = recording(1.5, [](auto& buffer) { for (int index = 0; index < 4; ++index) pluck(buffer, 0.1 + index * 0.3, 0.12); });
        const auto run = [&]
        {
            juce::AudioBuffer<float> out(2, block), rig(2, block);
            float peak = 0.0f;
            for (int at = 0; at + block <= static_cast<int>(played->length()); at += block)
            {
                const auto* dry = played->samples.getReadPointer(0, at);
                for (int sample = 0; sample < block; ++sample)
                    rig.getWritePointer(0)[sample] = rig.getWritePointer(1)[sample] = 2.0f * dry[sample];
                out.clear();
                engine.setRigInput(dry);
                engine.process(nullptr, 0, rig.getReadPointer(0), rig.getReadPointer(1), out.getWritePointer(0), out.getWritePointer(1), block);
                engine.setRigInput(nullptr);
                peak = std::max(peak, out.getMagnitude(0, block));
                if ((at / block) % 32 == 31)
                    juce::Thread::sleep(5);
            }
            return peak;
        };
        const auto waitFor = [](const std::function<bool()>& done)
        {
            for (int round = 0; round < 500 && ! done(); ++round)
                juce::MessageManager::getInstance()->runDispatchLoopUntil(20);
            return done();
        };
        const auto play = [&]
        {
            engine.setPosition(0);
            controller.togglePlay();
            const auto peak = run();
            controller.stop();
            return peak;
        };

        controller.toggleRecord(0);
        expect(engine.isRecording());
        run();
        controller.stop();
        expect(waitFor([&] { return ! track().clips.empty(); }), messages.joinIntoString(" | "));
        if (track().clips.empty())
            return;
        const auto clip = [&]() -> const Clip& { return track().clips[0]; };
        expect(clip().hasOriginal() && clip().dryFile.existsAsFile() && clip().soundKey.isNotEmpty());
        expect(track().recordedSound.getProperty("amp").toString() == "Plexi");
        expect(controller.isTrackFrozen(id) && track().restsOnPrints() && ! track().fx->makesSound.load());
        expect(chains.empty()); // no chain: the recording plays as it is
        const auto printPeak = play();
        expectGreaterThan(printPeak, 0.02f);

        // Thawed: the rig's sound of the recording becomes the track's chain, the dry guitar plays through it.
        controller.unfreezeTrack(id);
        expect(chains.size() == 1 && configured.contains("Plexi"), messages.joinIntoString(" | "));
        if (chains.empty())
            return;
        auto& chain = *chains.front();
        expect(track().originals && track().keepLive && track().fx->makesSound.load() && track().fx->enabled.load() && ! controller.isTrackFrozen(id));
        expect(waitFor([&] { return clip().dry != nullptr; }), messages.joinIntoString(" | "));
        expect(clip().dry != nullptr && clip().dry->numChannels() == 1);
        auto calls = chain.calls.load();
        const auto livePeak = play();
        expectGreaterThan(chain.calls.load(), calls);
        expectWithinAbsoluteError(livePeak, printPeak / 4.0f, 0.02f); // the dry guitar (half the rig's level) through the halving chain

        // Undone, the recording plays again - never through the chain on top.
        expect(controller.undo());
        expect(controller.isTrackFrozen(id) && track().fx->enabled.load());
        calls = chain.calls.load();
        expectWithinAbsoluteError(play(), printPeak, 0.02f);
        expectEquals(chain.calls.load(), calls);
        expect(controller.redo());
        expect(! controller.isTrackFrozen(id));

        // Frozen again unchanged: the recording, no render.
        controller.freezeTrack(id);
        expect(controller.isTrackFrozen(id) && track().restsOnPrints() && ! controller.isFreezing(id));
        expectEquals(freezeFiles().size(), 0);
        calls = chain.calls.load();
        expectWithinAbsoluteError(play(), printPeak, 0.02f);
        expectEquals(chain.calls.load(), calls);

        // Re-amping reads the dry guitar, although the track rests on the recording.
        controller.setReampSource(id);
        expect(waitFor([&] { return clip().dry != nullptr; }));
        expect(engine.currentSnapshot()->tracks[0].clips.size() == 1 && engine.currentSnapshot()->tracks[0].clips[0].original == clip().dry.get());
        controller.setReampSource({});
        expect(engine.currentSnapshot()->tracks[0].clips.size() == 1 && engine.currentSnapshot()->tracks[0].clips[0].original == clip().source.get());

        // Saved and opened again, the track still knows what its chain is.
        expect(controller.save().wasOk());
        expect(controller.openProject(folder.getChildFile("Rig.tonproj")).wasOk());
        expect(track().clips.size() == 1 && clip().hasOriginal() && track().fx->makesSound.load() && track().restsOnPrints());
        expect(waitFor([&] { return clip().source != nullptr; }));
        expect(chains.size() == 2);
        calls = chains.back()->calls.load();
        expectWithinAbsoluteError(play(), printPeak, 0.02f);
        expectEquals(chains.back()->calls.load(), calls);

        // A Rig track with effects of its own on top of the recording keeps them: they play, and it is not thawed over them.
        const auto second = controller.addTrack("Gitarre 2", -1);
        const auto secondIndex = controller.state().trackIndex(second);
        controller.setTrackFx(second, juce::ValueTree("Sound"), true, false);
        auto& post = *chains.back();
        engine.setPosition(0);
        controller.toggleRecord(secondIndex);
        run();
        controller.stop();
        const auto other = [&]() -> const Track& { return *controller.state().findTrack(second); };
        expect(waitFor([&] { return ! other().clips.empty() && other().clips[0].source != nullptr; }), messages.joinIntoString(" | "));
        expect(other().restsOnPrints() && ! other().printsCarryChain());
        controller.modify([&](ArrangementState& state) { state.findTrack(id)->mixer->muted = true; });
        calls = post.calls.load();
        expectWithinAbsoluteError(play(), printPeak / 2.0f, 0.02f);
        expectGreaterThan(post.calls.load(), calls);
        messages.clear();
        controller.unfreezeTrack(second);
        expect(other().restsOnPrints() && ! other().originals && ! other().fx->makesSound.load());
        expect(messages.joinIntoString(" | ").contains("eigene Spur-Effekte"), messages.joinIntoString(" | "));
        folder.deleteRecursively();
    }
};

AutoFreezeTests autoFreezeTests;
} // namespace
