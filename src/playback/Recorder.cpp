#include "Recorder.h"

Recorder::Recorder()
{
    diskThread.startThread();
}

Recorder::~Recorder()
{
    stop();
    while (callbacksInFlight.load(std::memory_order_acquire) != 0)
        juce::Thread::yield();
    finaliseStoppedRecordings();
    diskThread.stopThread(2000);
}

juce::Result Recorder::start(const juce::File& target, const double sampleRate, const unsigned int numChannels)
{
    if (sampleRate <= 0.0 || numChannels == 0)
        return juce::Result::fail("Invalid recording format.");
    if (isRecording())
        return juce::Result::fail("Recording is already active.");
    if (! target.getParentDirectory().exists() && ! target.getParentDirectory().createDirectory())
        return juce::Result::fail("Recording directory cannot be created.");
    // Close earlier takes first (the target may be one of them), then replace
    // an existing file: an output stream on it would append after the old audio.
    finaliseStoppedRecordings();
    if (target.existsAsFile() && ! target.deleteFile())
        return juce::Result::fail("Recording destination cannot be replaced (file in use?).");

    auto stream = std::unique_ptr<juce::FileOutputStream>(target.createOutputStream());
    if (stream == nullptr || ! stream->openedOk())
        return juce::Result::fail("Recording destination cannot be opened.");

    juce::WavAudioFormat wav;
    auto* rawWriter = wav.createWriterFor(stream.release(), sampleRate, numChannels, 24, {}, 0);
    if (rawWriter == nullptr)
        return juce::Result::fail("Could not create WAV writer.");

    auto session = std::make_unique<Session>();
    session->writer = std::make_unique<juce::AudioFormatWriter::ThreadedWriter>(rawWriter, diskThread, 32768);
    auto* published = session->writer.get();
    {
        const juce::ScopedLock lock(sessionLock);
        sessions.push_back(std::move(session));
    }
    activeChannelCount.store(numChannels, std::memory_order_release);
    activeWriter.store(published, std::memory_order_release);
    return juce::Result::ok();
}

void Recorder::stop() noexcept
{
    activeWriter.store(nullptr);
    activeChannelCount.store(0, std::memory_order_release);
}
bool Recorder::isRecording() const noexcept { return activeWriter.load(std::memory_order_acquire) != nullptr; }

void Recorder::process(const float* const* channels, const int numChannels, const int numSamples) noexcept
{
    callbacksInFlight.fetch_add(1);
    const auto expectedChannels = activeChannelCount.load(std::memory_order_acquire);
    if (auto* writer = activeWriter.load(); writer != nullptr && channels != nullptr && numChannels >= static_cast<int>(expectedChannels) && expectedChannels > 0 && numSamples > 0)
        writer->write(channels, numSamples);
    callbacksInFlight.fetch_sub(1);
}

void Recorder::process(const juce::AudioBuffer<float>& buffer) noexcept
{
    process(buffer.getArrayOfReadPointers(), buffer.getNumChannels(), buffer.getNumSamples());
}

void Recorder::finaliseStoppedRecordings()
{
    if (isRecording())
        return;
    // A callback that started before stop() may still be writing; one that
    // starts afterwards sees no writer.
    for (int spin = 0; callbacksInFlight.load() != 0 && spin < 2000; ++spin)
        juce::Thread::sleep(1);
    if (callbacksInFlight.load() != 0)
        return; // a stalled driver thread: closed at shutdown instead
    const juce::ScopedLock lock(sessionLock);
    sessions.clear(); // ThreadedWriter destructor drains its FIFO and finalises WAV headers.
}
