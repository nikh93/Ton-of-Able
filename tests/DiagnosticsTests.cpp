#include <juce_audio_formats/juce_audio_formats.h>

#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

#include "diagnostics/FlightRecorder.h"
#include "diagnostics/ProblemReport.h"
#include "diagnostics/SystemProbe.h"

namespace
{
juce::String utf8(const char* text) { return juce::String(juce::CharPointer_UTF8(text)); }

/** Feeds the recorder like a device callback would: every sample carries its own position. */
struct Feeder
{
    FlightRecorder& recorder;
    int blockSize = 256;
    std::uint64_t position = 0;
    std::vector<float> left, right, dry;
    std::vector<std::uint32_t> tracks { 100000, 2500000, 40000 }; // nanoseconds

    static float leftAt(std::uint64_t sample) { return static_cast<float>(sample % 1000) / 1000.0f - 0.5f; }
    static float rightAt(std::uint64_t sample) { return static_cast<float>(sample % 777) / 777.0f - 0.5f; }
    static float dryAt(std::uint64_t sample) { return static_cast<float>(sample % 311) / 311.0f - 0.5f; }

    /** agoNs: how long ago the callback started (longer than the block lasts: an overrun). */
    void block(std::uint64_t agoNs = 0, float peak = 0.5f, bool playing = true)
    {
        left.resize(static_cast<size_t>(blockSize));
        right.resize(static_cast<size_t>(blockSize));
        dry.resize(static_cast<size_t>(blockSize));
        for (int index = 0; index < blockSize; ++index)
        {
            left[static_cast<size_t>(index)] = leftAt(position + static_cast<std::uint64_t>(index));
            right[static_cast<size_t>(index)] = rightAt(position + static_cast<std::uint64_t>(index));
            dry[static_cast<size_t>(index)] = dryAt(position + static_cast<std::uint64_t>(index));
        }
        recorder.endBlock(FlightRecorder::now() - agoNs, 1000, 2000, left.data(), right.data(), dry.data(), blockSize, peak,
                          tracks.data(), static_cast<int>(tracks.size()), playing, false);
        position += static_cast<std::uint64_t>(blockSize);
    }
};

class DiagnosticsTests final : public juce::UnitTest
{
public:
    DiagnosticsTests() : juce::UnitTest("Diagnostics", "Diagnostics") {}

    void runTest() override
    {
        ring();
        capture();
        summary();
        report();
        system();
    }

private:
    /** The audio of a capture, whether it is in memory or in its file. */
    static juce::AudioBuffer<float> audioOf(const FlightRecorder::Capture& capture)
    {
        if (capture.audio.getNumSamples() > 0)
            return capture.audio;
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> reader;
        if (auto stream = capture.wav.createInputStream())
            reader.reset(wav.createReaderFor(stream.release(), true));
        juce::AudioBuffer<float> audio;
        if (reader != nullptr)
        {
            audio.setSize(static_cast<int>(reader->numChannels), static_cast<int>(reader->lengthInSamples));
            reader->read(&audio, 0, audio.getNumSamples(), 0, true, true);
        }
        return audio;
    }

    /** Every block's samples are where the block says they are. */
    void expectAligned(const FlightRecorder::Capture& capture, const juce::AudioBuffer<float>& audio, float tolerance)
    {
        expectEquals(audio.getNumChannels(), 3);
        juce::int64 total = 0;
        auto aligned = true;
        for (const auto& block : capture.blocks)
        {
            const auto offset = static_cast<juce::int64>(static_cast<std::uint32_t>(block.sample - capture.firstSample));
            if (offset != total || offset + block.samples > audio.getNumSamples())
            {
                aligned = false;
                break;
            }
            for (const auto index : { 0, block.samples / 2, block.samples - 1 })
            {
                const auto sample = static_cast<std::uint64_t>(block.sample) + static_cast<std::uint64_t>(index);
                const auto at = static_cast<int>(offset) + index;
                aligned = aligned && std::abs(audio.getSample(0, at) - Feeder::leftAt(sample)) <= tolerance
                                  && std::abs(audio.getSample(1, at) - Feeder::rightAt(sample)) <= tolerance
                                  && std::abs(audio.getSample(2, at) - Feeder::dryAt(sample)) <= tolerance;
            }
            total += block.samples;
        }
        expect(aligned, "blocks and audio share one time line");
        expectEquals(total, capture.audioSamples);
        expectEquals(static_cast<juce::int64>(audio.getNumSamples()), capture.audioSamples);
    }

