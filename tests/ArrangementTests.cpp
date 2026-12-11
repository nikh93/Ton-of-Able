#include <cmath>
#include <set>

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>

#include "../src/daw/Accompaniment.h"
#include "../src/daw/Arrangement.h"
#include "../src/daw/Harmony.h"
#include "../src/daw/DrumStyles.h"
#include "../src/daw/DawText.h"
#include "../src/daw/ArrangementEngine.h"
#include "../src/daw/AudioCodecs.h"
#include "../src/daw/Synth.h"
#include "../src/daw/TimeStretcher.h"
#include "../src/config/AppPaths.h"
#include "../src/audio/effects/GraphicEQProcessor.h"
#include "../src/audio/effects/LivePitchShifter.h"
#include "../src/presets/PresetManager.h"

namespace
{
using namespace daw;

AudioDataPtr makeRamp(int length, int channels = 1, double rate = 48000.0)
{
    auto data = std::make_shared<AudioData>();
    data->sampleRate = rate;
    data->samples.setSize(channels, length);
    for (int channel = 0; channel < channels; ++channel)
        for (int sample = 0; sample < length; ++sample)
            data->samples.setSample(channel, sample, static_cast<float>(sample) / static_cast<float>(length) * (channel == 0 ? 1.0f : -1.0f));
    data->computePeaks();
    return data;
}

AudioDataPtr makeSine(double frequency, int length, double rate = 48000.0)
{
    auto data = std::make_shared<AudioData>();
    data->sampleRate = rate;
    data->samples.setSize(1, length);
    for (int sample = 0; sample < length; ++sample)
        data->samples.setSample(0, sample, 0.5f * static_cast<float>(std::sin(2.0 * juce::MathConstants<double>::pi * frequency * sample / rate)));
    data->computePeaks();
    return data;
}

int zeroCrossings(const juce::AudioBuffer<float>& buffer, int from, int to)
{
    int crossings = 0;
    for (int sample = from + 1; sample < to; ++sample)
        if ((buffer.getSample(0, sample - 1) < 0.0f) != (buffer.getSample(0, sample) < 0.0f))
            ++crossings;
    return crossings;
}

ArrangementState stateWithClip(AudioDataPtr source, juce::int64 start, int tracks = 1)
{
    ArrangementState state;
    for (int index = 0; index < tracks; ++index)
        state.tracks.push_back(edit::makeTrack(state, "T" + juce::String(index)));
    edit::insert(state, edit::makeClip(juce::File::getCurrentWorkingDirectory().getChildFile("ramp.wav"), std::move(source), start), 0);
    return state;
}

class ArrangementEditTests final : public juce::UnitTest
{
public:
    ArrangementEditTests() : UnitTest("Arrangement editing", "DAW") {}

    void runTest() override
    {
        beginTest("Split keeps the audio aligned on the timeline");
        {
            auto state = stateWithClip(makeRamp(1000), 100);
            const auto id = state.tracks[0].clips[0].id;
            const auto right = edit::split(state, id, 400);
            expect(right.has_value());
            expectEquals(static_cast<int>(state.tracks[0].clips.size()), 2);
            const auto& a = state.tracks[0].clips[0];
            const auto& b = state.tracks[0].clips[1];
            expectEquals(a.length, juce::int64(300));
            expectEquals(b.start, juce::int64(400));
            expectEquals(b.length, juce::int64(700));
            expectWithinAbsoluteError(b.offset, 300.0, 1.0e-9);
            expect(! edit::split(state, id, 100).has_value());
        }

        beginTest("Trimming is limited by the source material");
        {
            auto state = stateWithClip(makeRamp(1000), 100);
            const auto id = state.tracks[0].clips[0].id;
            expect(edit::trimStart(state, id, 250));
            expectEquals(state.findClip(id)->start, juce::int64(250));
            expectWithinAbsoluteError(state.findClip(id)->offset, 150.0, 1.0e-9);
            expect(edit::trimStart(state, id, 0)); // cannot reveal audio before the file start
            expectEquals(state.findClip(id)->start, juce::int64(100));
            expectWithinAbsoluteError(state.findClip(id)->offset, 0.0, 1.0e-9);
            expect(edit::trimEnd(state, id, 5000));
            expectEquals(state.findClip(id)->end(), juce::int64(1100));
            expect(edit::trimEnd(state, id, 600));
            expectEquals(state.findClip(id)->length, juce::int64(500));
        }

        beginTest("Stretching an edge changes the ratio, not the material");
        {
            auto state = stateWithClip(makeRamp(1000), 0);
            const auto id = state.tracks[0].clips[0].id;
            expect(edit::stretchEnd(state, id, 1500));
            expectWithinAbsoluteError(state.findClip(id)->stretchRatio, 1.5, 1.0e-9);
            expectEquals(state.findClip(id)->length, juce::int64(1500));
            expect(edit::stretchStart(state, id, 500)); // end stays at 1500
            expectEquals(state.findClip(id)->end(), juce::int64(1500));
            expectWithinAbsoluteError(state.findClip(id)->stretchRatio, 1.0, 1.0e-9);
            expect(edit::stretchEnd(state, id, 100000));
            expectWithinAbsoluteError(state.findClip(id)->stretchRatio, edit::maximumRatio, 1.0e-9);
        }

        beginTest("Moved clips overwrite what lies underneath");
        {
            auto state = stateWithClip(makeRamp(1000), 0, 2);
            const auto longId = state.tracks[0].clips[0].id;
            const auto shortId = edit::insert(state, edit::makeClip({}, makeRamp(200), 0), 1);
            expect(edit::move(state, shortId, 400, 0));
            expectEquals(static_cast<int>(state.tracks[1].clips.size()), 0);
            const auto& clips = state.tracks[0].clips;
            expectEquals(static_cast<int>(clips.size()), 3);
            expectEquals(clips[0].id.toString(), longId.toString());
            expectEquals(clips[0].end(), juce::int64(400));
            expectEquals(clips[1].id.toString(), shortId.toString());
            expectEquals(clips[2].start, juce::int64(600));
            expectWithinAbsoluteError(clips[2].offset, 600.0, 1.0e-9);
        }

        beginTest("Project serialisation round-trips with relative paths");
        {
            const auto directory = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("ArrangementTests-" + juce::Uuid().toString());
            auto state = stateWithClip(makeRamp(1000), 123);
            state.bpm = 97.5;
            state.loopEnabled = true;
            state.loopStart = 10;
            state.loopEnd = 990;
            auto& clip = state.tracks[0].clips[0];
            clip.file = directory.getChildFile("Audio").getChildFile("take.wav");
            clip.stretchRatio = 1.25;
            clip.gainDb = -3.0f;
            state.tracks[0].mixer->volumeDb = -6.0f;
            state.tracks[0].inputChannel = 1;
            const auto tree = toValueTree(state, directory);
            expectEquals(tree.getChild(0).getChild(0).getProperty("file").toString(), juce::String("Audio/take.wav"));

            const auto moved = directory.getSiblingFile("moved");
            const auto loaded = fromValueTree(tree, moved);
            expectEquals(static_cast<int>(loaded.tracks.size()), 1);
            expectWithinAbsoluteError(loaded.bpm, 97.5, 1.0e-9);
            expect(loaded.loopEnabled);
            const auto& c = loaded.tracks[0].clips[0];
            expect(c.file == moved.getChildFile("Audio/take.wav"));
            expectEquals(c.start, juce::int64(123));
            expectWithinAbsoluteError(c.stretchRatio, 1.25, 1.0e-9);
            expectWithinAbsoluteError(loaded.tracks[0].mixer->volumeDb.load(), -6.0f, 1.0e-6f);
            expectEquals(loaded.tracks[0].inputChannel, 1);
        }

        beginTest("Projects and folders from before the rename stay usable");
        {
            auto state = stateWithClip(makeRamp(1000), 123);
            state.bpm = 97.5;
            const auto tree = toValueTree(state, {});
            expect(tree.hasType("JamFoundryProject"));
            // A project saved as "Ton of Able" has the old root type and the same content.
            juce::ValueTree old("TonOfAbleProject");
            old.copyPropertiesAndChildrenFrom(tree, nullptr);
            expect(apppaths::isProject(old));
            const auto loaded = fromValueTree(old, {});
            expectEquals(static_cast<int>(loaded.tracks.size()), 1);
            expectWithinAbsoluteError(loaded.bpm, 97.5, 1.0e-9);
            expect(! apppaths::isProject(juce::ValueTree("SomethingElse")));

            const auto parent = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("AppPathsTests-" + juce::Uuid().toString());
            parent.createDirectory();
            expectEquals(apppaths::folderNameIn(parent), juce::String("JamFoundry"));
            parent.getChildFile("Ton of Able").createDirectory();
            expectEquals(apppaths::folderNameIn(parent), juce::String("Ton of Able"));
            parent.getChildFile("JamFoundry").createDirectory();
            expectEquals(apppaths::folderNameIn(parent), juce::String("JamFoundry"));
            parent.deleteRecursively();
        }

        beginTest("Tempo grid snapping and formatting");
        {
            TimeGrid grid { 48000.0, 120.0, 4, 4 };
            expectWithinAbsoluteError(grid.samplesPerBeat(), 24000.0, 1.0e-9);
            expectEquals(grid.snap(25000, 0.25), juce::int64(24000));
            expectEquals(grid.snap(25000, 0.0), juce::int64(25000));
            expectEquals(grid.formatPosition(96000 + 24000 + 6000), juce::String("2.2.2"));
        }
    }
};

class ArrangementEngineTests final : public juce::UnitTest
{
public:
    ArrangementEngineTests() : UnitTest("Arrangement realtime engine", "DAW") {}

