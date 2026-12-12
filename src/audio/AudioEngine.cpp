#include "AudioEngine.h"

#include "config/AppPaths.h"
#include "diagnostics/CrashHandler.h"
#include "presets/PresetManager.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

AudioEngine::AudioEngine()
{
    keyboardMidi.ensureSize(4096);
    machine.start();
    const auto dataDirectory = apppaths::folderIn(juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory));
    dataDirectory.createDirectory();
    logger.start(dataDirectory.getChildFile("JamFoundry.log"));
    crashlog::install(logger.file());
    juce::Logger::setCurrentLogger(&juceLogForwarder);
    logger.log(Logger::Level::info, "JamFoundry started on " + juce::SystemStats::getOperatingSystemName()
               + (juce::SystemStats::isOperatingSystem64Bit() ? " (64 bit)" : " (32 bit)") + ", CPU " + juce::SystemStats::getCpuModel()
               + ", build " + juce::String(__DATE__) + " " + juce::String(__TIME__) + ", log " + logger.file().getFullPathName());
    // The initial device selection happens outside the audio callback. One mono
    // input feeds two physical outputs; processors will operate on mono only.
    // A second input is opened by default for dry arrangement tracks.
    const auto savedDeviceState = settings.loadAudioDeviceState();
    logger.log(Logger::Level::info, "[Device] saved state: " + (savedDeviceState != nullptr
        ? savedDeviceState->toString(juce::XmlElement::TextFormat().singleLine().withoutHeader()) : juce::String("none")));
    const auto error = manager.initialise(2, 2, savedDeviceState.get(), true);
    logger.log(error.isEmpty() ? Logger::Level::info : Logger::Level::error,
               "[Device] initialise: " + (error.isEmpty() ? juce::String("ok") : error) + "; " + manager.describeCurrentSetup());
    if (error.isNotEmpty())
    {
        const juce::ScopedLock lock(errorLock);
        lastDeviceError = error;
    }

    // A saved driver choice that still opens is the user's and is kept. Only
    // without one (first start, or its device is gone and JUCE fell back to a
    // default) the low-latency order below picks the driver.
    const auto savedChoiceOpened = [&]
    {
        auto* device = manager.getCurrentAudioDevice();
        return savedDeviceState != nullptr && device != nullptr && device->isOpen()
            && manager.getCurrentAudioDeviceType() == savedDeviceState->getStringAttribute("deviceType");
    }();
    const auto switchedType = ! savedChoiceOpened && preferLowLatencyDeviceType();
    if (savedDeviceState == nullptr || switchedType)
    {
        if (auto* device = manager.getCurrentAudioDevice())
        {
            auto setup = manager.getAudioDeviceSetup();
            const auto rates = device->getAvailableSampleRates();
            if (rates.contains(48000.0))
                setup.sampleRate = 48000.0;

            // Smallest buffer of at least 64 samples; below that NAM risks dropouts.
            const auto bufferSizes = device->getAvailableBufferSizes();
            int chosen = 0;
            for (const auto size : bufferSizes)
                if (size >= 64 && (chosen == 0 || size < chosen))
                    chosen = size;
            if (chosen == 0 && !bufferSizes.isEmpty())
                chosen = bufferSizes[0];
            if (chosen > 0)
                setup.bufferSize = chosen;

            logger.log(Logger::Level::info, "[Device] choosing " + juce::String(setup.sampleRate) + " Hz, buffer " + juce::String(setup.bufferSize));
            const auto setupError = manager.setAudioDeviceSetup(setup, true);
            if (setupError.isNotEmpty())
                logger.log(Logger::Level::error, "[Device] setAudioDeviceSetup: " + setupError);
        }
    }
    activateDefaultChannelsIfNoneActive();
    logger.log(Logger::Level::info, "[Device] in use: " + manager.describeCurrentSetup());
    if (const auto saved = settings.loadUiState().getChildWithName("audioSetup"); saved.isValid())
    {
        liveInput.store(juce::jlimit(0, setup::Probe::channels - 1, static_cast<int>(saved.getProperty("liveInput", 0))));
        measuredFor = saved.getProperty("measuredFor").toString();
        measuredRoundTrip = saved.getProperty("roundTripSamples", -1);
    }
    manager.addChangeListener(this);
    manager.addAudioCallback(this);
    manager.addMidiInputDeviceCallback({}, this);
    enableMidiInputs();
}