    void ring()
    {
        beginTest("The flight recorder keeps the last 30 seconds, blocks and audio aligned");
        FlightRecorder recorder;
        expect(recorder.takeLast().isEmpty(), "nothing before a device ran");
        recorder.prepare(48000.0, 256);
        expect(recorder.takeLast().isEmpty());
        Feeder feeder { recorder };
        for (int index = 0; index < 400; ++index)
            feeder.block();
        feeder.block(20000000);          // took 20 ms of 5.3 ms
        feeder.block(0, 1.2f);           // clipped
        recorder.addMarker();
        feeder.block(0, 0.5f, false);    // marked, stopped
        feeder.left.assign(256, 0.0f);

        auto last = recorder.takeLast(1.0);
        expect(! last.isEmpty());
        expectEquals(last.sampleRate, 48000.0);
        expect(last.audioSamples <= 48000 && last.audioSamples > 48000 - 256, "about the second asked for, in whole blocks");
        expectAligned(last, last.audio, 0.0f);
        const auto& blocks = last.blocks;
        expectEquals(static_cast<int>(blocks.back().flags & FlightRecorder::marked), static_cast<int>(FlightRecorder::marked));
        expect((blocks.back().flags & FlightRecorder::playing) == 0);
        expect((blocks[blocks.size() - 2].flags & FlightRecorder::clipped) != 0);
        expect((blocks[blocks.size() - 3].flags & FlightRecorder::overrun) != 0);
        expect((blocks[blocks.size() - 4].flags & (FlightRecorder::overrun | FlightRecorder::clipped | FlightRecorder::marked | FlightRecorder::nonFinite)) == 0);
        expect((blocks[blocks.size() - 4].flags & FlightRecorder::playing) != 0);
        expect(blocks[blocks.size() - 3].totalNs >= 20000000u);
        expectEquals(static_cast<int>(blocks.back().trackCount), 3);
        expectEquals(static_cast<int>(blocks.back().trackMicros[1]), 2500);
        expectEquals(static_cast<int>(blocks.back().samples), 256);
        expectEquals(static_cast<juce::int64>(recorder.counters().overruns), juce::int64(1));
        expectEquals(static_cast<juce::int64>(recorder.counters().blocks), juce::int64(403));

        // Invalid output is noticed.
        feeder.left.assign(256, 0.0f);
        feeder.right.assign(256, 0.0f);
        feeder.left[17] = std::numeric_limits<float>::quiet_NaN();
        recorder.endBlock(FlightRecorder::now(), 0, 0, feeder.left.data(), feeder.right.data(), feeder.dry.data(), 256, 0.1f, nullptr, 0, false, false);
        feeder.position += 256;
        expect((recorder.takeLast(0.1).blocks.back().flags & FlightRecorder::nonFinite) != 0);

        // More than the ring holds: the newest 30 seconds remain, still aligned.
        FlightRecorder longRun;
        longRun.prepare(8000.0, 128);
        Feeder longFeeder { longRun, 128 };
        for (int index = 0; index < 8000 * 70 / 128; ++index)
            longFeeder.block();
        last = longRun.takeLast();
        expectWithinAbsoluteError(static_cast<double>(last.audioSamples) / 8000.0, 30.0, 0.1);
        expectAligned(last, last.audio, 0.0f);
        expectEquals(static_cast<juce::int64>(last.blocks.back().sample) + 128, static_cast<juce::int64>(longFeeder.position));

        // A new device format starts over.
        longRun.prepare(44100.0, 512);
        expect(longRun.takeLast().isEmpty());
    }