    void runTest() override
    {
        constexpr int block = 256;
        juce::AudioBuffer<float> out(2, block);

        beginTest("Playback reproduces clip samples at the right position");
        {
            const auto source = makeRamp(4000, 2);
            ArrangementEngine engine;
            engine.prepare(48000.0, block);
            engine.publish(ArrangementEngine::buildSnapshot(stateWithClip(source, 1000)));
            engine.setPosition(1500);
            engine.play();
            out.clear();
            engine.process(nullptr, 0, nullptr, nullptr, out.getWritePointer(0), out.getWritePointer(1), block);
            expectWithinAbsoluteError(out.getSample(0, 10), source->samples.getSample(0, 510), 1.0e-6f);
            expectWithinAbsoluteError(out.getSample(1, 10), source->samples.getSample(1, 510), 1.0e-6f);
            expectEquals(engine.position(), juce::int64(1500 + block));
        }

        beginTest("Mute, solo and volume");
        {
            auto state = stateWithClip(makeRamp(4000), 0, 2);
            edit::insert(state, edit::makeClip({}, makeRamp(4000), 0), 1);
            ArrangementEngine engine;
            engine.prepare(48000.0, block);
            engine.publish(ArrangementEngine::buildSnapshot(state));
            engine.play();
            const auto render = [&]
            {
                // The first block ramps the track gains; measure the second.
                for (int pass = 0; pass < 2; ++pass)
                {
                    engine.setPosition(1000);
                    out.clear();
                    engine.process(nullptr, 0, nullptr, nullptr, out.getWritePointer(0), out.getWritePointer(1), block);
                }
                return out.getSample(0, 100);
            };
            const auto both = render();
            state.tracks[1].mixer->soloed = true;
            const auto solo = render();
            expectWithinAbsoluteError(solo, both * 0.5f, 1.0e-4f);
            state.tracks[1].mixer->soloed = false;
            state.tracks[0].mixer->muted = true;
            state.tracks[1].mixer->volumeDb = -6.0206f;
            expectWithinAbsoluteError(render(), both * 0.25f, 1.0e-4f);
        }

        beginTest("Loop wraps sample-accurately");
        {
            ArrangementEngine engine;
            engine.prepare(48000.0, block);
            engine.publish(ArrangementEngine::buildSnapshot(stateWithClip(makeRamp(4000), 0)));
            engine.setLoop(true, 1000, 1100);
            engine.setPosition(1050);
            engine.play();
            out.clear();
            engine.process(nullptr, 0, nullptr, nullptr, out.getWritePointer(0), out.getWritePointer(1), block);
            expectEquals(engine.position(), juce::int64(1000 + (block - 50) % 100));
        }

        beginTest("Offline mixdown renders the mix and single tracks (stems)");
        {
            auto state = stateWithClip(makeRamp(4000), 0, 2);
            edit::insert(state, edit::makeClip({}, makeRamp(4000), 0), 1);
            state.tracks[0].mixer->muted = true;
            state.tracks[1].mixer->pan = 1.0f;
            const auto snapshot = ArrangementEngine::buildSnapshot(state);
            juce::AudioBuffer<float> mix(2, 256), scratch;
            ArrangementEngine::renderOffline(*snapshot, 1000, 256, mix.getWritePointer(0), mix.getWritePointer(1), scratch);
            const auto expected = 1100.0f / 4000.0f;
            expectWithinAbsoluteError(mix.getSample(0, 100), 0.0f, 1.0e-6f); // track 2 panned hard right, track 1 muted
            expectWithinAbsoluteError(mix.getSample(1, 100), expected, 1.0e-5f);
            ArrangementEngine::renderOffline(*snapshot, 1000, 256, mix.getWritePointer(0), mix.getWritePointer(1), scratch, { .onlyTrack = 0 });
            expectWithinAbsoluteError(mix.getSample(0, 100), expected, 1.0e-5f); // stems ignore mute
        }

        beginTest("Recording with count-in writes exactly from the punch-in");
        {
            const auto file = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("ArrangementTake-" + juce::Uuid().toString() + ".wav");
            ArrangementEngine engine;
            engine.prepare(48000.0, block);
            ArrangementState state;
            state.tracks.push_back(edit::makeTrack(state, "DI"));
            state.tracks[0].armed = true;
            state.tracks[0].inputChannel = 0;
            engine.publish(ArrangementEngine::buildSnapshot(state));
            expect(engine.startRecording({ { state.tracks[0].id, 0, file, 1 } }, 48000.0, 1000).wasOk());
            engine.setPosition(1000 - 512); // one "bar" of count-in
            engine.play();
            juce::AudioBuffer<float> input(1, block);
            juce::int64 position = 1000 - 512;
            for (int round = 0; round < 8; ++round)
            {
                for (int sample = 0; sample < block; ++sample)
                    input.setSample(0, sample, static_cast<float>(position + sample) / 10000.0f);
                const float* inputs[] { input.getReadPointer(0) };
                out.clear();
                engine.process(inputs, 1, nullptr, nullptr, out.getWritePointer(0), out.getWritePointer(1), block);
                position += block;
            }
            const auto takes = engine.stopRecording();
            expectEquals(static_cast<int>(takes.size()), 1);
            expectEquals(takes[0].startPosition, juce::int64(1000));
            expectEquals(takes[0].samples, juce::int64(8 * block - 512));

            juce::String error;
            const auto recorded = loadAudioFile(file, 0.0, error);
            expect(recorded != nullptr, error);
            if (recorded != nullptr)
            {
                expectEquals(recorded->length(), takes[0].samples);
                expectWithinAbsoluteError(recorded->samples.getSample(0, 0), 1000.0f / 10000.0f, 1.0e-5f);
                expectWithinAbsoluteError(recorded->samples.getSample(0, 700), 1700.0f / 10000.0f, 1.0e-5f);
            }
            file.deleteFile();
        }

        beginTest("Loop recording keeps writing across the loop jumps");
        {
            const auto file = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("ArrangementLoop-" + juce::Uuid().toString() + ".wav");
            ArrangementEngine engine;
            engine.prepare(48000.0, block);
            ArrangementState state;
            state.tracks.push_back(edit::makeTrack(state, "DI"));
            state.tracks[0].armed = true;
            state.tracks[0].inputChannel = 0;
            engine.publish(ArrangementEngine::buildSnapshot(state));
            engine.setLoop(true, 1000, 3000);
            expect(engine.startRecording({ { state.tracks[0].id, 0, file, 1 } }, 48000.0, 1000).wasOk());
            engine.setPosition(1000 - 512); // count-in before the loop
            engine.play();
            juce::AudioBuffer<float> input(1, block);
            juce::int64 position = 1000 - 512;
            for (int round = 0; round < 26; ++round) // 512 count-in + 3 passes of 2000 + a little
            {
                // The input is the transport position, which wraps at the loop end.
                for (int sample = 0; sample < block; ++sample)
                {
                    input.setSample(0, sample, static_cast<float>(position) / 10000.0f);
                    if (++position >= 3000)
                        position = 1000;
                }
                const float* inputs[] { input.getReadPointer(0) };
                out.clear();
                engine.process(inputs, 1, nullptr, nullptr, out.getWritePointer(0), out.getWritePointer(1), block);
            }
            const auto takes = engine.stopRecording();
            expectEquals(static_cast<int>(takes.size()), 1);
            expectEquals(takes[0].samples, juce::int64(26 * block - 512));
            juce::String error;
            const auto recorded = loadAudioFile(file, 0.0, error);
            expect(recorded != nullptr, error);
            if (recorded != nullptr)
            {
                // Pass 1 starts at the punch-in, pass 2 right after the jump back.
                expectWithinAbsoluteError(recorded->samples.getSample(0, 0), 0.1f, 1.0e-5f);
                expectWithinAbsoluteError(recorded->samples.getSample(0, 1999), 0.2999f, 1.0e-5f);
                expectWithinAbsoluteError(recorded->samples.getSample(0, 2000), 0.1f, 1.0e-5f);
                expectWithinAbsoluteError(recorded->samples.getSample(0, 4500), 0.15f, 1.0e-5f);
            }
            file.deleteFile();
        }
    }
};

class LoopTakeTests final : public juce::UnitTest
{
public:
    LoopTakeTests() : UnitTest("Loop recording takes", "DAW") {}

    void runTest() override
    {
        const auto file = juce::File::getCurrentWorkingDirectory().getChildFile("loop.wav");
        const auto source = makeRamp(10000);

        beginTest("Every full pass becomes a take, the last one plays");
        {
            // Loop 1000..3000 (2000 samples), punch at the loop start, 4 passes + 700 samples.
            const auto clips = edit::clipsFromLoopRecording(file, source, 8700, 1000, 1000, 3000, 100, "Take");
            expectEquals(static_cast<int>(clips.size()), 1);
            const auto& clip = clips.front();
            expectEquals(clip.start, juce::int64(1000));
            expectEquals(clip.length, juce::int64(2000));
            expectEquals(static_cast<int>(clip.takes.size()), 4); // 700 < half the loop: no fifth take
            expectEquals(clip.activeTake, 3);
            expectWithinAbsoluteError(clip.takes[0], 100.0, 1.0e-9);
            expectWithinAbsoluteError(clip.takes[3], 6100.0, 1.0e-9);
            expectWithinAbsoluteError(clip.offset, clip.takes[3], 1.0e-9);
        }

        beginTest("A long last pass is a take, but the last full one plays");
        {
            const auto clips = edit::clipsFromLoopRecording(file, source, 7500, 1000, 1000, 3000, 0, "Take");
            expectEquals(static_cast<int>(clips.front().takes.size()), 4);
            expectEquals(clips.front().activeTake, 2);
        }

        beginTest("A start before the loop keeps the lead-in, a start inside skips the partial pass");
        {
            const auto before = edit::clipsFromLoopRecording(file, source, 6600, 400, 1000, 3000, 0, "Take");
            expectEquals(static_cast<int>(before.size()), 2);
            expectEquals(before[0].start, juce::int64(400));
            expectEquals(before[0].length, juce::int64(600));
            expectEquals(static_cast<int>(before[1].takes.size()), 3);
            expectWithinAbsoluteError(before[1].takes[0], 600.0, 1.0e-9);

            const auto inside = edit::clipsFromLoopRecording(file, source, 5000, 2000, 1000, 3000, 0, "Take");
            expectEquals(static_cast<int>(inside.size()), 1);
            expectEquals(static_cast<int>(inside[0].takes.size()), 2);
            expectWithinAbsoluteError(inside[0].takes[0], 1000.0, 1.0e-9); // first wrap: file sample 1000
        }

        beginTest("Without a repeat the recording stays one plain clip");
        {
            const auto once = edit::clipsFromLoopRecording(file, source, 1500, 1000, 1000, 3000, 50, "Take");
            expectEquals(static_cast<int>(once.size()), 1);
            expect(! once[0].hasTakes());
            expectWithinAbsoluteError(once[0].offset, 50.0, 1.0e-9);
            expectEquals(once[0].start, juce::int64(1000));
            const auto noLoop = edit::clipsFromLoopRecording(file, source, 5000, 1000, 0, 0, 0, "Take");
            expect(! noLoop[0].hasTakes());
        }

        beginTest("Choosing a take, comping after a split, flattening and saving");
        {
            ArrangementState state;
            state.tracks.push_back(edit::makeTrack(state, "Gitarre"));
            const auto clips = edit::clipsFromLoopRecording(file, source, 8000, 1000, 1000, 3000, 0, "Take");
            const auto id = edit::insert(state, clips.front(), 0);
            expect(edit::selectTake(state, id, 0));
            expectWithinAbsoluteError(state.findClip(id)->offset, 0.0, 1.0e-9);
            const auto right = edit::split(state, id, 2000);
            expect(right.has_value());
            if (right)
            {
                // Each part chooses its own take and stays aligned on the timeline.
                expect(edit::selectTake(state, *right, 2));
                expectWithinAbsoluteError(state.findClip(*right)->sourcePositionAt(2000), 4000.0 + 1000.0, 1.0e-6);
                expectWithinAbsoluteError(state.findClip(id)->sourcePositionAt(1500), 500.0, 1.0e-6);
                const auto dir = juce::File::getCurrentWorkingDirectory();
                const auto restored = fromValueTree(toValueTree(state, dir), dir);
                const auto* again = restored.findClip(*right);
                expect(again != nullptr && again->takes == state.findClip(*right)->takes && again->activeTake == 2);
                expect(edit::dropOtherTakes(state, *right));
                expect(! state.findClip(*right)->hasTakes());
                expectWithinAbsoluteError(state.findClip(*right)->sourcePositionAt(2000), 5000.0, 1.0e-6);
            }
        }
    }
};

LoopTakeTests loopTakeTests;

class PlayStartTests final : public juce::UnitTest
{
public:
    PlayStartTests() : UnitTest("Play start with the loop on", "DAW") {}

    void runTest() override
    {
        runExportRangeTest();
        beginTest("Outside the loop play starts at the loop start, inside where it is");
        ArrangementState state;
        state.loopStart = 1000;
        state.loopEnd = 2000;
        expectEquals(state.playStart(500), static_cast<juce::int64>(500)); // loop off
        state.loopEnabled = true;
        expectEquals(state.playStart(500), static_cast<juce::int64>(1000));
        expectEquals(state.playStart(2500), static_cast<juce::int64>(1000));
        expectEquals(state.playStart(2000), static_cast<juce::int64>(1000)); // the end belongs to the next pass
        expectEquals(state.playStart(1500), static_cast<juce::int64>(1500));
        expectEquals(state.playStart(1000), static_cast<juce::int64>(1000));
        state.loopEnd = 1000; // empty loop: ignored
        expectEquals(state.playStart(500), static_cast<juce::int64>(500));
    }

