#include "SimulatedDevices.h"

#include <cmath>

namespace setup::simulation
{
namespace
{
std::atomic<bool> simulationOn { false };

class Device final : public juce::AudioIODevice, private juce::Thread
{
public:
    Device(const juce::String& typeName, DeviceSpec deviceSpec)
        : juce::AudioIODevice(deviceSpec.output, typeName), juce::Thread("Simulated audio"), spec(std::move(deviceSpec)) {}

    ~Device() override { close(); }

    juce::StringArray getOutputChannelNames() override { return { "Output 1", "Output 2" }; }
    juce::StringArray getInputChannelNames() override { return spec.input.isEmpty() ? juce::StringArray() : juce::StringArray { "Input 1", "Input 2" }; }
    juce::Array<double> getAvailableSampleRates() override { return { 44100.0, 48000.0, 96000.0 }; }
    juce::Array<int> getAvailableBufferSizes() override
    {
        juce::Array<int> sizes;
        for (const auto size : spec.bufferSizes)
            sizes.add(size);
        return sizes;
    }
    int getDefaultBufferSize() override { return spec.bufferSizes.empty() ? 480 : spec.bufferSizes.back(); }

    juce::String open(const juce::BigInteger& inputs, const juce::BigInteger& outputs, double rate, int bufferSize) override
    {
        close();
        activeInputs = inputs;
        activeInputs.setRange(2, 62, false);
        if (spec.input.isEmpty())
            activeInputs.clear();
        activeOutputs = outputs;
        activeOutputs.setRange(2, 62, false);
        sampleRate = getAvailableSampleRates().contains(rate) ? rate : 48000.0;
        block = getAvailableBufferSizes().contains(bufferSize) ? bufferSize : getDefaultBufferSize();
        opened = true;
        return {};
    }

    void close() override
    {
        stop();
        opened = false;
    }

    bool isOpen() override { return opened; }

    void start(juce::AudioIODeviceCallback* newCallback) override
    {
        stop();
        if (! opened || newCallback == nullptr)
            return;
        callback = newCallback;
        xruns.store(0);
        callback->audioDeviceAboutToStart(this);
        startThread(juce::Thread::Priority::highest);
    }

    void stop() override
    {
        if (isThreadRunning())
            stopThread(2000);
        if (auto* previous = std::exchange(callback, nullptr))
            previous->audioDeviceStopped();
    }

    bool isPlaying() override { return callback != nullptr; }
    juce::String getLastError() override { return {}; }
    int getCurrentBufferSizeSamples() override { return block; }
    double getCurrentSampleRate() override { return sampleRate; }
    int getCurrentBitDepth() override { return 24; }
    juce::BigInteger getActiveOutputChannels() const override { return activeOutputs; }
    juce::BigInteger getActiveInputChannels() const override { return activeInputs; }
    int getOutputLatencyInSamples() override { return spec.outputLatency; }
    int getInputLatencyInSamples() override { return spec.inputLatency; }
    int getXRunCount() const noexcept override { return xruns.load(); }

private:
    void run() override
    {
        const auto numInputs = activeInputs.countNumberOfSetBits();
        const auto numOutputs = activeOutputs.countNumberOfSetBits();
        juce::AudioBuffer<float> in(std::max(1, numInputs), block), out(std::max(1, numOutputs), block);
        // What leaves the output arrives at the input this many samples later.
        const auto loopDelay = spec.inputLatency + spec.outputLatency + block + spec.hiddenLatency;
        std::vector<float> line(static_cast<size_t>(loopDelay + block), 0.0f);
        size_t writeIndex = 0;
        double phase = 0.0, strum = 0.0, howlPhase = 0.0;
        const auto blockSeconds = block / sampleRate;
        auto next = juce::Time::getMillisecondCounterHiRes();
        int sinceDropout = 0;

        while (! threadShouldExit())
        {
            const auto loop = controls().cableLoop.load();
            const auto guitar = controls().guitarPeak.load();
            const auto howlLevel = controls().howl.load();
            for (int i = 0; i < block; ++i)
            {
                // The delayed output, or a guitar that is strummed twice a second.
                const auto readIndex = (writeIndex + static_cast<size_t>(i)) % line.size();
                float sample = loop ? line[readIndex] : 0.0f;
                if (loop && howlLevel > 0.0f)
                {
                    sample += static_cast<float>(howlLevel * std::sin(howlPhase));
                    howlPhase += juce::MathConstants<double>::twoPi * 2300.0 / sampleRate;
                }
                if (! loop && guitar > 0.0f)
                {
                    const auto envelope = std::exp(-5.0 * strum);
                    sample = static_cast<float>(guitar * envelope * (0.6 * std::sin(phase) + 0.3 * std::sin(2.0 * phase) + 0.1 * std::sin(3.0 * phase)));
                    phase += juce::MathConstants<double>::twoPi * 146.83 / sampleRate;
                    strum += 1.0 / sampleRate;
                    if (strum >= 0.5) strum = 0.0;
                }
                in.setSample(0, i, sample);
                for (int channel = 1; channel < in.getNumChannels(); ++channel)
                    in.setSample(channel, i, 0.0f);
            }
            out.clear();
            juce::AudioIODeviceCallbackContext context;
            callback->audioDeviceIOCallbackWithContext(in.getArrayOfReadPointers(), numInputs, out.getArrayOfWritePointers(), numOutputs, block, context);
            for (int i = 0; i < block; ++i)
            {
                line[(writeIndex + static_cast<size_t>(loopDelay) + static_cast<size_t>(i)) % line.size()] = out.getSample(0, i);
            }
            writeIndex = (writeIndex + static_cast<size_t>(block)) % line.size();

            // Too small a buffer for this "driver": it drops out now and then.
            if (block < spec.smallestStableBuffer && ++sinceDropout * blockSeconds > 0.25)
            {
                sinceDropout = 0;
                xruns.fetch_add(1);
            }
            next += blockSeconds * 1000.0;
            const auto wait = next - juce::Time::getMillisecondCounterHiRes();
            if (wait > 0.5)
                juce::Thread::sleep(static_cast<int>(wait));
            else if (wait < -200.0)
                next = juce::Time::getMillisecondCounterHiRes();
        }
    }