    void capture()
    {
        beginTest("A capture runs to disk, lines up with its blocks and ends after three minutes");
        const auto folder = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("JamFoundryDiagnosticsTest-" + juce::Uuid().toString());
        folder.createDirectory();
        {
            FlightRecorder recorder;
            expect(recorder.startCapture(folder.getChildFile("none.wav")).failed(), "no device, no capture");
            recorder.prepare(48000.0, 256);
            Feeder feeder { recorder };
            for (int index = 0; index < 50; ++index)
                feeder.block();
            expect(recorder.stopCapture().isEmpty(), "stopping without a capture gives nothing");

            const auto wav = folder.getChildFile("first.wav");
            expect(recorder.startCapture(wav).wasOk());
            expect(recorder.isCapturing());
            expect(recorder.startCapture(folder.getChildFile("second.wav")).failed(), "one capture at a time");
            for (int index = 0; index < 100; ++index)
            {
                if (index == 40)
                    recorder.addMarker();
                feeder.block();
                if (index % 32 == 31)
                    juce::Thread::sleep(15);
            }
            expectWithinAbsoluteError(recorder.capturedSeconds(), 100.0 * 256.0 / 48000.0, 1.0e-6);
            expect(! recorder.captureEnded());
            auto taken = recorder.stopCapture();
            expect(! recorder.isCapturing());
            expectEquals(static_cast<int>(taken.blocks.size()), 100);
            expectEquals(static_cast<juce::int64>(taken.firstSample), juce::int64(50 * 256));
            expect(! taken.audioGaps);
            expect((taken.blocks[40].flags & FlightRecorder::marked) != 0);
            expect(taken.wav == wav);
            expectAligned(taken, audioOf(taken), 1.0e-6f);

            // The next capture right away, without a block in between, starts at its own first block.
            const auto again = folder.getChildFile("again.wav");
            expect(recorder.startCapture(again).wasOk());
            for (int index = 0; index < 10; ++index)
                feeder.block();
            taken = recorder.stopCapture();
            expectEquals(static_cast<int>(taken.blocks.size()), 10);
            expectEquals(static_cast<juce::int64>(taken.firstSample), juce::int64(150 * 256));
            expectAligned(taken, audioOf(taken), 1.0e-6f);

            // A device restart ends a capture: what was captured stays.
            expect(recorder.startCapture(folder.getChildFile("restart.wav")).wasOk());
            for (int index = 0; index < 5; ++index)
                feeder.block();
            recorder.prepare(44100.0, 256);
            expect(recorder.captureEnded());
            for (int index = 0; index < 5; ++index)
                feeder.block();
            taken = recorder.stopCapture();
            expectEquals(taken.sampleRate, 48000.0);
            expectEquals(static_cast<int>(taken.blocks.size()), 5);
            expectAligned(taken, audioOf(taken), 1.0e-6f);
        }
        {
            // Three minutes at a low rate, fed as fast as the disk takes it.
            FlightRecorder recorder;
            recorder.prepare(8000.0, 512);
            Feeder feeder { recorder, 512 };
            expect(recorder.startCapture(folder.getChildFile("limit.wav")).wasOk());
            const auto wanted = static_cast<int>(8000.0 * (FlightRecorder::maximumCaptureSeconds + 5.0) / 512.0);
            for (int index = 0; index < wanted; ++index)
            {
                feeder.block();
                if (index % 24 == 23)
                    juce::Thread::sleep(12);
            }
            expect(recorder.captureEnded(), "the capture ends by itself");
            expect(recorder.isCapturing(), "... and waits to be collected");
            const auto taken = recorder.stopCapture();
            const auto seconds = static_cast<double>(taken.audioSamples) / 8000.0;
            expect(seconds >= FlightRecorder::maximumCaptureSeconds && seconds < FlightRecorder::maximumCaptureSeconds + 0.1, "three minutes, to the block");
            expect(! taken.audioGaps);
            expectAligned(taken, audioOf(taken), 1.0e-6f);
            // The ring went on meanwhile.
            expectEquals(static_cast<juce::int64>(recorder.takeLast(1.0).blocks.back().sample) + 512, static_cast<juce::int64>(feeder.position));
        }
        folder.deleteRecursively();
    }

    static FlightRecorder::Block blockAt(int index, std::uint32_t totalNs, std::uint8_t flags = FlightRecorder::playing)
    {
        FlightRecorder::Block block;
        block.samples = 256;
        block.sample = static_cast<std::uint32_t>(1000 + index * 256);
        block.startNs = 5000000000ull + static_cast<std::uint64_t>(index) * 5333333ull;
        block.totalNs = totalNs;
        block.rigNs = totalNs / 10;
        block.arrangementNs = totalNs - totalNs / 5;
        block.trackCount = 3;
        block.trackMicros = {};
        block.trackMicros[0] = static_cast<std::uint16_t>(totalNs / 100000);  // 1 %
        block.trackMicros[1] = static_cast<std::uint16_t>(totalNs / 1700);    // about 59 %
        block.trackMicros[2] = static_cast<std::uint16_t>(totalNs / 10000);   // 10 %
        block.outPeak = 0.4f;
        block.flags = flags;
        return block;
    }