    void runExportRangeTest()
    {
        beginTest("Export range: whole song by default, saved with the project");
        ArrangementState state;
        edit::addTrack(state, edit::makeTrack(state, "Guitar"));
        edit::insert(state, edit::makeClip({}, makeRamp(4800), 9600), 0);
        expect(! state.hasExportRange());
        expect(state.exportRange() == std::make_pair(juce::int64 { 0 }, state.endSample()));
        state.exportStart = 1000;
        state.exportEnd = 5000;
        expect(state.exportRange() == std::make_pair(juce::int64 { 1000 }, juce::int64 { 5000 }));
        const auto loaded = fromValueTree(toValueTree(state, {}), {});
        expectEquals(loaded.exportStart, static_cast<juce::int64>(1000));
        expectEquals(loaded.exportEnd, static_cast<juce::int64>(5000));
    }
};

PlayStartTests playStartTests;

class ChordTests final : public juce::UnitTest
{
public:
    ChordTests() : juce::UnitTest("Lead sheet chords", "DAW") {}

    void runTest() override
    {
        beginTest("Whole and half bars replace and trim each other");
        ArrangementState state;
        edit::setChord(state, 0.0, 1.0, "am");
        edit::setChord(state, 1.0, 1.0, "F");
        expectEquals(static_cast<int>(state.chords.size()), 2);
        expectEquals(state.chords[0].name, juce::String("Am"));
        edit::setChord(state, 1.5, 0.5, "G");
        expectEquals(static_cast<int>(state.chords.size()), 3);
        expectEquals(state.chords[1].length, 0.5); // F trimmed to the first half
        expectEquals(edit::chordAt(state, 1.7)->name, juce::String("G"));
        edit::setChord(state, 1.0, 1.0, "C");       // whole bar replaces both halves
        expectEquals(static_cast<int>(state.chords.size()), 2);
        expectEquals(edit::chordAt(state, 1.7)->name, juce::String("C"));
        edit::setChord(state, 0.0, 1.0, {});        // empty clears
        expect(edit::chordAt(state, 0.2) == nullptr);
        expectEquals(static_cast<int>(state.chords.size()), 1);

        beginTest("Names are tidied and checked");
        expectEquals(edit::tidyChordName(" f#m7/c# "), juce::String("F#m7/C#"));
        expectEquals(edit::tidyChordName("hmaj7"), juce::String("Hmaj7"));
        for (const auto* good : { "C", "Am7", "G/H", "Bbmaj7", "F#m7b5", "Dsus4", "E7#9", "Cdim", "Aadd9", "N.C." })
            expect(edit::isChordName(good), good);
        for (const auto* bad : { "X", "Am7x", "C//G", "" })
            expect(! edit::isChordName(bad), bad);

        beginTest("Chords are saved with the project");
        edit::setChord(state, 3.0, 0.5, "Dm");
        const auto loaded = fromValueTree(toValueTree(state, {}), {});
        expect(loaded.chords == state.chords);
    }
};

ChordTests chordTests;

class AccompanimentTests final : public juce::UnitTest
{
public:
    AccompanimentTests() : juce::UnitTest("Accompaniment from chords", "DAW") {}

    static std::set<int> classesOf(const juce::String& name)
    {
        std::set<int> classes;
        if (const auto chord = accompaniment::parse(name))
            for (const auto interval : chord->intervals)
                classes.insert((chord->root + interval) % 12);
        return classes;
    }

    static std::set<int> soundingAt(const MidiNotes& notes, double time)
    {
        std::set<int> pitches;
        for (const auto& note : notes)
            if (note.start <= time && note.end() > time)
                pitches.insert(note.pitch);
        return pitches;
    }

    void runTest() override
    {
        using accompaniment::parse;
        beginTest("Chord symbols become notes");
        expect(classesOf("C") == std::set<int> { 0, 4, 7 });
        expect(classesOf("Am7") == std::set<int> { 9, 0, 4, 7 });
        expect(classesOf("Cmaj7") == std::set<int> { 0, 4, 7, 11 });
        expect(classesOf("G7") == std::set<int> { 7, 11, 2, 5 });
        expect(classesOf("F#m7b5") == std::set<int> { 6, 9, 0, 4 });
        expect(classesOf("Dsus4") == std::set<int> { 2, 7, 9 });
        expect(classesOf("Bbmaj9") == std::set<int> { 10, 2, 5, 9, 0 });
        expect(classesOf("H7") == std::set<int> { 11, 3, 6, 9 });
        expect(classesOf("Cdim7") == std::set<int> { 0, 3, 6, 9 });
        expect(classesOf("Eadd9") == std::set<int> { 4, 8, 11, 6 });
        expectEquals(parse("G/H")->bass, 11);
        expectEquals(parse("Am/G")->bass, 7);
        expect(! parse("N.C.").has_value());
        expect(! parse("X7").has_value());

        beginTest("Colours: add9 when subtle, sevenths and elevenths when rich");
        const auto subtle = accompaniment::coloured(*parse("C"), 1);
        expect(std::set<int>(subtle.intervals.begin(), subtle.intervals.end()) == std::set<int> { 0, 4, 7, 14 });
        const auto rich = accompaniment::coloured(*parse("Am"), 2);
        expect(std::set<int>(rich.intervals.begin(), rich.intervals.end()) == std::set<int> { 0, 3, 7, 10, 14, 17 });

        beginTest("Pad: the right notes, smooth voice leading, common tones held");
        std::vector<ChordSymbol> chords { { 0.0, 1.0, "Am" }, { 1.0, 1.0, "F" }, { 2.0, 1.0, "C" }, { 3.0, 1.0, "G" } };
        AccompanimentStyle pad;
        pad.colour = 0;
        const auto notes = accompaniment::generate(chords, pad, 4.0);
        for (size_t index = 0; index < chords.size(); ++index)
        {
            const auto pitches = soundingAt(notes, static_cast<double>(index) * 4.0 + 2.0);
            std::set<int> classes;
            for (const auto pitch : pitches)
                classes.insert(pitch % 12);
            expect(classes == classesOf(chords[index].name), chords[index].name);
            expect(pitches.size() >= 3);
            for (const auto pitch : pitches)
                expect(pitch >= 50 && pitch <= 74);
        }
        // Am -> F share A and C: those notes are held over the bar line, not struck again.
        int heldOver = 0;
        for (const auto& note : notes)
            if (note.start < 4.0 && note.end() > 6.0)
                ++heldOver;
        expectGreaterOrEqual(heldOver, 2);
        // Nothing jumps far: every new note is close to a note of the chord before.
        for (const auto& note : notes)
            if (note.start > 0.0)
            {
                auto nearest = 127;
                for (const auto pitch : soundingAt(notes, note.start - 0.5))
                    nearest = std::min(nearest, std::abs(pitch - note.pitch));
                expectLessOrEqual(nearest, 5);
            }

        beginTest("Bass plays the slash bass, shimmer runs in eighths, half bars work");
        AccompanimentStyle bass;
        bass.layer = AccompanimentStyle::Layer::bass;
        const auto bassNotes = accompaniment::generate({ { 0.0, 0.5, "C" }, { 0.5, 0.5, "G/H" } }, bass, 4.0);
        expectEquals(static_cast<int>(bassNotes.size()), 2);
        expectEquals(bassNotes[0].pitch % 12, 0);
        expectEquals(bassNotes[1].pitch % 12, 11);
        expectEquals(bassNotes[1].start, 2.0);
        AccompanimentStyle shimmer;
        shimmer.layer = AccompanimentStyle::Layer::shimmer;
        const auto shimmerNotes = accompaniment::generate({ { 0.0, 1.0, "Am" } }, shimmer, 4.0);
        expectEquals(static_cast<int>(shimmerNotes.size()), 8);
        for (const auto& note : shimmerNotes)
            expect(classesOf("Am").count(note.pitch % 12) > 0 || note.pitch % 12 == 11); // with the added ninth

        beginTest("Linked tracks follow the chords, hand edits end the link");
        ArrangementState state;
        for (const auto& chord : chords)
            edit::setChord(state, chord.bar, chord.length, chord.name);
        auto track = edit::makeMidiTrack(state, "Pad");
        track.accompaniment = Accompaniment {};
        accompaniment::regenerate(state, track);
        edit::addTrack(state, std::move(track));
        auto& added = state.tracks.back();
        expectEquals(static_cast<int>(added.clips.size()), 1);
        const auto clipId = added.clips[0].id;
        const auto samplesPerBar = TimeGrid::of(state).samplesPerBar();
        expectEquals(added.clips[0].length, static_cast<juce::int64>(std::llround(4 * samplesPerBar)));

        edit::setChord(state, 4.0, 1.0, "Dm");         // a fifth bar
        edit::setChord(state, 7.0, 1.0, "E7");         // after a gap: a second clip
        accompaniment::update(state);
        expect(state.tracks.back().accompaniment->linked);
        expectEquals(static_cast<int>(state.tracks.back().clips.size()), 2);
        expect(state.tracks.back().clips[0].id == clipId); // open piano rolls keep their clip
        expectEquals(state.tracks.back().clips[0].length, static_cast<juce::int64>(std::llround(5 * samplesPerBar)));

        state.beatsPerBar = 3;                          // the time signature moves the bars
        accompaniment::update(state);
        expectEquals(state.tracks.back().clips[0].length, static_cast<juce::int64>(std::llround(5 * TimeGrid::of(state).samplesPerBar())));

        auto edited = *state.tracks.back().clips[0].notes;
        edited.push_back({ 0.0, 1.0, 90, 100 });
        edit::setNotes(state, clipId, edited);
        edit::setChord(state, 0.0, 1.0, "Em");
        accompaniment::update(state);
        expect(! state.tracks.back().accompaniment->linked);
        expectEquals(state.tracks.back().clips[0].notes->size(), edited.size()); // the user's notes stay
        const auto& kept = *state.tracks.back().clips[0].notes;
        expect(std::any_of(kept.begin(), kept.end(), [](const MidiNote& n) { return n.pitch == 90; }));

        beginTest("The link is saved with the project");
        accompaniment::regenerate(state, state.tracks.back());
        const auto loaded = fromValueTree(toValueTree(state, {}), {});
        expect(loaded.tracks.back().accompaniment == state.tracks.back().accompaniment);
        auto reloaded = loaded;
        edit::setChord(reloaded, 1.0, 1.0, "Dm");
        accompaniment::update(reloaded);
        expect(reloaded.tracks.back().accompaniment->linked);

        beginTest("The atmo pad is stereo");
        Synth synth(Synth::Preset::atmo);
        synth.prepare(48000.0, 4800);
        std::vector<float> left(48000), right(48000);
        DrumEvent events[] { { 0, 57, 100 }, { 0, 64, 100 } };
        synth.render(events, 2, left.data(), right.data(), 4800);
        for (int block = 1; block < 10; ++block)
            synth.render(nullptr, 0, left.data() + block * 4800, right.data() + block * 4800, 4800);
        double difference = 0.0, level = 0.0;
        for (size_t index = 24000; index < left.size(); ++index)
        {
            difference += std::abs(left[index] - right[index]);
            level += std::abs(left[index]);
        }
        expectGreaterThan(level, 100.0);
        expectGreaterThan(difference, level * 0.05);
    }
};

AccompanimentTests accompanimentTests;

class HarmonyTests final : public juce::UnitTest
{
public:
    HarmonyTests() : juce::UnitTest("Chord progressions and keys", "DAW") {}