AudioEngine::~AudioEngine()
{
    logger.log(Logger::Level::info, "Shutting down");
    manager.removeChangeListener(this);
    manager.removeAudioCallback(this);
    manager.removeMidiInputDeviceCallback({}, this);
    if (const auto state = manager.createStateXml())
        settings.saveAudioDeviceState(*state);
    manager.closeAudioDevice();
    recorder.stop();
    recorder.finaliseStoppedRecordings();
    logger.log(Logger::Level::info, "Clean exit");
    juce::Logger::setCurrentLogger(nullptr);
    logger.stop();
    settings.flush();
}

void AudioEngine::handleIncomingMidiMessage(juce::MidiInput*, const juce::MidiMessage& message)
{
    if (! message.isActiveSense() && ! message.isMidiClock())
        keyboardCollector.addMessageToQueue(message);
}

void AudioEngine::enableMidiInputs()
{
    for (const auto& device : juce::MidiInput::getAvailableDevices())
        if (! manager.isMidiInputDeviceEnabled(device.identifier))
            manager.setMidiInputDeviceEnabled(device.identifier, true);
}

juce::Result AudioEngine::startRecording(const juce::File& target)
{
    auto* device = manager.getCurrentAudioDevice();
    if (device == nullptr || ! device->isOpen())
        return juce::Result::fail(juce::String(juce::CharPointer_UTF8("Kein Audioger\xc3\xa4t ge\xc3\xb6" "ffnet.")));
    const auto result = recorder.start(target, device->getCurrentSampleRate(), 2);
    if (result.wasOk())
        recordingSampleRate = device->getCurrentSampleRate();
    return result;
}

void AudioEngine::stopRecording()
{
    recorder.stop();
    recorder.finaliseStoppedRecordings();
}

AudioEngine::MeterSnapshot AudioEngine::meterSnapshot() const noexcept
{
    return {
        inputPeak.load(std::memory_order_relaxed),
        outputPeak.load(std::memory_order_relaxed),
        manager.getCpuUsage()
    };
}

double AudioEngine::estimatedLatencyMilliseconds() const
{
    auto* device = manager.getCurrentAudioDevice();
    if (device == nullptr || ! device->isOpen() || device->getCurrentSampleRate() <= 0.0)
        return -1.0;
    // A loopback measurement is the truth; otherwise the driver's word is taken.
    const auto measured = measuredRoundTripSamples();
    const auto samples = (measured >= 0 ? measured : reportedRoundTripSamples()) + rig.latencySamples();
    return static_cast<double>(samples) * 1000.0 / device->getCurrentSampleRate();
}

int AudioEngine::reportedRoundTripSamples() const
{
    auto* device = manager.getCurrentAudioDevice();
    if (device == nullptr || ! device->isOpen())
        return -1;
    return device->getInputLatencyInSamples() + device->getCurrentBufferSizeSamples() + device->getOutputLatencyInSamples();
}

namespace
{
// Everything a measured latency depends on.
juce::String setupKey(const juce::AudioDeviceManager& manager)
{
    auto* device = manager.getCurrentAudioDevice();
    if (device == nullptr || ! device->isOpen())
        return {};
    const auto setup = manager.getAudioDeviceSetup();
    return manager.getCurrentAudioDeviceType() + "|" + setup.outputDeviceName + "|" + setup.inputDeviceName + "|"
         + juce::String(device->getCurrentSampleRate(), 0) + "|" + juce::String(device->getCurrentBufferSizeSamples());
}

void storeAudioSetup(AppSettings& settings, const std::function<void(juce::ValueTree&)>& change)
{
    auto uiState = settings.loadUiState();
    if (! uiState.isValid())
        uiState = juce::ValueTree("uiState");
    auto node = uiState.getOrCreateChildWithName("audioSetup", nullptr);
    change(node);
    settings.saveUiState(uiState);
}
} // namespace