    static problemreport::Input inputWith(int blocks)
    {
        problemreport::Input input;
        input.kind = "Test";
        input.note = "Knacken ab der zweiten Strophe";
        input.trackNames = { "Drums", "Gitarre links", "Bass" };
        input.capture.sampleRate = 48000.0;
        input.capture.firstSample = 1000;
        input.capture.referenceNs = 9000000000ull;
        input.capture.referenceTime = juce::Time(2026, 10, 12, 20, 15, 0); // months count from 0
        for (int index = 0; index < blocks; ++index)
            input.capture.blocks.push_back(blockAt(index, 1500000));
        input.capture.audioSamples = static_cast<juce::int64>(blocks) * 256;
        return input;
    }

    void summary()
    {
        beginTest("The summary names what went wrong and where the time went");
        auto input = inputWith(1000);
        auto found = problemreport::summarise(input);
        expectEquals(found.blocks, 1000);
        expectEquals(found.overruns, 0);
        expectWithinAbsoluteError(found.seconds, 1000.0 * 256.0 / 48000.0, 1.0e-9);
        expectWithinAbsoluteError(found.averageLoad, 1.5 / (256000.0 / 48000.0), 1.0e-6);
        expect(found.verdict.contains("keine Aussetzer"), found.verdict);
        expect(found.text.contains("Knacken ab der zweiten Strophe"));

        // Overruns: the track that took the time is named, with the positions in the audio.
        input.capture.blocks[375] = blockAt(375, 9000000, FlightRecorder::playing | FlightRecorder::overrun);
        input.capture.blocks[376].flags |= FlightRecorder::late; // the consequence, not a finding of its own
        input.capture.blocks[750] = blockAt(750, 8000000, FlightRecorder::playing | FlightRecorder::overrun | FlightRecorder::marked);
        found = problemreport::summarise(input);
        expectEquals(found.overruns, 2);
        expectEquals(found.late, 0);
        expectEquals(found.markers, 1);
        expect(found.verdict.startsWith(utf8("Überlast")), found.verdict);
        expect(found.busiest.startsWith(utf8("Spur „Gitarre links“ 59 %")), found.busiest);
        expect(found.text.contains("Aussetzer:  2,00  4,00"), "positions in seconds of the audio");
        expect(found.text.contains("Marken:     4,00"));
        expectWithinAbsoluteError(found.peakLoad, 9.0 / (256000.0 / 48000.0), 1.0e-6);
        // 9 s on the steady clock is 20:15:00; the audio began 4 s earlier.
        expect(found.text.contains("12.11.2026 20:14:56"), "the start of the audio as a time of day");

        // A throttled processor is called out.
        SystemProbe::Sample slow;
        slow.timeNs = 6000000000ull;
        slow.cpuSpeed = 48.0f;
        slow.busiestCore = 97.0f;
        slow.cores = { 97.0f, 12.0f };
        input.system = { slow };
        found = problemreport::summarise(input);
        expect(found.verdict.contains("gedrosselt") && found.verdict.contains("48 %"), found.verdict);
        expect(found.text.contains(utf8("stärkster Kern bis 97 %")));

        // Late pick-ups without overruns point at driver and system.
        input = inputWith(500);
        for (const auto index : { 100, 200, 300 })
            input.capture.blocks[static_cast<size_t>(index)].flags |= FlightRecorder::late;
        found = problemreport::summarise(input);
        expectEquals(found.late, 3);
        expect(found.verdict.contains("Treiber"), found.verdict);

        // Invalid values come first.
        input.capture.blocks[50].flags |= FlightRecorder::nonFinite;
        expect(problemreport::summarise(input).verdict.contains("NaN"));

        // Without audio.
        found = problemreport::summarise({});
        expectEquals(found.blocks, 0);
        expect(found.verdict.contains("Ohne Audiomessung"));

        // The block table: one line per block, positions from the first sample of the audio.
        input = inputWith(4);
        const auto csv = juce::StringArray::fromLines(problemreport::blocksCsv(input).trim());
        expectEquals(csv.size(), 5);
        expect(csv[0].endsWith(";ms Drums;ms Gitarre links;ms Bass"), csv[0]);
        expect(csv[1].startsWith("0,0000;") || csv[1].startsWith("0,000;") || csv[1].startsWith("0;") || csv[1].startsWith("0,00"), csv[1]);
        expectEquals(juce::StringArray::fromTokens(csv[1], ";", {}).size(), juce::StringArray::fromTokens(csv[0], ";", {}).size());
        const auto systemLines = juce::StringArray::fromLines(problemreport::systemCsv([&] { auto with = input; with.system = { slow }; return with; }()).trim());
        expectEquals(systemLines.size(), 2);
        expect(systemLines[0].endsWith(";kern0;kern1"));
        expect(systemLines[1].startsWith("1,00;"), systemLines[1]); // one second after the first block
    }