    void runTest() override
    {
        using namespace harmony;
        const auto chords = [](const char* degrees, int tonic, Mode mode) { return toChords(text(degrees), { tonic, mode }); };

        beginTest("Degrees become the chords of the key");
        expectEquals(chords("i | bVI | bIII | bVII", 9, Mode::aeolian), juce::String("Am | F | C | G"));
        expectEquals(chords("ii7 V7 | Imaj7", 0, Mode::ionian), juce::String("Dm7 G7 | Cmaj7"));
        expectEquals(chords("vii", 0, Mode::ionian), juce::String("Hdim"));
        expectEquals(chords("vii7", 0, Mode::ionian), juce::String("Hm7b5"));
        expectEquals(chords("i | bII", 4, Mode::phrygian), juce::String("Em | F"));
        expectEquals(chords("i7 | IV7", 2, Mode::dorian), juce::String("Dm7 | G7"));
        expectEquals(chords("I | II", 5, Mode::lydian), juce::String("F | G"));
        expectEquals(chords("I | bVII | IV", 7, Mode::mixolydian), juce::String("G | F | C"));
        expectEquals(chords("i° | bII", 11, Mode::locrian), juce::String("Hdim | C"));
        expectEquals(chords("V7 | i | ii(m7b5) | bVII", 9, Mode::harmonicMinor), juce::String("E7 | Am | Hm7b5 | G"));
        expectEquals(chords("i(maj7) | bIII+ | IV7", 9, Mode::melodicMinor), juce::String("Am(maj7) | Caug | D7"));
        expectEquals(chords("I(7) | IV(7) | IV IV(m)", 0, Mode::ionian), juce::String("C7 | F7 | F Fm"));
        expectEquals(chords("I | IV | V", 3, Mode::ionian), juce::String("Eb | Ab | Bb"));        // flats in flat keys
        expectEquals(chords("I | IV | V", 6, Mode::ionian), juce::String("Gb | H | Db"));          // B natural is "H"
        expectEquals(chords("I | IV | V", 4, Mode::ionian), juce::String("E | A | H"));
        expectEquals(chords("i | iv | V", 1, Mode::harmonicMinor), juce::String("C#m | F#m | G#"));
        expectEquals(toRomans(text("i | bVI | v7 | V7 | bVII7"), { 9, Mode::aeolian }), juce::String("i | bVI | v7 | V7 | bVII7"));
        expectEquals(chords("bVII7 | vii7", 9, Mode::aeolian), juce::String("G7 | G#m7")); // vii is relative to major: G#
        expectEquals(toRomans(text("ii7 | vii7 | i(maj7)"), { 9, Mode::harmonicMinor }), text("iiø7 | vii°7 | i(maj7)"));

        beginTest("Every progression of the library gives valid chords in every key");
        int progressions = 0;
        for (int modeIndex = 0; modeIndex < numModes; ++modeIndex)
        {
            const auto mode = static_cast<Mode>(modeIndex);
            const auto& entries = library(mode);
            expectGreaterOrEqual(static_cast<int>(entries.size()), 8, modeName(mode));
            std::set<int> lengths;
            for (const auto& entry : entries)
            {
                ++progressions;
                lengths.insert(entry.bars());
                for (int tonic = 0; tonic < 12; ++tonic)
                    for (const auto& bar : parseBars(toChords(entry.degrees, { tonic, mode })))
                        for (const auto& name : bar)
                            expect(edit::isChordName(name), modeName(mode) + " " + entry.name + ": " + name);
            }
            expect(lengths.count(2) > 0 && lengths.count(4) > 0 && lengths.count(8) > 0, modeName(mode));
        }
        expectGreaterThan(progressions, 80);

        beginTest("Sections repeat their progression over the bars");
        ArrangementState state;
        edit::setChord(state, 5.0, 1.0, "E7");
        apply(state, { "Strophe", 2, 6, "Am | F G | % | -", {} });
        expectEquals(edit::chordAt(state, 2.0)->name, juce::String("Am"));
        expectEquals(edit::chordAt(state, 3.0)->name, juce::String("F"));
        expectEquals(edit::chordAt(state, 3.5)->name, juce::String("G"));
        expectEquals(edit::chordAt(state, 4.5)->name, juce::String("G"));  // "%" repeats the bar before
        expect(edit::chordAt(state, 5.0) == nullptr);                      // "-" is a rest, E7 is gone
        expectEquals(edit::chordAt(state, 6.0)->name, juce::String("Am")); // repeated from the start
        expect(edit::chordAt(state, 8.0) == nullptr);

        beginTest("Auto mode: a key, phrases with cadences, the end on the tonic");
        juce::Random random(42);
        for (int run = 0; run < 40; ++run)
        {
            const auto bars = 2 + random.nextInt(31);
            const auto result = autoFill(4, bars, random);
            int covered = 0, next = 4;
            for (const auto& section : result.sections)
            {
                expectEquals(section.firstBar, next);
                next += section.bars;
                covered += section.bars;
                expectEquals(static_cast<int>(parseBars(section.text).size()), section.bars);
                for (const auto& bar : parseBars(section.text))
                    for (const auto& name : bar)
                        expect(edit::isChordName(name), name);
            }
            expectEquals(covered, bars);
            ArrangementState filled;
            for (const auto& section : result.sections)
                apply(filled, section);
            const auto* last = edit::chordAt(filled, 4.0 + bars - 0.1);
            expect(last != nullptr);
            // The last chord is the tonic (root of the key).
            const auto tones = accompaniment::parse(last->name);
            expect(tones.has_value() && tones->root == result.key.tonic, keyName(result.key) + ": " + last->name);
        }
        const auto fixed = autoFill(0, 16, random, 2, Mode::dorian);
        expect(fixed.key == Key { 2, Mode::dorian });
        expectEquals(static_cast<int>(fixed.sections.size()), 2); // sixteen bars: a verse and a chorus
        expect(fixed.sections[0].text.startsWith("Dm"));

        beginTest("Auto mode: a song in parts with dynamics, in every mode and length");
        for (int mode = 0; mode < numModes; ++mode)
            for (const auto tonic : { 0, 4, 9 })
                for (const auto bars : { 8, 16, 24, 32, 48, 64, 84 })
                {
                    const auto song = autoFill(0, bars, random, AutoOptions { tonic, static_cast<Mode>(mode), Dynamics::arc });
                    const auto where = keyName(song.key) + " " + juce::String(bars);
                    int next = 0;
                    const ChordSection* verse = nullptr;
                    const ChordSection* chorus = nullptr;
                    const ChordSection* pre = nullptr;
                    for (const auto& section : song.sections)
                    {
                        expectEquals(section.firstBar, next, where);
                        next += section.bars;
                        expectEquals(static_cast<int>(parseBars(section.text).size()), section.bars, where);
                        for (const auto& bar : parseBars(section.text))
                            for (const auto& name : bar)
                                expect(edit::isChordName(name) && accompaniment::parse(name).has_value(), where + ": " + name);
                        expect(section.hasLevel() && section.level <= 1.0f && section.endLevel() <= 1.0f, where);
                        if (verse == nullptr && section.name.startsWith(text("Strophe"))) verse = &section;
                        if (chorus == nullptr && section.name.startsWith(text("Refrain"))) chorus = &section;
                        if (pre == nullptr && section.name == "Pre-Chorus") pre = &section;
                    }
                    expectEquals(next, bars, where);
                    ArrangementState filled;
                    for (const auto& section : song.sections)
                        apply(filled, section);
                    const auto tones = accompaniment::parse(edit::chordAt(filled, bars - 0.1)->name);
                    expect(tones.has_value() && tones->root == tonic, where);
                    // The chorus is another progression than the verse, and louder; the pre-chorus rises towards it.
                    expect(verse != nullptr && chorus != nullptr, where);
                    if (verse != nullptr && chorus != nullptr)
                    {
                        expect(parseBars(verse->text)[0] != parseBars(chorus->text)[0] || parseBars(verse->text)[1] != parseBars(chorus->text)[1]
                               || parseBars(verse->text)[2] != parseBars(chorus->text)[2], where + ": " + verse->text + " / " + chorus->text);
                        expectGreaterThan(chorus->level, verse->level + 0.2f, where);
                    }
                    expect((pre != nullptr) == (bars >= 24), where);
                    if (pre != nullptr)
                        expectGreaterThan(pre->endLevel(), pre->level + 0.1f, where);
                }
        {
            const auto song = autoFill(0, 64, random, AutoOptions { 9, Mode::aeolian, Dynamics::arc });
            juce::StringArray names;
            for (const auto& section : song.sections)
                names.add(section.name);
            expectEquals(names.joinIntoString(", "), text("Intro, Strophe 1, Pre-Chorus, Refrain 1, Strophe 2, Pre-Chorus, Refrain 2, Bridge, Refrain 3, Outro"));
            expect(song.sections[0].level < song.sections[1].level);                  // a quiet intro
            expect(song.sections[4].level > song.sections[1].level);                  // the second verse a little more
            expect(song.sections[7].level < song.sections[6].level - 0.3f);           // the bridge drops ...
            expect(song.sections[7].endLevel() > song.sections[7].level + 0.2f);      // ... and builds again
            expectWithinAbsoluteError(song.sections[8].level, 1.0f, 0.001f);          // the last chorus all out
            expect(song.sections[9].endLevel() < song.sections[9].level - 0.2f);      // the outro falls
            // Other courses over the same song, and none.
            auto parts = song.sections;
            setDynamics(parts, Dynamics::build);
            for (size_t index = 0; index < parts.size(); ++index)
                expect(parts[index].endLevel() >= parts[index].level && (index == 0 || parts[index].level >= parts[index - 1].endLevel() - 0.001f));
            expect(parts.front().level < 0.25f && parts.back().endLevel() > 0.95f);
            setDynamics(parts, Dynamics::wave);
            expect(parts[1].level < 0.4f && parts[3].level > 0.9f && parts[4].level < 0.4f);
            setDynamics(parts, Dynamics::none);
            for (const auto& part : parts)
                expect(! part.hasLevel());
            // Names that say nothing: the first kind is the verse, the second the chorus.
            std::vector<ChordSection> plain { { "A", 0, 8, "Am", {} }, { "B", 8, 8, "F", {} }, { "A'", 16, 8, "Am", {} } };
            setDynamics(plain, Dynamics::arc);
            expect(plain[1].level > plain[0].level + 0.2f && plain[2].level < plain[1].level && plain[2].level > plain[0].level);
        }
        for (int run = 0; run < 10; ++run)
        {
            expectEquals(autoFill(0, 8, random, 4, std::nullopt).key.tonic, 4);           // E, any mode
            expect(autoFill(0, 8, random, std::nullopt, Mode::lydian).key.mode == Mode::lydian); // any tonic, Lydian
        }

        beginTest("Sections are saved with the project");
        state.chordSections = fixed.sections;
        const auto loaded = fromValueTree(toValueTree(state, {}), {});
        expect(loaded.chordSections == state.chordSections);
    }
};

HarmonyTests harmonyTests;

class DrumArrangementTests final : public juce::UnitTest
{
public:
    DrumArrangementTests() : juce::UnitTest("Drum arrangement", "DAW") {}