int AudioEngine::measuredRoundTripSamples() const
{
    return measuredRoundTrip >= 0 && measuredFor.isNotEmpty() && measuredFor == setupKey(manager) ? measuredRoundTrip : -1;
}

void AudioEngine::storeMeasuredRoundTrip(int samples)
{
    measuredRoundTrip = samples;
    measuredFor = setupKey(manager);
    logger.log(Logger::Level::info, "[Setup] measured round trip " + juce::String(samples) + " samples (driver reports "
               + juce::String(reportedRoundTripSamples()) + ") for " + measuredFor);
    storeAudioSetup(settings, [this](juce::ValueTree& node)
    {
        node.setProperty("measuredFor", measuredFor, nullptr);
        node.setProperty("roundTripSamples", measuredRoundTrip, nullptr);
    });
}

void AudioEngine::setLiveInputChannel(int channel)
{
    channel = juce::jlimit(0, setup::Probe::channels - 1, channel);
    if (liveInput.exchange(channel) == channel)
        return;
    logger.log(Logger::Level::info, "[Setup] rig listens to input " + juce::String(channel + 1));
    storeAudioSetup(settings, [channel](juce::ValueTree& node) { node.setProperty("liveInput", channel, nullptr); });
}

void AudioEngine::saveDeviceState()
{
    if (const auto state = manager.createStateXml())
        settings.saveAudioDeviceState(*state);
    settings.flush();
}

void AudioEngine::resetStability()
{
    performanceMonitor.reset();
    probe.resetLateCallbacks();
    auto* device = manager.getCurrentAudioDevice();
    xrunBaseline = device != nullptr ? std::max(0, device->getXRunCount()) : 0;
}

AudioEngine::Stability AudioEngine::stability() const
{
    Stability result;
    auto* device = manager.getCurrentAudioDevice();
    if (device == nullptr || ! device->isOpen() || device->getCurrentSampleRate() <= 0.0)
        return result;
    const auto snapshot = performanceMonitor.snapshot();
    const auto blockMs = 1000.0 * device->getCurrentBufferSizeSamples() / device->getCurrentSampleRate();
    result.running = snapshot.processedBlocks > 0;
    result.peakLoad = blockMs > 0.0 ? snapshot.secondPeakMilliseconds / blockMs : 0.0;
    // A callback that took longer than its block has certainly dropped out, even if the driver keeps quiet about it.
    result.dropouts = std::max(0, device->getXRunCount() - xrunBaseline) + probe.lateCallbacks()
                    + static_cast<int>(std::min<unsigned long long>(snapshot.xruns, 1000))
                    + (blockMs > 0.0 && snapshot.secondPeakMilliseconds > blockMs ? 1 : 0);
    return result;
}

juce::String AudioEngine::lastError() const
{
    const juce::ScopedLock lock(errorLock);
    return lastDeviceError;
}

