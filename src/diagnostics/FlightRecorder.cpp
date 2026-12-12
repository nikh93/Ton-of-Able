#include "FlightRecorder.h"

#include <algorithm>
#include <chrono>
#include <cmath>

static_assert(sizeof(FlightRecorder::Block) == 64, "one cache line per block");

FlightRecorder::FlightRecorder()
{
    diskThread.startThread();
}

FlightRecorder::~FlightRecorder()
{
    live.store(nullptr);
    stopCapture();
    diskThread.stopThread(2000);
}

std::uint64_t FlightRecorder::now() noexcept
{
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

void FlightRecorder::prepare(double sampleRate, int blockSize)
{
    // A capture cannot run across a new device format: it ends with the old one.
    if (captureWanted.load())
        captureDone.store(true);
    if (sampleRate <= 0.0)
        return;
    auto rings = std::make_shared<Rings>();
    rings->sampleRate = sampleRate;
    // Room for the longest capture plus the ring, with a margin for drivers that hand out smaller blocks
    // than announced (beyond it a capture loses its oldest block records, not its audio).
    const auto perSecond = 1.25 * sampleRate / static_cast<double>(std::max(16, blockSize));
    rings->blocks.resize(static_cast<size_t>(juce::jlimit(4096.0, 400000.0, (maximumCaptureSeconds + ringSeconds) * perSecond)));
    rings->audio.setSize(3, static_cast<int>((ringSeconds + 1.0) * sampleRate), false, true, false);
    live.store(rings.get());
    if (current != nullptr)
        retired.push_back(current);
    // The old device has stopped; only a callback that is still returning can hold its rings.
    if (retired.size() > 1)
        retired.erase(retired.begin());
    current = std::move(rings);
    overruns.store(0);
    lateBlocks.store(0);
    totalBlocks.store(0);
}

void FlightRecorder::endBlock(std::uint64_t startNs, std::uint32_t rigNs, std::uint32_t arrangementNs,
                              const float* left, const float* right, const float* dry, int numSamples, float outPeak,
                              const std::uint32_t* trackNanos, int trackCount, bool isPlaying, bool isRecording) noexcept
{
    auto* rings = live.load();
    if (rings == nullptr || numSamples <= 0 || numSamples > 65535)
        return;
    if (rings != previousRings)
    {
        previousRings = rings;
        previousStartNs = 0; // the device was restarted: the pause before this block is no late callback
    }
    const auto written = rings->blocksWritten.load(std::memory_order_relaxed);
    const auto position = rings->samplesWritten.load(std::memory_order_relaxed);
    auto& block = rings->blocks[static_cast<size_t>(written % rings->blocks.size())];
    const auto blockNs = static_cast<std::uint64_t>(static_cast<double>(numSamples) * 1.0e9 / rings->sampleRate);
    const auto total = now() - startNs;

    block.startNs = startNs;
    block.totalNs = static_cast<std::uint32_t>(std::min<std::uint64_t>(total, 0xffffffffu));
    block.rigNs = rigNs;
    block.arrangementNs = arrangementNs;
    block.sample = static_cast<std::uint32_t>(position);
    block.outPeak = outPeak;
    block.samples = static_cast<std::uint16_t>(numSamples);
    block.trackCount = static_cast<std::uint8_t>(juce::jlimit(0, maximumTracks, trackCount));
    for (int index = 0; index < maximumTracks; ++index)
        block.trackMicros[static_cast<size_t>(index)] = index < block.trackCount && trackNanos != nullptr
            ? static_cast<std::uint16_t>(std::min<std::uint32_t>(trackNanos[index] / 1000u, 0xffffu)) : std::uint16_t(0);

    std::uint8_t flags = 0;
    if (total > blockNs)
    {
        flags |= overrun;
        overruns.fetch_add(1, std::memory_order_relaxed);
    }
    // Callbacks come one block apart. Two blocks and more: the driver or the system held this one back.
    if (previousStartNs != 0 && startNs > previousStartNs && startNs - previousStartNs > 2 * previousBlockNs + 1000000)
    {
        flags |= late;
        lateBlocks.fetch_add(1, std::memory_order_relaxed);
    }
    previousStartNs = startNs;
    previousBlockNs = blockNs;
    if (outPeak >= 1.0f)
        flags |= clipped;
    float sum = 0.0f;
    for (int sample = 0; sample < numSamples; ++sample)
        sum += left[sample] + right[sample];
    if (! std::isfinite(sum) || ! std::isfinite(outPeak))
        flags |= nonFinite;
    if (isPlaying)
        flags |= playing;
    if (isRecording)
        flags |= recording;
    if (markWanted.exchange(false, std::memory_order_relaxed))
        flags |= marked;
    block.flags = flags;

    // The last seconds of audio.
    if (const auto capacity = rings->audio.getNumSamples(); numSamples <= capacity)
    {
        const float* sources[] { left, right, dry };
        const auto at = static_cast<int>(position % static_cast<std::uint64_t>(capacity));
        const auto first = std::min(numSamples, capacity - at);
        for (int channel = 0; channel < 3; ++channel)
        {
            juce::FloatVectorOperations::copy(rings->audio.getWritePointer(channel, at), sources[channel], first);
            if (first < numSamples)
                juce::FloatVectorOperations::copy(rings->audio.getWritePointer(channel, 0), sources[channel] + first, numSamples - first);
        }
    }

    // A running capture: the same samples go to disk, from a whole block on.
    writersInFlight.fetch_add(1);
    if (captureWanted.load() && ! captureDone.load(std::memory_order_relaxed))
    {
        if (const auto serial = captureSerial.load(); serial != seenCapture)
        {
            seenCapture = serial;
            captureFirstBlock.store(written);
            captureFirstSample.store(static_cast<std::uint32_t>(position));
        }
        if (auto* writer = activeWriter.load(); writer != nullptr && capturedSamples.load(std::memory_order_relaxed) < captureLimit.load(std::memory_order_relaxed))
        {
            const float* channels[] { left, right, dry };
            if (! writer->write(channels, numSamples))
                captureGaps.store(true);
            capturedSamples.fetch_add(numSamples, std::memory_order_relaxed);
            captureEndBlock.store(written + 1);
        }
        else
            captureDone.store(true);
    }
    writersInFlight.fetch_sub(1);

    rings->samplesWritten.store(position + static_cast<std::uint64_t>(numSamples), std::memory_order_release);
    rings->blocksWritten.store(written + 1, std::memory_order_release);
    totalBlocks.fetch_add(1, std::memory_order_relaxed);
}

juce::Result FlightRecorder::startCapture(const juce::File& wav)
{
    if (captureWanted.load())
        return juce::Result::fail("A capture is running already.");
    if (current == nullptr || current->sampleRate <= 0.0)
        return juce::Result::fail("No audio device is running.");
    wav.getParentDirectory().createDirectory();
    wav.deleteFile();
    auto stream = std::unique_ptr<juce::OutputStream>(wav.createOutputStream());
    if (stream == nullptr)
        return juce::Result::fail("The capture file cannot be created: " + wav.getFullPathName());
    juce::WavAudioFormat format;
    const auto options = juce::AudioFormatWriterOptions {}.withSampleRate(current->sampleRate).withNumChannels(3).withBitsPerSample(24);
    auto writer = format.createWriterFor(stream, options);
    if (writer == nullptr)
        return juce::Result::fail("The capture file cannot be written: " + wav.getFullPathName());
    captureWriter = std::make_unique<juce::AudioFormatWriter::ThreadedWriter>(writer.release(), diskThread, 1 << 16);
    captureFile = wav;
    captureRings = current;
    captureGaps.store(false);
    captureDone.store(false);
    capturedSamples.store(0);
    captureLimit.store(static_cast<juce::int64>(maximumCaptureSeconds * current->sampleRate));
    captureFirstBlock.store(0);
    captureEndBlock.store(0);
    activeWriter.store(captureWriter.get());
    captureSerial.fetch_add(1);
    captureWanted.store(true);
    return juce::Result::ok();
}

double FlightRecorder::capturedSeconds() const noexcept
{
    return captureRings != nullptr && captureRings->sampleRate > 0.0 ? static_cast<double>(capturedSamples.load()) / captureRings->sampleRate : 0.0;
}

std::vector<FlightRecorder::Block> FlightRecorder::copyBlocks(const Rings& rings, std::uint64_t from, std::uint64_t to)
{
    const auto capacity = static_cast<std::uint64_t>(rings.blocks.size());
    // Keep clear of the oldest blocks: the audio thread writes there next.
    const auto oldest = to > capacity - capacity / 16 ? to - (capacity - capacity / 16) : 0;
    from = std::max(from, oldest);
    std::vector<Block> blocks;
    if (to > from)
        blocks.reserve(static_cast<size_t>(to - from));
    for (auto index = from; index < to; ++index)
        blocks.push_back(rings.blocks[static_cast<size_t>(index % capacity)]);
    return blocks;
}

FlightRecorder::Capture FlightRecorder::stopCapture()
{
    Capture capture;
    if (! captureWanted.exchange(false))
        return capture;
    // No callback may still write into the writer that is closed now.
    activeWriter.store(nullptr);
    for (int spin = 0; writersInFlight.load() != 0 && spin < 2000; ++spin)
        juce::Thread::sleep(1);
    captureWriter.reset(); // drains the FIFO and finalises the header
    captureDone.store(false);
    if (captureRings == nullptr)
        return capture;
    capture.sampleRate = captureRings->sampleRate;
    capture.blocks = copyBlocks(*captureRings, captureFirstBlock.load(), captureEndBlock.load());
    capture.wav = captureFile;
    capture.firstSample = captureFirstSample.load();
    capture.audioSamples = capturedSamples.load();
    capture.audioGaps = captureGaps.load();
    capture.referenceNs = now();
    capture.referenceTime = juce::Time::getCurrentTime();
    captureRings.reset();
    return capture;
}

FlightRecorder::Capture FlightRecorder::takeLast(double seconds) const
{
    Capture capture;
    const auto rings = current;
    if (rings == nullptr)
        return capture;
    capture.referenceNs = now();
    capture.referenceTime = juce::Time::getCurrentTime();
    capture.sampleRate = rings->sampleRate;
    const auto to = rings->blocksWritten.load(std::memory_order_acquire);
    if (to == 0)
        return capture;
    const auto capacity = rings->audio.getNumSamples();
    const auto wanted = static_cast<juce::int64>(std::min(seconds * rings->sampleRate, static_cast<double>(capacity) - 0.5 * rings->sampleRate));
    // Whole blocks, back from the newest, as far as the audio ring reaches.
    const auto blockCapacity = static_cast<std::uint64_t>(rings->blocks.size());
    auto from = to;
    juce::int64 samples = 0;
    while (from > 0 && to - from < blockCapacity - blockCapacity / 16)
    {
        const auto length = rings->blocks[static_cast<size_t>((from - 1) % blockCapacity)].samples;
        if (samples + length > wanted)
            break;
        samples += length;
        --from;
    }
    capture.blocks = copyBlocks(*rings, from, to);
    if (capture.blocks.empty())
        return capture;
    samples = 0;
    for (const auto& block : capture.blocks)
        samples += block.samples;
    capture.firstSample = capture.blocks.front().sample;
    capture.audioSamples = samples;
    // Where the first of these samples lies in the ring: the 64-bit position of the newest block's end, minus the length.
    const auto written = rings->samplesWritten.load(std::memory_order_acquire);
    const auto end32 = capture.blocks.back().sample + capture.blocks.back().samples;
    const auto end = written - static_cast<std::uint64_t>(static_cast<std::uint32_t>(static_cast<std::uint32_t>(written) - end32));
    const auto start = end - static_cast<std::uint64_t>(samples);
    capture.audio.setSize(3, static_cast<int>(samples), false, true, false);
    const auto at = static_cast<int>(start % static_cast<std::uint64_t>(capacity));
    const auto first = static_cast<int>(std::min<juce::int64>(samples, capacity - at));
    for (int channel = 0; channel < 3; ++channel)
    {
        capture.audio.copyFrom(channel, 0, rings->audio, channel, at, first);
        if (first < samples)
            capture.audio.copyFrom(channel, first, rings->audio, channel, 0, static_cast<int>(samples) - first);
    }
    return capture;
}

FlightRecorder::Counters FlightRecorder::counters() const noexcept
{
    return { totalBlocks.load(std::memory_order_relaxed), overruns.load(std::memory_order_relaxed), lateBlocks.load(std::memory_order_relaxed) };
}