    void runTest() override
    {
        beginTest("Every style has grooves and a fill; patterns fit 4/4 or 3/4 and 6/8");
        for (const auto& genre : grooves::genres())
        {
            const auto steps = genre.startsWith("3/4") ? 12 : 16;
            expectGreaterOrEqual(static_cast<int>(grooves::find(genre, steps, false).size()), 2, genre);
            expectGreaterOrEqual(static_cast<int>(grooves::find(genre, steps, true).size()), 1, genre);
        }
        std::set<juce::String> names;
        for (const auto& groove : grooves::library())
        {
            expect(groove.pattern.steps == 16 || groove.pattern.steps == 12, groove.pattern.name);
            expect(! groove.pattern.isEmpty(), groove.pattern.name);
            expect(names.insert(groove.pattern.name).second, "duplicate " + groove.pattern.name);
        }

        beginTest("A section: crash bar, groove runs as one clip, fills every four bars");
        ArrangementState state;
        const auto index = edit::addTrack(state, edit::makeDrumTrack(state, "Drums"));
        auto& track = state.tracks[static_cast<size_t>(index)];
        const auto bar = TimeGrid::of(state).samplesPerBar();
        // An old clip across the start of the range is cut there.
        edit::insert(state, edit::makePatternClip(0, "alt", 0, static_cast<juce::int64>(bar * 3)), index);
        const auto& rock = *grooves::find("Rock", 16, false)[0];
        const auto& rockFill = *grooves::find("Rock", 16, true)[0];
        grooves::ensurePattern(track, rock.pattern);
        grooves::ensurePattern(track, rockFill.pattern);
        grooves::apply(state, index, { "Strophe", 2, 8, rock.pattern.name, rockFill.pattern.name, 4, true });
        const auto& clips = state.tracks[static_cast<size_t>(index)].clips;
        const auto& patterns = state.tracks[static_cast<size_t>(index)].patterns;
        std::vector<std::pair<juce::String, int>> layout;
        for (const auto& clip : clips)
            layout.emplace_back(patterns[static_cast<size_t>(clip.pattern)].name, static_cast<int>(std::llround(static_cast<double>(clip.length) / bar)));
        expectEquals(static_cast<int>(layout.size()), 6);
        expectEquals(layout[0].second, 2);                                  // the old clip, cut at bar 3
        expectEquals(layout[1].first, rock.pattern.name + " + Crash");
        expectEquals(layout[2].first, rock.pattern.name);
        expectEquals(layout[2].second, 2);
        expectEquals(layout[3].first, rockFill.pattern.name);
        expectEquals(layout[4].second, 3);
        expectEquals(layout[5].first, rockFill.pattern.name);
        expectEquals(clips.back().end(), static_cast<juce::int64>(std::llround(10 * bar)));
        grooves::apply(state, index, { "Pause", 0, 10, {}, {}, -1, false }); // no groove: the range is emptied
        expect(state.tracks[static_cast<size_t>(index)].clips.empty());

        beginTest("Auto mode fills the bars with verses, choruses and an ending");
        juce::Random random(7);
        for (int run = 0; run < 30; ++run)
        {
            const auto bars = 2 + random.nextInt(40);
            const auto steps = run % 3 == 0 ? 12 : 16;
            const auto result = grooves::autoFill(4, bars, steps, random);
            expect(result.genre.isNotEmpty());
            int next = 4;
            for (const auto& section : result.sections)
            {
                expectEquals(section.firstBar, next);
                next += section.bars;
                for (const auto& name : { section.groove, section.fill })
                    if (name.isNotEmpty())
                        expect(std::any_of(result.patterns.begin(), result.patterns.end(), [&](const DrumPattern& p) { return p.name == name && p.steps == steps; }), name);
            }
            expectEquals(next, 4 + bars);
            if (bars >= 5)
                expectEquals(result.sections.back().name, text("Schluss"));
            const auto [low, high] = grooves::tempoRange(result.genre);
            expect(result.bpm >= low && result.bpm <= high);
        }
        expectEquals(grooves::autoFill(0, 16, 16, random, "Funk").genre, juce::String("Funk"));

        beginTest("Auto mode follows the parts of the chord editor");
        {
            const std::vector<ChordSection> parts { { "A", 0, 8, "Am | F | C | G", {} }, { "A'", 8, 8, "Am | F | C | G", {} },
                                                   { "B", 16, 8, "F | G | Am | Am", {} }, { "A''", 24, 8, "Am | F | G | Am", {} } };
            for (int run = 0; run < 10; ++run)
            {
                const auto result = grooves::autoFill(parts, 16, random);
                expectEquals(static_cast<int>(result.sections.size()), 5);
                expectEquals(result.sections[0].name, juce::String("A"));
                expectEquals(result.sections[2].name, juce::String("B"));
                expectEquals(result.sections[3].name, juce::String("A''"));
                expectEquals(result.sections[3].bars, 7);
                expectEquals(result.sections[4].name, text("Schluss"));
                expectEquals(result.sections[4].firstBar, 31);
                expectEquals(result.sections[1].groove, result.sections[0].groove);  // A' like A
                expectEquals(result.sections[3].groove, result.sections[0].groove);  // A'' like A
                expect(result.sections[2].groove != result.sections[0].groove);      // B: the chorus groove
                expect(! result.sections[0].crash && result.sections[2].crash);
                for (const auto& section : result.sections)
                    expect(std::any_of(result.patterns.begin(), result.patterns.end(), [&](const DrumPattern& p) { return p.name == section.groove; }));
            }
            // Generic names: the progression decides; a gap is filled with the verse groove.
            const std::vector<ChordSection> generic { { "Teil 1", 0, 4, "Am | F", {} }, { "Teil 2", 8, 4, "C | G", {} }, { "Teil 3", 12, 4, "Am | F", {} } };
            const auto filled = grooves::autoFill(generic, 16, random, "Rock");
            expectEquals(filled.genre, juce::String("Rock"));
            expectEquals(filled.sections[1].name, text("Zwischenspiel"));
            expectEquals(filled.sections[1].firstBar, 4);
            expectEquals(filled.sections[1].groove, filled.sections[0].groove);
            expectEquals(filled.sections[3].groove, filled.sections[0].groove);
            expect(filled.sections[2].groove != filled.sections[0].groove);
            expectEquals(grooves::partKind({ "Strophe 2", 0, 4, {}, {} }), juce::String("strophe"));
        }

        beginTest("Drum sections are saved with the project");
        state.tracks[static_cast<size_t>(index)].drumSections = { { "A", 0, 8, rock.pattern.name, rockFill.pattern.name, 4, true } };
        const auto loaded = fromValueTree(toValueTree(state, {}), {});
        expect(loaded.tracks[static_cast<size_t>(index)].drumSections == state.tracks[static_cast<size_t>(index)].drumSections);
    }
};

DrumArrangementTests drumArrangementTests;

// Records the events an instrument receives (offsets made absolute by the test).
struct EventLog final : TrackInstrument
{
    void prepare(double, int) override {}
    void render(const DrumEvent* events, int count, float* left, float* right, int numSamples) noexcept override
    {
        for (int index = 0; index < count; ++index)
            log.push_back({ blockStart + events[index].offset, events[index].note, events[index].velocity });
        juce::FloatVectorOperations::clear(left, numSamples);
        juce::FloatVectorOperations::clear(right, numSamples);
        blockStart += numSamples;
    }
    std::shared_ptr<TrackInstrument> createOfflineCopy() const override { return std::make_shared<EventLog>(); }
    juce::String name() const override { return "log"; }
    struct Entry { juce::int64 at; int note, velocity; };
    std::vector<Entry> log;
    juce::int64 blockStart = 0;
};

class MidiTrackTests final : public juce::UnitTest
{
public:
    MidiTrackTests() : UnitTest("MIDI tracks", "DAW") {}