    DeviceSpec spec;
    juce::AudioIODeviceCallback* callback = nullptr;
    juce::BigInteger activeInputs, activeOutputs;
    double sampleRate = 48000.0;
    int block = 480;
    bool opened = false;
    std::atomic<int> xruns { 0 };
};

class Type final : public juce::AudioIODeviceType
{
public:
    Type(const juce::String& name, std::vector<DeviceSpec> deviceSpecs) : juce::AudioIODeviceType(name), specs(std::move(deviceSpecs)) {}

    void scanForDevices() override {}
    juce::StringArray getDeviceNames(bool wantInputNames) const override
    {
        juce::StringArray names;
        for (const auto& spec : specs)
            if (const auto& name = wantInputNames ? spec.input : spec.output; name.isNotEmpty())
                names.addIfNotAlreadyThere(name);
        return names;
    }
    int getDefaultDeviceIndex(bool) const override { return 0; }
    int getIndexOfDevice(juce::AudioIODevice* device, bool asInput) const override
    {
        if (device == nullptr)
            return -1;
        for (const auto& spec : specs)
            if (spec.output == device->getName())
                return getDeviceNames(asInput).indexOf(asInput ? spec.input : spec.output);
        return -1;
    }
    bool hasSeparateInputsAndOutputs() const override { return getTypeName() != "ASIO"; }
    juce::AudioIODevice* createDevice(const juce::String& outputName, const juce::String& inputName) override
    {
        for (const auto& spec : specs)
            if (spec.output == outputName || (outputName.isEmpty() && spec.input == inputName))
            {
                auto copy = spec;
                // Another device's input (e.g. the system default) still records.
                if (hasSeparateInputsAndOutputs())
                    copy.input = inputName;
                return new Device(getTypeName(), copy);
            }
        return nullptr;
    }

private:
    std::vector<DeviceSpec> specs;
};
} // namespace

Controls& controls()
{
    static Controls instance;
    return instance;
}

void enable() { simulationOn.store(true); }
bool enabled() { return simulationOn.load(); }

std::unique_ptr<juce::AudioIODeviceType> createDeviceType(const juce::String& typeName, std::vector<DeviceSpec> devices)
{
    return std::make_unique<Type>(typeName, std::move(devices));
}

std::vector<std::unique_ptr<juce::AudioIODeviceType>> createDeviceTypes()
{
    const juce::String scarlettOut = "Lautsprecher (Scarlett 2i2 USB)", scarlettIn = "Analogue 1 + 2 (Scarlett 2i2 USB)";
    const juce::String onboardOut = "Lautsprecher (Realtek(R) Audio)", onboardIn = "Mikrofon (Realtek(R) Audio)";
    const juce::String headsetOut = juce::String::fromUTF8("Kopfh\xc3\xb6rer (WH-1000XM4)");

    std::vector<std::unique_ptr<juce::AudioIODeviceType>> types;
    // The interface's own driver: stable down to 64 samples, a little slower than it claims.
    types.push_back(createDeviceType("ASIO", { { "Focusrite USB ASIO", "Focusrite USB ASIO", { 32, 64, 96, 128, 192, 256, 512, 1024 }, 96, 72, 46, 64 } }));
    types.push_back(createDeviceType("Windows Audio (Exclusive Mode)", {
        { scarlettOut, scarlettIn, { 144, 192, 240, 480 }, 132, 132, 60, 192 },
        { onboardOut, onboardIn, { 144, 192, 240, 480 }, 160, 240, 90, 240 },
        { headsetOut, {}, { 480, 960 }, 480, 7200, 0, 0 } }));
    types.push_back(createDeviceType("Windows Audio (Low Latency Mode)", {
        { scarlettOut, scarlettIn, { 240, 480 }, 240, 480, 60, 0 },
        { onboardOut, onboardIn, { 480 }, 240, 480, 90, 0 },
        { headsetOut, {}, { 480 }, 480, 7200, 0, 0 } }));
    types.push_back(createDeviceType("Windows Audio", {
        { scarlettOut, scarlettIn, { 480 }, 480, 960, 60, 0 },
        { onboardOut, onboardIn, { 480 }, 480, 960, 90, 0 },
        { headsetOut, {}, { 480 }, 480, 7200, 0, 0 } }));
    return types;
}
} // namespace setup::simulation