void AudioEngine::audioDeviceAboutToStart(juce::AudioIODevice* device)
{
    const auto* messageManager = juce::MessageManager::getInstanceWithoutCreating();
    const auto onMessageThread = messageManager != nullptr && messageManager->isThisTheMessageThread();
    logger.log(onMessageThread ? Logger::Level::info : Logger::Level::warning,
               "[Device] about to start called on " + juce::String(onMessageThread ? "the message thread" : "a driver thread")
               + (callbacksInFlight.load() > 0 ? ", WHILE an audio callback is still running" : "")
               + (deviceRunning.load() ? ", without a stop since the last start" : ""));
    deviceRunning.store(false);
    const auto rate = device->getCurrentSampleRate();
    const auto block = device->getCurrentBufferSizeSamples();
    activeSampleRate.store(rate, std::memory_order_relaxed);
    if (recorder.isRecording() && std::abs(rate - recordingSampleRate) > 1.0e-6)
    {
        // The file's header names the old rate; audio at the new one would play at the wrong speed.
        recorder.stop();
        recorder.finaliseStoppedRecordings();
        logger.log(Logger::Level::warning, "[Device] sample rate changed from " + juce::String(recordingSampleRate) + " to "
                   + juce::String(rate) + " Hz during a rig recording; recording stopped");
    }
    filePlayer.setOutputSampleRate(rate);
    monoBuffer.setSize(1, block, false, false, true);
    dryBuffer.setSize(1, block, false, false, true);
    flight.prepare(rate, block);
    stereoBuffer.setSize(2, block, false, false, true);
    keyboardCollector.reset(rate);
    probe.prepare(rate);
    rig.prepare(rate, block);
    arrangementEngine.prepare(rate, block);
    inputPeak.store(0.0f, std::memory_order_relaxed);
    outputPeak.store(0.0f, std::memory_order_relaxed);
    firstCallbackLogged.store(false, std::memory_order_relaxed);
    oversizedBlockLogged.store(false, std::memory_order_relaxed);
    concurrentCallbackLogged.store(false);
    callbackWhileStoppedLogged.store(false);
    channelMismatchLogged.store(false);
    announcedInputs.store(device->getActiveInputChannels().countNumberOfSetBits());
    announcedOutputs.store(device->getActiveOutputChannels().countNumberOfSetBits());
    logger.log(Logger::Level::info, "[Device] about to start: " + device->getTypeName() + " \"" + device->getName() + "\", "
               + juce::String(rate) + " Hz, buffer " + juce::String(block) + ", in " + device->getActiveInputChannels().toString(2)
               + " / out " + device->getActiveOutputChannels().toString(2) + ", rig prepared");
    deviceRunning.store(true);
}

void AudioEngine::audioDeviceError(const juce::String& errorMessage)
{
    logger.log(Logger::Level::error, "[Device] driver error: " + errorMessage);
}

void AudioEngine::changeListenerCallback(juce::ChangeBroadcaster*)
{
    logger.log(Logger::Level::info, "[Device] changed: " + manager.describeCurrentSetup());
    activateDefaultChannelsIfNoneActive();
}

void AudioEngine::activateDefaultChannelsIfNoneActive()
{
    // A channel selection saved for another device (e.g. outputs 3/4 of an
    // 8-channel driver) can leave none active on a device with fewer channels.
    // The settings dialog hides the list when there is nothing to choose, so
    // the user could not fix it there. Once per device, fall back to defaults.
    auto* device = manager.getCurrentAudioDevice();
    if (device == nullptr || ! device->isOpen())
        return;
    auto setup = manager.getAudioDeviceSetup();
    const auto noOutputs = ! device->getOutputChannelNames().isEmpty() && setup.outputChannels.isZero();
    const auto noInputs = ! device->getInputChannelNames().isEmpty() && setup.inputChannels.isZero();
    const auto key = device->getTypeName() + "/" + device->getName();
    if (! (noOutputs || noInputs) || defaultChannelsTriedFor == key)
        return;
    defaultChannelsTriedFor = key;
    setup.useDefaultOutputChannels = noOutputs;
    setup.useDefaultInputChannels = noInputs;
    const auto error = manager.setAudioDeviceSetup(setup, true);
    logger.log(error.isEmpty() ? Logger::Level::info : Logger::Level::error,
               "[Device] no active " + juce::String(noOutputs && noInputs ? "inputs or outputs" : noOutputs ? "outputs" : "inputs")
               + " on \"" + device->getName() + "\"; enabled the default channels"
               + (error.isEmpty() ? juce::String() : ": " + error) + "; " + manager.describeCurrentSetup());
}