    void runTest() override
    {
        // 120 bpm at 48 kHz: a beat is 24000 samples.
        constexpr double beat = 24000.0;
        const auto makeState = [](std::shared_ptr<TrackInstrument> instrument)
        {
            ArrangementState state;
            state.tracks.push_back(edit::makeMidiTrack(state, "Keys"));
            state.tracks[0].instrument->instrument = std::move(instrument);
            edit::insert(state, edit::makeMidiClip("A", 48000, 4 * 24000, { { 0.0, 1.0, 60, 100 }, { 2.0, 4.0, 64, 90 } }), 0);
            return state;
        };

        beginTest("Notes play at their beats, a note cut by the clip end stops there");
        {
            auto log = std::make_shared<EventLog>();
            auto state = makeState(log);
            juce::AudioBuffer<float> mix(2, 4096), scratch;
            std::vector<TrackInstrument*> instruments { log.get() };
            const auto snapshot = ArrangementEngine::buildSnapshot(state);
            for (juce::int64 at = 0; at < 200000; at += 4096)
                ArrangementEngine::renderOffline(*snapshot, at, 4096, mix.getWritePointer(0), mix.getWritePointer(1), scratch,
                                                 { .instruments = &instruments });
            expectEquals(static_cast<int>(log->log.size()), 4);
            if (log->log.size() == 4)
            {
                expect(log->log[0].at == 48000 && log->log[0].note == 60 && log->log[0].velocity == 100);
                expect(log->log[1].at == 48000 + static_cast<juce::int64>(beat) && log->log[1].velocity == 0);
                expect(log->log[2].at == 48000 + static_cast<juce::int64>(2 * beat) && log->log[2].note == 64);
                expect(log->log[3].at == 48000 + static_cast<juce::int64>(4 * beat) && log->log[3].velocity == 0); // clip end, not beat 6
            }
        }

        beginTest("A split clip keeps every note at its place");
        {
            auto log = std::make_shared<EventLog>();
            auto state = makeState(log);
            expect(edit::split(state, state.tracks[0].clips[0].id, 48000 + static_cast<juce::int64>(1.5 * beat)).has_value());
            juce::AudioBuffer<float> mix(2, 4096), scratch;
            std::vector<TrackInstrument*> instruments { log.get() };
            const auto snapshot = ArrangementEngine::buildSnapshot(state);
            for (juce::int64 at = 0; at < 200000; at += 4096)
                ArrangementEngine::renderOffline(*snapshot, at, 4096, mix.getWritePointer(0), mix.getWritePointer(1), scratch,
                                                 { .instruments = &instruments });
            int ons = 0;
            for (const auto& entry : log->log)
                if (entry.velocity > 0)
                {
                    ++ons;
                    expect(entry.at == 48000 || entry.at == 48000 + static_cast<juce::int64>(2 * beat));
                }
            expectEquals(ons, 2);
        }

        beginTest("MIDI tracks and notes survive the project file");
        {
            auto state = makeState(nullptr);
            state.tracks[0].instrument->settings = synthInstrumentSettings(Synth::Preset::bass);
            const auto loaded = fromValueTree(toValueTree(state, {}), {});
            expect(loaded.tracks[0].midi && ! loaded.tracks[0].drums);
            expect(Synth::presetFromSettings(loaded.tracks[0].instrument->settings) == Synth::Preset::bass);
            expect(loaded.tracks[0].clips[0].isMidi());
            expect(*loaded.tracks[0].clips[0].notes == *state.tracks[0].clips[0].notes);
            expect(! edit::setStretchRatio(const_cast<ArrangementState&>(loaded), loaded.tracks[0].clips[0].id, 2.0));
        }

        beginTest("Recorded keyboard events become notes, also across a loop jump");
        {
            std::vector<edit::RecordedMidiEvent> events { { 1000, 60, 100 }, { 1000 + 24000, 60, 0 },
                                                          { 30000, 62, 80 }, { 90000, 64, 70 }, { 5000, 64, 0 } };
            const auto notes = edit::notesFromEvents(events, 0, 96000, beat);
            expectEquals(static_cast<int>(notes.size()), 3);
            if (notes.size() == 3)
            {
                expectWithinAbsoluteError(notes[0].start, 1000.0 / beat, 1.0e-9);
                expectWithinAbsoluteError(notes[0].length, 1.0, 1.0e-9);
                expectEquals(notes[1].pitch, 62); // never released: runs to the end
                expectWithinAbsoluteError(notes[1].end(), 4.0, 1.0e-9);
                expectEquals(notes[2].pitch, 64); // released after the jump: to the end as well
                expectWithinAbsoluteError(notes[2].end(), 4.0, 1.0e-9);
            }
        }

        beginTest("Stopping releases every note; the synth sounds");
        {
            auto log = std::make_shared<EventLog>();
            auto state = makeState(log);
            ArrangementEngine engine;
            engine.prepare(48000.0, 512);
            engine.publish(ArrangementEngine::buildSnapshot(state));
            engine.setPosition(48000);
            engine.play();
            juce::AudioBuffer<float> out(2, 512);
            engine.process(nullptr, 0, nullptr, nullptr, out.getWritePointer(0), out.getWritePointer(1), 512);
            engine.stop();
            engine.process(nullptr, 0, nullptr, nullptr, out.getWritePointer(0), out.getWritePointer(1), 512);
            // Locating also releases notes, so the first event is "all off", then the note.
            expect(std::any_of(log->log.begin(), log->log.end(), [](const EventLog::Entry& e) { return e.note == 60 && e.velocity > 0; }));
            expect(! log->log.empty() && log->log.back().note == allNotesOffNote);

            Synth synth(Synth::Preset::keys);
            synth.prepare(48000.0, 512);
            DrumEvent on { 0, 60, 110 };
            synth.render(&on, 1, out.getWritePointer(0), out.getWritePointer(1), 512);
            synth.render(nullptr, 0, out.getWritePointer(0), out.getWritePointer(1), 512);
            expect(out.getMagnitude(0, 512) > 0.01f);
            expect(out.getMagnitude(0, 512) < 1.0f);
            DrumEvent off { 0, 60, 0 };
            synth.render(&off, 1, out.getWritePointer(0), out.getWritePointer(1), 512);
            for (int block = 0; block < 200; ++block)
                synth.render(nullptr, 0, out.getWritePointer(0), out.getWritePointer(1), 512);
            expect(out.getMagnitude(0, 512) < 1.0e-4f); // released
        }

        beginTest("An armed MIDI track plays and records the MIDI keyboards");
        {
            auto log = std::make_shared<EventLog>();
            auto state = makeState(log);
            state.tracks[0].armed = true;
            ArrangementEngine engine;
            engine.prepare(48000.0, 512);
            engine.publish(ArrangementEngine::buildSnapshot(state));
            expect(engine.takesKeyboard());
            juce::MidiBuffer keys;
            keys.addEvent(juce::MidiMessage::noteOn(1, 67, static_cast<juce::uint8>(90)), 100);
            juce::AudioBuffer<float> out(2, 512);
            engine.setKeyboard(&keys); // stopped: the keyboard still plays the instrument
            engine.process(nullptr, 0, nullptr, nullptr, out.getWritePointer(0), out.getWritePointer(1), 512);
            expect(std::any_of(log->log.begin(), log->log.end(), [](const EventLog::Entry& e) { return e.note == 67 && e.at == 100; }));

            expect(engine.startRecording({}, 48000.0, 0).wasOk()); // MIDI only: no audio targets
            engine.setPosition(0);
            engine.play();
            engine.process(nullptr, 0, nullptr, nullptr, out.getWritePointer(0), out.getWritePointer(1), 512);
            keys.clear();
            keys.addEvent(juce::MidiMessage::noteOff(1, 67), 10);
            engine.process(nullptr, 0, nullptr, nullptr, out.getWritePointer(0), out.getWritePointer(1), 512);
            engine.setKeyboard(nullptr);
            engine.stopRecording();
            const auto recorded = engine.takeRecordedMidi();
            expectEquals(static_cast<int>(recorded.size()), 2);
            if (recorded.size() == 2)
            {
                expect(recorded[0].position == 100 && recorded[0].note == 67 && recorded[0].velocity == 90);
                expect(recorded[1].position == 512 + 10 && recorded[1].velocity == 0);
            }
            state.tracks[0].armed = false;
            expect(! ArrangementEngine::buildSnapshot(state)->keyboardTaken);
        }
    }
};

MidiTrackTests midiTrackTests;



// Doubles the signal and adds a constant, so tests can tell where it ran.
struct MarkerProcessor final : TrackProcessor
{
    void prepare(double, int) override { ++prepared; }
    void process(float* mono, float* left, float* right, int numSamples) noexcept override
    {
        for (int sample = 0; sample < numSamples; ++sample)
            left[sample] = right[sample] = mono[sample] * 2.0f + 0.25f;
    }
    int latencySamples() const override { return 0; }
    int prepared = 0;
};

class TrackFxTests final : public juce::UnitTest
{
public:
    TrackFxTests() : UnitTest("Per-track effect chains", "DAW") {}

    void runTest() override
    {
        constexpr int block = 128;
        juce::AudioBuffer<float> out(2, block);

        beginTest("Insert mode runs the chain on playback only when enabled");
        {
            auto state = stateWithClip(makeRamp(4000), 0);
            auto processor = std::make_shared<MarkerProcessor>();
            state.tracks[0].fx->processor = processor;
            ArrangementEngine engine;
            engine.prepare(48000.0, block);
            engine.publish(ArrangementEngine::buildSnapshot(state));
            expectEquals(processor->prepared, 0); // published after prepare(): the controller prepares new chains itself
            engine.play();
            const auto render = [&]
            {
                for (int pass = 0; pass < 2; ++pass)
                {
                    engine.setPosition(1000);
                    out.clear();
                    engine.process(nullptr, 0, nullptr, nullptr, out.getWritePointer(0), out.getWritePointer(1), block);
                }
                return out.getSample(0, 10);
            };
            const auto dry = render();
            state.tracks[0].fx->enabled = true;
            expectWithinAbsoluteError(render(), dry * 2.0f + 0.25f, 1.0e-5f);
            state.tracks[0].fx->printWhileRecording = true; // printed takes are not processed again
            expectWithinAbsoluteError(render(), dry, 1.0e-5f);
        }

        beginTest("Print mode records the processed input, insert mode the dry input");
        {
            for (const auto print : { true, false })
            {
                const auto file = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("FxTake-" + juce::Uuid().toString() + ".wav");
                ArrangementState state;
                state.tracks.push_back(edit::makeTrack(state, "DI"));
                state.tracks[0].armed = true;
                state.tracks[0].inputChannel = 0;
                state.tracks[0].fx->processor = std::make_shared<MarkerProcessor>();
                state.tracks[0].fx->enabled = true;
                state.tracks[0].fx->printWhileRecording = print;
                ArrangementEngine engine;
                engine.prepare(48000.0, block);
                engine.publish(ArrangementEngine::buildSnapshot(state));
                expect(engine.startRecording({ { state.tracks[0].id, 0, file, print ? 2 : 1 } }, 48000.0, 0).wasOk());
                engine.setPosition(0);
                engine.play();
                juce::AudioBuffer<float> input(1, block);
                input.clear();
                input.setSample(0, 5, 0.1f);
                const float* inputs[] { input.getReadPointer(0) };
                out.clear();
                engine.process(inputs, 1, nullptr, nullptr, out.getWritePointer(0), out.getWritePointer(1), block);
                engine.stopRecording();
                juce::String error;
                const auto recorded = loadAudioFile(file, 0.0, error);
                expect(recorded != nullptr, error);
                if (recorded != nullptr)
                {
                    expectEquals(recorded->numChannels(), print ? 2 : 1);
                    expectWithinAbsoluteError(recorded->samples.getSample(0, 5), print ? 0.45f : 0.1f, 1.0e-4f);
                }
                // Monitoring always goes through the chain.
                expectWithinAbsoluteError(out.getSample(0, 5), 0.45f, 1.0e-4f);
                file.deleteFile();
            }
        }

        beginTest("Track effect settings are saved with the project");
        {
            ArrangementState state;
            state.tracks.push_back(edit::makeTrack(state, "Lead"));
            state.tracks[0].fx->enabled = true;
            state.tracks[0].fx->printWhileRecording = true;
            state.tracks[0].fx->settings = juce::ValueTree("soundState").setProperty("graphicEqBypassed", false, nullptr);
            const auto loaded = fromValueTree(toValueTree(state, {}), {});
            expect(loaded.tracks[0].fx->enabled.load());
            expect(loaded.tracks[0].fx->printWhileRecording.load());
            expect(loaded.tracks[0].fx->settings.hasType("soundState"));
        }
    }
};

class GraphicEqTests final : public juce::UnitTest
{
public:
    GraphicEqTests() : UnitTest("Graphic EQ", "DAW") {}

    void runTest() override
    {
        const auto levelAt = [](float frequency, float gainDb, bool bypassed)
        {
            nam::effects::GraphicEQProcessor eq;
            eq.prepare({ 48000.0, 512, 1 });
            eq.setBypassed(bypassed);
            eq.setBandGainDb(5, gainDb); // 1 kHz
            juce::AudioBuffer<float> buffer(1, 512);
            double energy = 0.0;
            for (int block = 0; block < 40; ++block)
            {
                for (int sample = 0; sample < 512; ++sample)
                    buffer.setSample(0, sample, std::sin(2.0f * juce::MathConstants<float>::pi * frequency * static_cast<float>(block * 512 + sample) / 48000.0f));
                eq.process(buffer);
                if (block >= 30)
                    for (int sample = 0; sample < 512; ++sample)
                        energy += buffer.getSample(0, sample) * buffer.getSample(0, sample);
            }
            return juce::Decibels::gainToDecibels(static_cast<float>(std::sqrt(energy / (10 * 512)) * std::sqrt(2.0)));
        };

        beginTest("A band boosts its centre frequency");
        expectWithinAbsoluteError(levelAt(1000.0f, 6.0f, false), 6.0f, 0.5f);
        expectWithinAbsoluteError(levelAt(1000.0f, -9.0f, false), -9.0f, 0.6f);
        beginTest("Bypass and distant bands stay flat");
        expectWithinAbsoluteError(levelAt(1000.0f, 6.0f, true), 0.0f, 0.1f);
        expectWithinAbsoluteError(levelAt(60.0f, 6.0f, false), 0.0f, 0.3f);

        beginTest("Graphic EQ settings persist in presets");
        SoundState sound;
        sound.graphicEqBypassed = false;
        sound.graphicEqDb[3] = -4.5f;
        const auto loaded = SoundState::fromValueTree(sound.toValueTree());
        expect(loaded.has_value());
        if (loaded)
        {
            expect(! loaded->graphicEqBypassed);
            expectWithinAbsoluteError(loaded->graphicEqDb[3], -4.5f, 0.01f);
        }
    }
};

class LivePitchTests final : public juce::UnitTest
{
public:
    LivePitchTests() : UnitTest("Rubber Band live pitch shifting", "DAW") {}