    void report()
    {
        beginTest("The report is one ZIP with audio, tables, state and log");
        const auto folder = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("JamFoundryReportTest-" + juce::Uuid().toString());
        folder.createDirectory();
        const auto log = folder.getChildFile("JamFoundry.log");
        log.replaceWithText("2026-11-12 20:15:00 [INFO] hello\n");

        // From a capture on disk.
        FlightRecorder recorder;
        recorder.prepare(48000.0, 256);
        Feeder feeder { recorder };
        expect(recorder.startCapture(folder.getChildFile("capture.wav")).wasOk());
        for (int index = 0; index < 400; ++index)
        {
            feeder.block();
            if (index % 32 == 31)
                juce::Thread::sleep(15);
        }
        problemreport::Input input;
        input.kind = "Aufnahme eines Soundproblems";
        input.note = utf8("Knistern nach dem Stoppen – „wie Vinyl“");
        input.capture = recorder.stopCapture();
        input.trackNames = { "Drums", "Bass", "Gitarre" };
        SystemProbe::Sample sample;
        sample.timeNs = input.capture.blocks.front().startNs;
        sample.cpuTotal = 20.0f;
        input.system = { sample };
        input.state = utf8("JamFoundry 9.9.9\nSpur 1 „Drums“\n");
        input.logFile = log;
        const auto captureWav = input.capture.wav;
        expect(captureWav.existsAsFile());

        const auto zip = folder.getChildFile("bericht.zip");
        const auto written = problemreport::write(input, zip);
        expect(written.wasOk(), written.getErrorMessage());
        expect(! captureWav.existsAsFile(), "the raw capture is gone once it is in the report");
        {
            juce::ZipFile archive(zip);
            juce::StringArray names;
            for (int index = 0; index < archive.getNumEntries(); ++index)
                names.add(archive.getEntry(index)->filename);
            names.sort(false);
            expectEquals(names.joinIntoString(" "), juce::String("LIESMICH.txt bloecke.csv eingang.flac gehoert.flac protokoll.log system.csv zustand.txt"));
            const auto textOf = [&archive](const char* name)
            {
                std::unique_ptr<juce::InputStream> stream(archive.createStreamForEntry(*archive.getEntry(name)));
                juce::MemoryBlock bytes;
                stream->readIntoMemoryBlock(bytes);
                return bytes;
            };
            const auto readme = textOf("LIESMICH.txt");
            expect(readme.getSize() > 3 && std::memcmp(readme.getData(), "\xef\xbb\xbf", 3) == 0, "byte order mark for Windows' editor");
            expect(readme.toString().contains(utf8("Knistern nach dem Stoppen – „wie Vinyl“")));
            expect(textOf("zustand.txt").toString().contains(utf8("Spur 1 „Drums“")));
            expect(textOf("protokoll.log").toString().contains("hello"));
            expectEquals(juce::StringArray::fromLines(textOf("bloecke.csv").toString().trim()).size(), 401);

            // The audio: as long as the blocks say, and the samples that were heard.
            const auto out = folder.getChildFile("out");
            expect(archive.uncompressTo(out).wasOk());
            juce::FlacAudioFormat flac;
            const auto read = [&](const char* name, int channels)
            {
                juce::AudioBuffer<float> audio;
                std::unique_ptr<juce::AudioFormatReader> reader;
                if (auto stream = out.getChildFile(name).createInputStream())
                    reader.reset(flac.createReaderFor(stream.release(), true));
                expect(reader != nullptr, name);
                if (reader != nullptr)
                {
                    expectEquals(static_cast<int>(reader->numChannels), channels);
                    expectEquals(reader->sampleRate, 48000.0);
                    audio.setSize(channels, static_cast<int>(reader->lengthInSamples));
                    reader->read(&audio, 0, audio.getNumSamples(), 0, true, true);
                }
                return audio;
            };
            const auto heard = read("gehoert.flac", 2), dry = read("eingang.flac", 1);
            expectEquals(heard.getNumSamples(), 400 * 256);
            expectEquals(dry.getNumSamples(), 400 * 256);
            const auto first = static_cast<std::uint64_t>(input.capture.firstSample);
            auto same = heard.getNumSamples() == 400 * 256 && dry.getNumSamples() == 400 * 256;
            for (int index = 0; same && index < 400 * 256; index += 997)
                same = std::abs(heard.getSample(0, index) - Feeder::leftAt(first + static_cast<std::uint64_t>(index))) < 1.0e-4f
                    && std::abs(heard.getSample(1, index) - Feeder::rightAt(first + static_cast<std::uint64_t>(index))) < 1.0e-4f
                    && std::abs(dry.getSample(0, index) - Feeder::dryAt(first + static_cast<std::uint64_t>(index))) < 1.0e-6f;
            expect(same, "the audio of the report is the audio that ran");
        }

        // From the ring ("the last 30 seconds"), and the log alone.
        problemreport::Input lastInput;
        lastInput.capture = recorder.takeLast(2.0);
        lastInput.state = "x";
        lastInput.logFile = log;
        const auto lastZip = folder.getChildFile("letzte.zip");
        expect(problemreport::write(lastInput, lastZip).wasOk());
        expect(juce::ZipFile(lastZip).getEntry("gehoert.flac") != nullptr);
        expect(juce::ZipFile(lastZip).getEntry("system.csv") == nullptr, "no table without samples");

        problemreport::Input logOnly;
        logOnly.state = "x";
        logOnly.logFile = log;
        const auto logZip = folder.getChildFile("protokoll.zip");
        expect(problemreport::write(logOnly, logZip).wasOk());
        {
            juce::ZipFile archive(logZip);
            expectEquals(archive.getNumEntries(), 3);
            expect(archive.getEntry("gehoert.flac") == nullptr && archive.getEntry("protokoll.log") != nullptr);
        }

        // A place that cannot be written says so.
        expect(problemreport::write(logOnly, log.getChildFile("x").getChildFile("bericht.zip")).failed());
        folder.deleteRecursively();
    }