void AudioEngine::audioDeviceStopped()
{
    deviceRunning.store(false);
    logger.log(callbacksInFlight.load() > 0 ? Logger::Level::warning : Logger::Level::info,
               juce::String("[Device] stopped") + (callbacksInFlight.load() > 0 ? " WHILE an audio callback is still running" : ""));
    inputPeak.store(0.0f, std::memory_order_relaxed);
    outputPeak.store(0.0f, std::memory_order_relaxed);
}

void AudioEngine::audioDeviceIOCallbackWithContext(const float* const* inputChannelData,
                                                    const int numInputChannels,
                                                    float* const* outputChannelData,
                                                    const int numOutputChannels,
                                                    const int numSamples,
                                                    const juce::AudioIODeviceCallbackContext&)
{
    // Host-owned processing avoids allocation, blocking waits, UI and file I/O.
    // VST3 slots use try-locks and dry fallback; third-party plugin internals
    // remain outside that guarantee. Models and IRs are prepared off-thread.
    // Leaves the in-flight count and the crash breadcrumb on every return path.
    struct CallbackScope
    {
        explicit CallbackScope(std::atomic<int>& counter) : count(counter), previous(counter.fetch_add(1)) {}
        ~CallbackScope() { crashlog::setAudioStage("idle"); count.fetch_sub(1); }
        std::atomic<int>& count;
        const int previous;
    } scope(callbacksInFlight);
    crashlog::setAudioStage("callback entry");
    // Signals that ring out (filters, envelopes, reverb tails) end in subnormal
    // numbers, which the CPU computes many times slower: an amp model fed with
    // them costs several times its normal load. Flush them to zero in everything
    // this callback runs, hosted plugins included.
    const juce::ScopedNoDenormals noDenormals;
    const auto blockStartNs = FlightRecorder::now();

    if (scope.previous > 0 && ! concurrentCallbackLogged.exchange(true))
        logger.logRealtime(Logger::Level::error, "[Device] two audio callbacks run at the same time (e.g. an old driver thread still active)");
    if (! deviceRunning.load(std::memory_order_relaxed) && ! callbackWhileStoppedLogged.exchange(true))
        logger.logRealtime(Logger::Level::error, "[Device] audio callback outside aboutToStart/stopped (rig may be preparing)");
    if ((numInputChannels != announcedInputs.load(std::memory_order_relaxed)
         || numOutputChannels != announcedOutputs.load(std::memory_order_relaxed))
        && ! channelMismatchLogged.exchange(true))
    {
        char text[160];
        std::snprintf(text, sizeof(text), "[Device] callback channels %d in / %d out differ from announced %d / %d",
                      numInputChannels, numOutputChannels, announcedInputs.load(), announcedOutputs.load());
        logger.logRealtime(Logger::Level::warning, text);
    }

    performanceMonitor.beginBlock();
    probe.beginCallback(numSamples);
    probe.measureInputs(inputChannelData, numInputChannels, numSamples);
    float inPeak = 0.0f;
    float outPeak = 0.0f;
    // The rig's input: the chosen one of the active inputs, else the first.
    const auto liveChannel = liveInput.load(std::memory_order_relaxed);
    const auto* input = numInputChannels > liveChannel && inputChannelData[liveChannel] != nullptr ? inputChannelData[liveChannel]
                      : numInputChannels > 0 ? inputChannelData[0] : nullptr;

    if (! firstCallbackLogged.exchange(true, std::memory_order_relaxed))
    {
        char text[160];
        std::snprintf(text, sizeof(text), "[Device] first audio callback: %d inputs, %d outputs, %d samples (prepared for %d)",
                      numInputChannels, numOutputChannels, numSamples, monoBuffer.getNumSamples());
        logger.logRealtime(Logger::Level::info, text);
    }

    if (numSamples > monoBuffer.getNumSamples())
    {
        if (! oversizedBlockLogged.exchange(true, std::memory_order_relaxed))
            logger.logRealtime(Logger::Level::warning, "[Device] driver delivered a larger block than announced; output muted");
        // A device must not exceed the buffer size announced in
        // audioDeviceAboutToStart. Fail safely rather than allocate in the
        // callback if a driver violates that contract.
        for (int channel = 0; channel < numOutputChannels; ++channel)
            if (auto* output = outputChannelData[channel])
                juce::FloatVectorOperations::clear(output, numSamples);
        performanceMonitor.reportXrun();
        performanceMonitor.endBlock(numSamples, activeSampleRate.load(std::memory_order_relaxed));
        return;
    }

    crashlog::setAudioStage("input");
    auto* mono = monoBuffer.getWritePointer(0);
    if (probe.replacesInput())
        probe.fillInput(mono, numSamples);
    else if (sourceMode.load(std::memory_order_relaxed) == SourceMode::wav)
        filePlayer.process(mono, numSamples);
    else if (input != nullptr)
        juce::FloatVectorOperations::copy(mono, input, numSamples);
    else
        juce::FloatVectorOperations::clear(mono, numSamples);
    // Re-amping: while the arrangement plays, a recorded track replaces the guitar.
    arrangementEngine.renderReampInput(mono, numSamples);
    // The rig works in place: a recording of it keeps this dry input as its original.
    auto* dry = dryBuffer.getWritePointer(0);
    juce::FloatVectorOperations::copy(dry, mono, numSamples);

    auto* left = stereoBuffer.getWritePointer(0);
    auto* right = stereoBuffer.getWritePointer(1);
    keyboardMidi.clear();
    keyboardCollector.removeNextBlockOfMessages(keyboardMidi, numSamples);
    crashlog::setAudioStage("rig");
    // An armed MIDI track takes the keyboards; otherwise they play the rig's instruments.
    const auto keysToArrangement = arrangementEngine.takesKeyboard();
    const auto rigStartNs = FlightRecorder::now();
    inPeak = rig.processWithInputPeak(mono, left, right, numSamples, keysToArrangement ? nullptr : &keyboardMidi);
    const auto rigNs = FlightRecorder::now() - rigStartNs;
    crashlog::setAudioStage("recorder");
    float* stereoChannels[] { left, right };
    juce::AudioBuffer<float> stereoView(stereoChannels, 2, numSamples);
    recorder.process(stereoView);
    // Multitrack playback, input monitoring and click are added on top of the
    // live rig. Tracks recording the rig read left/right before the mix is
    // added at the end of the arrangement block.
    crashlog::setAudioStage("arrangement");
    arrangementEngine.setKeyboard(keysToArrangement ? &keyboardMidi : nullptr);
    arrangementEngine.setRigInput(dry);
    const auto arrangementStartNs = FlightRecorder::now();
    arrangementEngine.process(inputChannelData, numInputChannels, left, right, left, right, numSamples);
    const auto arrangementNs = FlightRecorder::now() - arrangementStartNs;
    arrangementEngine.setRigInput(nullptr);
    arrangementEngine.setKeyboard(nullptr);
    crashlog::setAudioStage("output");

    for (int sample = 0; sample < numSamples; ++sample)
    {
        for (int channel = 0; channel < numOutputChannels; ++channel)
            if (auto* output = outputChannelData[channel])
                output[sample] = numOutputChannels == 1 ? .5f * (left[sample] + right[sample])
                                                       : (channel % 2 == 0 ? left[sample] : right[sample]);

        outPeak = std::max(outPeak, std::max(std::abs(left[sample]), std::abs(right[sample])));
    }

    // The setup assistant mutes the output, fades it back in and runs the loopback measurement.
    probe.finishOutput(inputChannelData, numInputChannels, outputChannelData, numOutputChannels, numSamples);
    inputPeak.store(inPeak, std::memory_order_relaxed);
    outputPeak.store(outPeak, std::memory_order_relaxed);

    // The flight recorder: how this block ran and what was heard.
    crashlog::setAudioStage("flight recorder");
    const auto clampNs = [](std::uint64_t value) { return static_cast<std::uint32_t>(std::min<std::uint64_t>(value, 0xffffffffu)); };
    flight.endBlock(blockStartNs, clampNs(rigNs), clampNs(arrangementNs), left, right, dry, numSamples, outPeak,
                    arrangementEngine.trackTimes(), arrangementEngine.timedTracks(), arrangementEngine.isPlaying(), arrangementEngine.isRecording());
    // A block that took longer than it lasts is a dropout: say so in the log, at most once a second.
    const auto rate = activeSampleRate.load(std::memory_order_relaxed);
    const auto tookNs = FlightRecorder::now() - blockStartNs;
    if (rate > 0.0 && static_cast<double>(tookNs) > 1.0e9 * numSamples / rate && blockStartNs - lastOverrunLogNs > 1000000000ull)
    {
        lastOverrunLogNs = blockStartNs;
        char text[160];
        std::snprintf(text, sizeof(text), "[Audio] dropout: block took %.2f ms of %.2f ms (rig %.2f ms, tracks %.2f ms)",
                      static_cast<double>(tookNs) / 1.0e6, 1000.0 * numSamples / rate, static_cast<double>(rigNs) / 1.0e6, static_cast<double>(arrangementNs) / 1.0e6);
        logger.logRealtime(Logger::Level::warning, text);
    }
    performanceMonitor.endBlock(numSamples, rate);
}