    void runTest() override
    {
        using nam::effects::LivePitchShifter;
        constexpr double rate = 48000.0;
        for (const auto mode : { LivePitchShifter::Mode::lowLatency, LivePitchShifter::Mode::highQuality })
            for (const auto block : { 32, 64, 128, 256, 441, 512, 1024 })
            {
                const auto name = juce::String(mode == LivePitchShifter::Mode::lowLatency ? "low latency" : "high quality") + ", block " + juce::String(block);

                beginTest("Reported latency matches the signal, " + name);
                {
                    // Unshifted noise: the output must be the input delayed by latencySamples().
                    LivePitchShifter shifter;
                    shifter.setMode(mode);
                    shifter.setSemitones(0.0f);
                    shifter.setBypassed(false);
                    shifter.prepare(rate, block);
                    juce::Random random(42);
                    const int total = 48000;
                    std::vector<float> input(static_cast<size_t>(total)), output(static_cast<size_t>(total));
                    for (auto& value : input)
                        value = random.nextFloat() - 0.5f;
                    output = input;
                    for (int position = 0; position < total; position += block)
                        shifter.process(output.data() + position, std::min(block, total - position));
                    const auto reported = shifter.latencySamples();
                    int bestLag = 0;
                    double best = -1.0;
                    for (int lag = 0; lag < 8000; ++lag)
                    {
                        double sum = 0.0;
                        for (int sample = 20000; sample < 30000; ++sample)
                            sum += static_cast<double>(input[static_cast<size_t>(sample)]) * output[static_cast<size_t>(sample + lag)];
                        if (sum > best) { best = sum; bestLag = lag; }
                    }
                    logMessage("latency reported " + juce::String(reported / 48.0, 1) + " ms, measured " + juce::String(bestLag / 48.0, 1) + " ms");
                    expectWithinAbsoluteError(bestLag, reported, 48);
                    expectEquals(shifter.underrunCount(), 0);
                }

                for (const auto semitones : { -12.0f, -7.0f, -5.0f, 5.0f, 12.0f, -24.0f, 24.0f })
                {
                    beginTest(juce::String(semitones, 0) + " semitones, " + name);
                    LivePitchShifter shifter;
                    shifter.setMode(mode);
                    shifter.setSemitones(semitones);
                    shifter.setBypassed(false);
                    shifter.prepare(rate, block);
                    const int total = 48000 * 2, onset = 9600;
                    juce::AudioBuffer<float> signal(1, total);
                    for (int sample = 0; sample < total; ++sample)
                        signal.setSample(0, sample, sample < onset ? 0.0f : 0.5f * std::sin(2.0f * juce::MathConstants<float>::pi * 440.0f * static_cast<float>(sample - onset) / 48000.0f));
                    for (int position = 0; position < total; position += block)
                        shifter.process(signal.getWritePointer(0) + position, std::min(block, total - position));
                    expectEquals(shifter.underrunCount(), 0);
                    logMessage("latency " + juce::String(shifter.latencySamples() / 48.0, 1) + " ms");
                    const auto from = onset + shifter.latencySamples() + 9600;
                    const auto crossings = zeroCrossings(signal, from, from + 24000);
                    const auto expected = 440.0 * std::pow(2.0, semitones / 12.0); // crossings in 0.5 s = 2 * f * 0.5
                    // Two octaves exceed what the short R2 window resolves cleanly.
                    const auto tolerance = std::abs(semitones) > 12.0f && mode == LivePitchShifter::Mode::lowLatency ? 0.15 : 0.05;
                    expectWithinAbsoluteError(static_cast<double>(crossings), expected, expected * tolerance);
                }
            }

        for (const auto block : { 32, 256, 1024 })
        {
            beginTest("-12 offers the latency-free flip-flop octaver as a choice, block " + juce::String(block));
            for (const auto mode : { LivePitchShifter::Mode::lowLatency, LivePitchShifter::Mode::highQuality })
                for (const auto analog : { false, true })
                {
                    LivePitchShifter shifter;
                    shifter.setMode(mode);
                    shifter.setAnalogOctave(analog);
                    shifter.setSemitones(-12.0f);
                    shifter.setBypassed(false);
                    shifter.prepare(rate, block);
                    std::vector<float> first(static_cast<size_t>(block), 0.0f);
                    shifter.process(first.data(), block);
                    // Without the analog choice -12 runs through Rubber Band like every other interval.
                    expect(analog ? shifter.latencySamples() == 0 : shifter.latencySamples() > 0, juce::String(shifter.latencySamples()));
                }
            {
                // The analog choice has no effect on other intervals.
                LivePitchShifter shifter;
                shifter.setAnalogOctave(true);
                shifter.setSemitones(-7.0f);
                shifter.setBypassed(false);
                shifter.prepare(rate, block);
                std::vector<float> first(static_cast<size_t>(block), 0.0f);
                shifter.process(first.data(), block);
                expect(shifter.latencySamples() > 0);
            }

            // Plucked guitar notes (Karplus-Strong, rich in overtones) from low E to a high A.
            for (const auto frequency : { 82.41, 110.0, 196.0, 440.0, 880.0 })
            {
                LivePitchShifter shifter;
                shifter.setSemitones(-12.0f);
                shifter.setAnalogOctave(true);
                shifter.setBypassed(false);
                shifter.prepare(rate, block);
                const int total = 48000;
                std::vector<float> signal(static_cast<size_t>(total), 0.0f);
                juce::Random random(7);
                const auto period = rate / frequency;
                std::vector<float> line(static_cast<size_t>(std::lround(period)));
                for (auto& value : line)
                    value = random.nextFloat() * 2.0f - 1.0f;
                float previous = 0.0f;
                for (size_t sample = 0; sample < signal.size(); ++sample)
                {
                    auto& current = line[sample % line.size()];
                    const auto value = current;
                    current = 0.996f * 0.5f * (current + previous);
                    previous = value;
                    signal[sample] = 0.5f * value;
                }
                auto output = signal;
                for (int position = 0; position < total; position += block)
                    shifter.process(output.data() + position, std::min(block, total - position));
                const auto actual = rate / static_cast<double>(line.size());
                const auto energy = [&](double hz)
                {
                    double re = 0.0, im = 0.0;
                    for (int sample = 4800; sample < 28800; ++sample)
                    {
                        const auto phase = juce::MathConstants<double>::twoPi * hz * sample / rate;
                        re += output[static_cast<size_t>(sample)] * std::cos(phase);
                        im += output[static_cast<size_t>(sample)] * std::sin(phase);
                    }
                    return re * re + im * im;
                };
                const auto sub = energy(actual / 2.0), fundamental = energy(actual);
                logMessage(juce::String(frequency) + " Hz: sub/fundamental " + juce::String(10.0 * std::log10(sub / fundamental), 1) + " dB");
                expect(sub > 4.0 * fundamental, juce::String(frequency) + " Hz");
            }
        }

        beginTest("Flip-flop octaver follows changing notes across the neck");
        {
            LivePitchShifter shifter;
            shifter.setSemitones(-12.0f);
            shifter.setAnalogOctave(true);
            shifter.setBypassed(false);
            shifter.prepare(rate, 128);
            const double notes[] { 82.41, 880.0, 110.0, 659.3, 146.8, 1174.7, 196.0, 329.6, 82.41, 98.0 };
            const int length = 24000;
            std::vector<float> signal;
            std::vector<double> actual;
            juce::Random random(11);
            for (const auto frequency : notes)
            {
                std::vector<float> line(static_cast<size_t>(std::lround(rate / frequency)));
                actual.push_back(rate / static_cast<double>(line.size()));
                for (auto& value : line)
                    value = random.nextFloat() * 2.0f - 1.0f;
                float previous = 0.0f;
                for (int sample = 0; sample < length; ++sample)
                {
                    auto& current = line[static_cast<size_t>(sample) % line.size()];
                    const auto value = current;
                    current = 0.996f * 0.5f * (current + previous);
                    previous = value;
                    signal.push_back(0.5f * value);
                }
            }
            for (size_t position = 0; position < signal.size(); position += 128)
                shifter.process(signal.data() + position, static_cast<int>(std::min<size_t>(128, signal.size() - position)));
            for (size_t note = 0; note < actual.size(); ++note)
            {
                const auto energy = [&](double hz)
                {
                    double re = 0.0, im = 0.0;
                    for (int sample = 2400; sample < length; ++sample)
                    {
                        const auto phase = juce::MathConstants<double>::twoPi * hz * sample / rate;
                        const auto value = signal[note * length + static_cast<size_t>(sample)];
                        re += value * std::cos(phase);
                        im += value * std::sin(phase);
                    }
                    return re * re + im * im;
                };
                const auto ratio = 10.0 * std::log10(energy(actual[note] / 2.0) / energy(actual[note]));
                logMessage(juce::String(notes[note]) + " Hz in a run: sub/fundamental " + juce::String(ratio, 1) + " dB");
                expect(ratio > 6.0, juce::String(notes[note]) + " Hz");
            }
        }

        beginTest("Flip-flop octaver responds immediately and is silent on silence");
        {
            LivePitchShifter shifter;
            shifter.setSemitones(-12.0f);
            shifter.setAnalogOctave(true);
            shifter.setBypassed(false);
            shifter.prepare(rate, 256);
            std::vector<float> buffer(48000, 0.0f);
            for (int position = 0; position < 24000; position += 256)
                shifter.process(buffer.data() + position, 256);
            expectEquals(*std::max_element(buffer.begin(), buffer.begin() + 24000), 0.0f);
            // A note starting at 24000 is audible within a couple of milliseconds.
            for (int sample = 24000; sample < 48000; ++sample)
                buffer[static_cast<size_t>(sample)] = 0.5f * std::sin(juce::MathConstants<float>::twoPi * 110.0f * static_cast<float>(sample - 24000) / 48000.0f);
            for (int position = 24000; position < 48000; position += 256)
                shifter.process(buffer.data() + position, std::min(256, 48000 - position));
            float early = 0.0f;
            for (int sample = 24000; sample < 24000 + 96; ++sample)
                early = std::max(early, std::abs(buffer[static_cast<size_t>(sample)]));
            expect(early > 0.01f, "peak in the first 2 ms: " + juce::String(early));
        }

        beginTest("Bypassed shifter is transparent and adds no latency");
        LivePitchShifter shifter;
        shifter.prepare(rate, 256);
        expectEquals(shifter.latencySamples(), 0);
        juce::AudioBuffer<float> buffer(1, 256);
        for (int sample = 0; sample < 256; ++sample)
            buffer.setSample(0, sample, static_cast<float>(sample) / 256.0f);
        shifter.process(buffer.getWritePointer(0), 256);
        expectWithinAbsoluteError(buffer.getSample(0, 100), 100.0f / 256.0f, 1.0e-6f);
    }
};

class DrumMachineTests final : public juce::UnitTest
{
public:
    DrumMachineTests() : UnitTest("Drum machine", "DAW") {}

