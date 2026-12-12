#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

#include <juce_audio_formats/juce_audio_formats.h>

/** Always-on record of how the audio callback ran, block by block, and of what
    was heard: the basis of a problem report.

    The audio thread writes one Block per callback and the last seconds of audio
    (left, right and the rig's dry input) into rings; nothing is allocated or
    locked there. The message thread copies a range out of the rings ("that was
    it": the last 30 seconds) or runs a capture of up to three minutes, whose
    audio goes to disk through a bounded FIFO.

    Every block names the position of its first sample (Block::sample), so
    timing and audio share one time line. */
class FlightRecorder final
{
public:
    static constexpr int maximumTracks = 16;
    static constexpr double ringSeconds = 30.0;
    static constexpr double maximumCaptureSeconds = 180.0;

    enum Flag : std::uint8_t
    {
        overrun = 1,    // the callback took longer than its block lasts: a dropout
        late = 2,       // the callback came much later than its turn (driver, system)
        clipped = 4,    // the output reached full scale
        nonFinite = 8,  // NaN or infinity in the output
        playing = 16,   // the arrangement played
        recording = 32, // the arrangement recorded
        marked = 64     // the user pressed "now"
    };

    struct Block
    {
        std::uint64_t startNs = 0;       // callback entry (steady clock)
        std::uint32_t totalNs = 0;       // whole callback
        std::uint32_t rigNs = 0;         // live rig
        std::uint32_t arrangementNs = 0; // all tracks
        std::uint32_t sample = 0;        // samples before this block (running count, wraps)
        float outPeak = 0.0f;
        std::uint16_t samples = 0;
        std::uint8_t flags = 0;
        std::uint8_t trackCount = 0;
        std::array<std::uint16_t, maximumTracks> trackMicros {}; // per track: instrument and chain (saturating)
    };

    struct Capture
    {
        double sampleRate = 0.0;
        std::vector<Block> blocks;       // in time order
        juce::AudioBuffer<float> audio;  // left, right, dry - or empty with the audio in wav
        juce::File wav;                  // left, right, dry (a capture that ran to disk)
        std::uint32_t firstSample = 0;   // Block::sample of the first sample of the audio
        juce::int64 audioSamples = 0;
        bool audioGaps = false;          // the disk was too slow: audio and blocks no longer line up
        std::uint64_t referenceNs = 0;   // steady clock ...
        juce::Time referenceTime;        // ... and the wall clock at the same moment
        [[nodiscard]] bool isEmpty() const noexcept { return blocks.empty(); }
    };

    struct Counters
    {
        std::uint64_t blocks = 0, overruns = 0, late = 0;
    };

    FlightRecorder();
    ~FlightRecorder();
    FlightRecorder(const FlightRecorder&) = delete;
    FlightRecorder& operator=(const FlightRecorder&) = delete;

    /** Message thread, before the device starts: sizes the rings. A running capture ends here. */
    void prepare(double sampleRate, int blockSize);

    [[nodiscard]] static std::uint64_t now() noexcept;

    /** Audio thread, at the end of every callback. left/right/dry hold numSamples samples. */
    void endBlock(std::uint64_t startNs, std::uint32_t rigNs, std::uint32_t arrangementNs,
                  const float* left, const float* right, const float* dry, int numSamples, float outPeak,
                  const std::uint32_t* trackNanos, int trackCount, bool isPlaying, bool isRecording) noexcept;

    // Message thread.
    juce::Result startCapture(const juce::File& wav);
    /** Ends the capture and returns it (empty if none ran). */
    Capture stopCapture();
    [[nodiscard]] bool isCapturing() const noexcept { return captureWanted.load(); }
    [[nodiscard]] double capturedSeconds() const noexcept;
    /** The capture reached maximumCaptureSeconds (or its device stopped): time to stop it. */
    [[nodiscard]] bool captureEnded() const noexcept { return captureDone.load(); }
    /** Marks the next block: "this is what I mean". */
    void addMarker() noexcept { markWanted.store(true); }
    /** A copy of the last seconds out of the rings. */
    [[nodiscard]] Capture takeLast(double seconds = ringSeconds) const;
    [[nodiscard]] Counters counters() const noexcept;

private:
    struct Rings
    {
        std::vector<Block> blocks;
        juce::AudioBuffer<float> audio; // three channels
        double sampleRate = 0.0;
        std::atomic<std::uint64_t> blocksWritten { 0 };
        std::atomic<std::uint64_t> samplesWritten { 0 };
    };

    [[nodiscard]] static std::vector<Block> copyBlocks(const Rings&, std::uint64_t from, std::uint64_t to);

    std::shared_ptr<Rings> current, captureRings;
    std::vector<std::shared_ptr<Rings>> retired; // a callback of the old device may still hold them
    std::atomic<Rings*> live { nullptr };

    // Audio thread only.
    const Rings* previousRings = nullptr;
    std::uint64_t previousStartNs = 0;
    std::uint64_t previousBlockNs = 0;
    std::uint32_t seenCapture = 0;   // the capture whose first block has been noted

    std::atomic<std::uint64_t> overruns { 0 }, lateBlocks { 0 }, totalBlocks { 0 };
    std::atomic<bool> markWanted { false };

    juce::TimeSliceThread diskThread { "Problem report writer" };
    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> captureWriter;
    std::atomic<juce::AudioFormatWriter::ThreadedWriter*> activeWriter { nullptr };
    std::atomic<int> writersInFlight { 0 };
    std::atomic<bool> captureWanted { false }, captureDone { false }, captureGaps { false };
    std::atomic<std::uint64_t> captureFirstBlock { 0 }, captureEndBlock { 0 };
    std::atomic<std::uint32_t> captureFirstSample { 0 }, captureSerial { 0 };
    std::atomic<juce::int64> capturedSamples { 0 }, captureLimit { 0 };
    juce::File captureFile;
};