struct AudioEngine::DeviceTestRun
{
    enum class Kind { type, largestBuffer, smallestBuffer };
    struct Step { Kind kind; juce::String type; };
    std::vector<Step> steps;
    size_t next = 0;
    int failures = 0;
    juce::String originalType;
    juce::AudioDeviceManager::AudioDeviceSetup originalSetup;
    SourceMode originalSource = SourceMode::live;
    std::function<void(int)> done;
};

void AudioEngine::runDeviceSwitchTest(std::function<void(int failures)> done)
{
    auto run = std::make_shared<DeviceTestRun>();
    run->done = std::move(done);
    run->originalType = manager.getCurrentAudioDeviceType();
    run->originalSetup = manager.getAudioDeviceSetup();
    run->originalSource = getSourceMode();
    juce::StringArray types;
    for (auto* type : manager.getAvailableDeviceTypes())
        if (! type->getDeviceNames().isEmpty())
            types.add(type->getTypeName());
    for (int round = 0; round < 2; ++round)
        for (const auto& type : types)
            run->steps.push_back({ DeviceTestRun::Kind::type, type });
    run->steps.push_back({ DeviceTestRun::Kind::type, run->originalType });
    run->steps.push_back({ DeviceTestRun::Kind::largestBuffer, {} });
    run->steps.push_back({ DeviceTestRun::Kind::smallestBuffer, {} });
    // A silent source instead of the live input: nothing audible, no feedback.
    filePlayer.stop();
    setSourceMode(SourceMode::wav);
    logger.log(Logger::Level::info, "[DeviceTest] start: " + juce::String(static_cast<int>(run->steps.size())) + " steps over ["
               + types.joinIntoString(", ") + "], from " + manager.describeCurrentSetup());
    deviceTest = std::move(run);
    deviceTestStep();
}