    void runTest() override
    {
        constexpr double step = 6000.0; // 120 BPM at 48 kHz
        DrumPattern pattern;
        pattern.velocity[0][0] = 100;   // kick on 1
        pattern.velocity[1][4] = 110;   // snare on 2
        pattern.velocity[4][1] = 80;    // hat on the second sixteenth

        // Note-ons only (note-offs follow one bar later).
        const auto noteOns = [](std::array<DrumEvent, 64>& events, int count)
        {
            sortEvents(events.data(), count);
            int ons = 0;
            for (int index = 0; index < count; ++index)
                if (events[static_cast<size_t>(index)].velocity > 0)
                    events[static_cast<size_t>(ons++)] = events[static_cast<size_t>(index)];
            return ons;
        };

        beginTest("Pattern events land on the sixteenth grid and repeat");
        {
            std::array<DrumEvent, 64> events {};
            // Clip at 1000 with the pattern starting at its beginning; block covers the first bar.
            const auto ons = noteOns(events, collectPatternEvents(pattern, step, 1000, 1000 + 192000, 0.0, 0, 96000, events.data(), 64));
            expectEquals(ons, 3);
            expectEquals(events[0].offset, 1000);
            expectEquals(static_cast<int>(events[0].note), 36);
            expectEquals(events[1].offset, 1000 + 6000);
            expectEquals(events[2].offset, 1000 + 24000);
            // Second bar starts at 1000 + 96000: block [96000, 98000) contains the next kick.
            const auto second = noteOns(events, collectPatternEvents(pattern, step, 1000, 1000 + 192000, 0.0, 96000, 2000, events.data(), 64));
            expectEquals(second, 1);
            expectEquals(events[0].offset, 1000);
        }

        beginTest("Swing delays every second sixteenth");
        {
            auto swung = pattern;
            swung.swing = 0.5f;
            std::array<DrumEvent, 64> events {};
            noteOns(events, collectPatternEvents(swung, step, 0, 96000, 0.0, 0, 96000, events.data(), 64));
            expectEquals(events[1].offset, 6000 + 3000);
        }

        beginTest("Trimmed pattern clips start mid-pattern");
        {
            std::array<DrumEvent, 64> events {};
            // Pattern offset of 4 steps: the snare is the first hit, right at the clip start.
            const auto count = noteOns(events, collectPatternEvents(pattern, step, 50000, 146000, 24000.0, 50000, 1000, events.data(), 64));
            expectEquals(count, 1);
            expectEquals(static_cast<int>(events[0].note), 38);
            expectEquals(events[0].offset, 0);
        }

        beginTest("The built-in kit sounds on every lane and is silent otherwise");
        {
            DrumSynth synth;
            synth.prepare(48000.0, 512);
            juce::AudioBuffer<float> out(2, 512);
            for (const auto& lane : drumLanes())
            {
                DrumEvent hit { 0, static_cast<juce::uint8>(lane.note), 110 };
                synth.render(&hit, 1, out.getWritePointer(0), out.getWritePointer(1), 512);
                expect(out.getMagnitude(0, 512) > 0.01f, lane.name);
                expect(out.getMagnitude(0, 512) < 2.0f, lane.name);
                for (int flush = 0; flush < 1000; ++flush)
                    synth.render(nullptr, 0, out.getWritePointer(0), out.getWritePointer(1), 512);
            }
            synth.render(nullptr, 0, out.getWritePointer(0), out.getWritePointer(1), 512);
            expectEquals(out.getMagnitude(0, 512), 0.0f);
            synth.preview(38, 100);
            synth.render(nullptr, 0, out.getWritePointer(0), out.getWritePointer(1), 512);
            expect(out.getMagnitude(0, 512) > 0.01f);
        }

        beginTest("Drum tracks play pattern clips in the engine and offline");
        {
            ArrangementState state;
            state.tracks.push_back(edit::makeDrumTrack(state, "Drums"));
            auto& track = state.tracks[0];
            track.instrument->instrument = std::make_shared<DrumSynth>();
            track.instrument->instrument->prepare(48000.0, 256);
            edit::insert(state, edit::makePatternClip(0, "A", 0, 96000), 0);
            ArrangementEngine engine;
            engine.prepare(48000.0, 256);
            engine.publish(ArrangementEngine::buildSnapshot(state));
            engine.play();
            juce::AudioBuffer<float> out(2, 256);
            out.clear();
            engine.process(nullptr, 0, nullptr, nullptr, out.getWritePointer(0), out.getWritePointer(1), 256);
            expect(out.getMagnitude(0, 256) > 0.01f); // the rock pattern starts with a kick

            auto copy = state.tracks[0].instrument->instrument->createOfflineCopy();
            copy->prepare(48000.0, 4096);
            std::vector<TrackInstrument*> instruments { copy.get() };
            juce::AudioBuffer<float> mix(2, 4096), scratch;
            ArrangementEngine::renderOffline(*engine.currentSnapshot(), 0, 4096, mix.getWritePointer(0), mix.getWritePointer(1), scratch, { .instruments = &instruments });
            expect(mix.getMagnitude(0, 4096) > 0.01f);
        }

        beginTest("The track chain also processes the drum instrument");
        {
            // A chain that mutes everything: the drums must fall silent with it.
            struct Silence final : TrackProcessor
            {
                void prepare(double, int) override {}
                void process(float*, float* left, float* right, int numSamples) noexcept override
                {
                    juce::FloatVectorOperations::clear(left, numSamples);
                    juce::FloatVectorOperations::clear(right, numSamples);
                }
                int latencySamples() const override { return 0; }
            };
            ArrangementState state;
            state.tracks.push_back(edit::makeDrumTrack(state, "Drums"));
            state.tracks[0].instrument->instrument = std::make_shared<DrumSynth>();
            state.tracks[0].instrument->instrument->prepare(48000.0, 256);
            state.tracks[0].fx->processor = std::make_shared<Silence>();
            state.tracks[0].fx->enabled = true;
            edit::insert(state, edit::makePatternClip(0, "A", 0, 96000), 0);
            ArrangementEngine engine;
            engine.prepare(48000.0, 256);
            engine.publish(ArrangementEngine::buildSnapshot(state));
            engine.play();
            juce::AudioBuffer<float> out(2, 256);
            out.clear();
            engine.process(nullptr, 0, nullptr, nullptr, out.getWritePointer(0), out.getWritePointer(1), 256);
            expectEquals(out.getMagnitude(0, 256), 0.0f);

            auto copy = state.tracks[0].instrument->instrument->createOfflineCopy();
            copy->prepare(48000.0, 4096);
            std::vector<TrackInstrument*> instruments { copy.get() };
            juce::AudioBuffer<float> mix(2, 4096), scratch;
            ArrangementEngine::renderOffline(*engine.currentSnapshot(), 0, 4096, mix.getWritePointer(0), mix.getWritePointer(1), scratch,
                                             { .useProcessors = true, .instruments = &instruments });
            expectEquals(mix.getMagnitude(0, 4096), 0.0f);
        }

        beginTest("Patterns and drum tracks survive the project file");
        {
            ArrangementState state;
            state.tracks.push_back(edit::makeDrumTrack(state, "Drums"));
            state.tracks[0].patterns[7].velocity[3][9] = 77;
            state.tracks[0].patterns[7].steps = 32;
            state.tracks[0].instrument->settings.setProperty("type", "vst3", nullptr);
            edit::insert(state, edit::makePatternClip(2, "C", 4800, 96000), 0);
            const auto loaded = fromValueTree(toValueTree(state, {}), {});
            expect(loaded.tracks[0].drums);
            expectEquals(static_cast<int>(loaded.tracks[0].patterns.size()), 8);
            expectEquals(static_cast<int>(loaded.tracks[0].patterns[7].velocity[3][9]), 77);
            expectEquals(loaded.tracks[0].patterns[7].steps, 32);
            expectEquals(loaded.tracks[0].instrument->settings.getProperty("type").toString(), juce::String("vst3"));
            expectEquals(loaded.tracks[0].clips[0].pattern, 2);
            expect(! edit::setStretchRatio(const_cast<ArrangementState&>(loaded), loaded.tracks[0].clips[0].id, 2.0));
        }
    }
};

class RubberBandTests final : public juce::UnitTest
{
public:
    RubberBandTests() : UnitTest("Rubber Band time stretch", "DAW") {}

    void runTest() override
    {
        const auto source = makeSine(441.0, 48000);
        const auto sourceCrossings = zeroCrossings(source->samples, 4800, 43200);

        beginTest("Stretching keeps the pitch and pins the length");
        {
            const auto stretched = renderStretched(*source, 1.5, 0.0);
            expect(stretched != nullptr);
            expectEquals(stretched->length(), juce::int64(72000));
            const auto crossings = zeroCrossings(stretched->samples, 7200, 64800);
            expectWithinAbsoluteError(static_cast<double>(crossings) / 1.5, static_cast<double>(sourceCrossings), sourceCrossings * 0.03);
        }

        beginTest("Pitch shifting keeps the length");
        {
            const auto shifted = renderStretched(*source, 1.0, 12.0);
            expect(shifted != nullptr);
            expectEquals(shifted->length(), juce::int64(48000));
            const auto crossings = zeroCrossings(shifted->samples, 4800, 43200);
            expectWithinAbsoluteError(static_cast<double>(crossings), 2.0 * sourceCrossings, sourceCrossings * 0.06);
        }

        beginTest("Cancelled renders return nothing");
        {
            std::atomic<bool> cancelled { true };
            expect(renderStretched(*source, 2.0, 0.0, &cancelled) == nullptr);
        }

        beginTest("Snapshot prefers the current Rubber Band render");
        {
            auto state = stateWithClip(source, 0);
            edit::setStretchRatio(state, state.tracks[0].clips[0].id, 2.0);
            auto& clip = state.tracks[0].clips[0]; // edits rebuild the clip list
            auto snapshot = ArrangementEngine::buildSnapshot(state);
            expect(snapshot->tracks[0].clips[0].stretched == nullptr); // varispeed preview
            clip.stretched = renderStretched(*source, 2.0, 0.0);
            clip.renderedRatio = 2.0;
            snapshot = ArrangementEngine::buildSnapshot(state);
            expect(snapshot->tracks[0].clips[0].stretched == clip.stretched.get());
        }
    }
};

class CodecTests final : public juce::UnitTest
{
public:
    CodecTests() : UnitTest("Audio import/export formats", "DAW") {}

    void runTest() override
    {
        const auto directory = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("CodecTests-" + juce::Uuid().toString());
        directory.createDirectory();
        const auto source = makeRamp(9000, 2);

        for (const auto format : { codecs::ExportFormat::wav24, codecs::ExportFormat::wav32Float, codecs::ExportFormat::aiff24,
                                   codecs::ExportFormat::flac24, codecs::ExportFormat::oggVorbis })
        {
            const auto& info = codecs::infoFor(format);
            beginTest(juce::String("Native export and re-import: ") + info.name);
            const auto file = directory.getChildFile(juce::String("export-") + juce::String(static_cast<int>(format)) + "." + info.extension);
            codecs::ExportWriter writer(file, format, 48000.0, 2);
            expect(writer.openResult().wasOk(), writer.openResult().getErrorMessage());
            expect(writer.write(source->samples.getArrayOfReadPointers(), source->samples.getNumSamples()));
            expect(writer.finish().wasOk());
            expect(codecs::canDecodeNatively(file));
            juce::String error;
            const auto loaded = loadAudioFile(file, 48000.0, error);
            expect(loaded != nullptr, error);
            if (loaded != nullptr && format != codecs::ExportFormat::oggVorbis)
            {
                expectEquals(loaded->length(), source->length());
                expectWithinAbsoluteError(loaded->samples.getSample(1, 4500), source->samples.getSample(1, 4500), 1.0e-4f);
            }
        }

        beginTest("Video and compressed formats are offered for import");
        expect(codecs::importWildcard().contains("*.mp4"));
        expect(codecs::importWildcard().contains("*.m4a"));
        expect(codecs::isVideoFile(directory.getChildFile("clip.MOV")));
        expect(codecs::exportFormats().size() >= 9);
        directory.deleteRecursively();
    }
};

ArrangementEditTests arrangementEditTests;
ArrangementEngineTests arrangementEngineTests;
TrackFxTests trackFxTests;
GraphicEqTests graphicEqTests;
LivePitchTests livePitchTests;
DrumMachineTests drumMachineTests;
RubberBandTests rubberBandTests;
CodecTests codecTests;
} // namespace