    void system()
    {
        beginTest("The system probe samples the machine on the flight recorder's clock");
        SystemProbe probe;
        const auto started = SystemProbe::now();
        expect(started <= FlightRecorder::now() && FlightRecorder::now() - started < 1000000000ull, "one clock");
        probe.start();
        // Burn a little processor time so that this process shows.
        volatile double sink = 0.0;
        const auto until = juce::Time::getMillisecondCounter() + 1700;
        while (juce::Time::getMillisecondCounter() < until)
            sink = sink + std::sin(static_cast<double>(juce::Time::getMillisecondCounter()));
        const auto samples = probe.samplesSince(started);
        probe.stop();
        expect(samples.size() >= 2 && samples.size() <= 5, "twice a second: " + juce::String(static_cast<int>(samples.size())));
        if (samples.empty())
            return;
        expect(samples.front().timeNs >= started);
        expect(samples.back().timeNs > samples.front().timeNs);
        expect(probe.samplesSince(samples.back().timeNs + 1).empty(), "only the samples from the asked time on");
       #if JUCE_LINUX || JUCE_WINDOWS
        const auto& latest = samples.back();
        expect(! latest.cores.empty(), "load per core");
        expect(latest.cpuTotal >= 0.0f && latest.cpuTotal <= 100.0f);
        expect(latest.busiestCore >= latest.cpuTotal - 0.5f && latest.busiestCore <= 100.0f);
        expect(latest.processCpu > 30.0f && latest.processCpu < 250.0f, "this test kept a core busy: " + juce::String(latest.processCpu));
        expect(latest.memoryFreeMb > 0.0f);
        expect(latest.processMemoryMb > 1.0f);
       #endif
    }
};

static DiagnosticsTests diagnosticsTests;
} // namespace