void AudioEngine::deviceTestStep()
{
    auto& run = *deviceTest;
    const auto deviceOpen = [this]
    {
        auto* device = manager.getCurrentAudioDevice();
        return device != nullptr && device->isOpen();
    };
    if (run.next > 0)
    {
        // The verdict on the step that has just had its time to run.
        const auto open = deviceOpen();
        const auto running = firstCallbackLogged.load();
        if (open && ! running)
            ++run.failures;
        logger.log(open && ! running ? Logger::Level::error : Logger::Level::info,
                   juce::String("[DeviceTest] result: ") + (! open ? "device did not open (skipped)" : running ? "audio running" : "NO audio callbacks")
                   + ", xruns " + juce::String(static_cast<juce::int64>(performanceMonitor.snapshot().xruns))
                   + ", amp model \"" + rig.activeNamName() + "\"; " + manager.describeCurrentSetup());
    }
    if (run.next == run.steps.size())
    {
        manager.setCurrentAudioDeviceType(run.originalType, true);
        const auto error = manager.setAudioDeviceSetup(run.originalSetup, true);
        setSourceMode(run.originalSource);
        logger.log(run.failures == 0 ? Logger::Level::info : Logger::Level::error,
                   "[DeviceTest] finished with " + juce::String(run.failures) + " failed steps; restored "
                   + manager.describeCurrentSetup() + (error.isEmpty() ? juce::String() : " (" + error + ")"));
        const auto finished = std::move(run.done);
        const auto failures = run.failures;
        deviceTest.reset();
        if (finished)
            finished(failures);
        return;
    }

    const auto step = run.steps[run.next++];
    const auto label = "[DeviceTest] step " + juce::String(static_cast<int>(run.next)) + "/" + juce::String(static_cast<int>(run.steps.size())) + ": ";
    juce::String error;
    if (step.kind == DeviceTestRun::Kind::type)
    {
        logger.log(Logger::Level::info, label + "driver type \"" + step.type + "\"");
        manager.setCurrentAudioDeviceType(step.type, true);
    }
    else if (auto* device = manager.getCurrentAudioDevice())
    {
        int chosen = 0;
        for (const auto size : device->getAvailableBufferSizes())
            if (step.kind == DeviceTestRun::Kind::largestBuffer ? size <= 2048 && size > chosen
                                                                 : size >= 64 && (chosen == 0 || size < chosen))
                chosen = size;
        logger.log(Logger::Level::info, label + "buffer size " + juce::String(chosen));
        if (chosen > 0)
        {
            auto setup = manager.getAudioDeviceSetup();
            setup.bufferSize = chosen;
            error = manager.setAudioDeviceSetup(setup, true);
        }
    }
    if (error.isNotEmpty())
        logger.log(Logger::Level::warning, "[DeviceTest] " + error);
    juce::Timer::callAfterDelay(1500, [this, weak = std::weak_ptr<DeviceTestRun>(deviceTest)]
    {
        if (! weak.expired())
            deviceTestStep();
    });
}

bool AudioEngine::preferLowLatencyDeviceType()
{
    // ASIO first. Without ASIO, exclusive WASAPI allows the shortest
    // buffers (e.g. 144 instead of 480 samples on onboard Realtek), but it
    // cannot open while another application holds the device. Then fall back
    // to the low-latency shared mode and finally plain shared WASAPI.
    // Returns true if the type was changed.
    const auto deviceOpen = [this]
    {
        auto* device = manager.getCurrentAudioDevice();
        return device != nullptr && device->isOpen();
    };
    const auto hasDevices = [this](const juce::String& name)
    {
        for (const auto* type : manager.getAvailableDeviceTypes())
            if (type->getTypeName() == name)
                return !type->getDeviceNames().isEmpty();
        return false;
    };

    bool switched = false;
    for (const juce::String name : { "ASIO", "Windows Audio (Exclusive Mode)",
                                     "Windows Audio (Low Latency Mode)", "Windows Audio" })
    {
        if (!hasDevices(name))
            continue;
        if (manager.getCurrentAudioDeviceType() == name && deviceOpen())
            return switched;
        logger.log(Logger::Level::info, "[Device] trying type " + name);
        manager.setCurrentAudioDeviceType(name, true);
        switched = true;
        if (deviceOpen())
            return true;
    }
    return switched;
}
