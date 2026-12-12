#include "DeviceTuner.h"

#include "audio/AudioEngine.h"

namespace setup
{
namespace
{
constexpr juce::uint32 settleMs = 450;      // after a restart with another buffer size, before counting
constexpr juce::uint32 driverSettleMs = 900; // after another driver was loaded: the rig prepares anew
constexpr juce::uint32 settleLimitMs = 2500;
constexpr juce::uint32 measureMs = 1100;
}

std::vector<DriverDevices> listDrivers(juce::AudioDeviceManager& manager)
{
    std::vector<DriverDevices> drivers;
    for (auto* type : manager.getAvailableDeviceTypes())
    {
        type->scanForDevices();
        DriverDevices driver;
        driver.type = type->getTypeName();
        driver.outputs = type->getDeviceNames(false);
        driver.inputs = type->getDeviceNames(true);
        driver.defaultOutput = type->getDefaultDeviceIndex(false);
        driver.defaultInput = type->getDefaultDeviceIndex(true);
        if (! driver.outputs.isEmpty())
            drivers.push_back(driver);
    }
    return drivers;
}

DeviceTuner::DeviceTuner(AudioEngine& audio) : engine(audio) {}

DeviceTuner::~DeviceTuner()
{
    if (isRunning())
        cancel();
}

void DeviceTuner::start(const Interface& interfaceToTune, const juce::StringArray& otherHardware,
                        std::function<void(const Progress&)> progress, std::function<void(const Outcome&)> done)
{
    if (isRunning())
        cancel();
    target = interfaceToTune;
    others = otherHardware;
    onProgress = std::move(progress);
    onDone = std::move(done);
    trials.clear();
    candidateIndex = 0;
    auto& manager = engine.deviceManager();
    originalType = manager.getCurrentAudioDeviceType();
    originalSetup = manager.getAudioDeviceSetup();
    previousMode = static_cast<int>(engine.probeMode());
    // The rig works on a test tone; nothing is audible, nothing can feed back.
    engine.setProbeMode(Probe::Mode::load);
    engine.diagnosticLog().log(Logger::Level::info, "[Setup] tuning \"" + target.name + "\" over "
                               + juce::String(static_cast<int>(target.candidates.size())) + " drivers");
    phase = Phase::open;
    startTimer(40);
    report();
}

void DeviceTuner::cancel()
{
    if (! isRunning())
        return;
    stopTimer();
    phase = Phase::idle;
    auto& manager = engine.deviceManager();
    manager.setCurrentAudioDeviceType(originalType, true);
    manager.setAudioDeviceSetup(originalSetup, true);
    engine.setProbeMode(static_cast<Probe::Mode>(previousMode));
    engine.diagnosticLog().log(Logger::Level::info, "[Setup] tuning cancelled, restored " + originalType);
}

juce::String DeviceTuner::open(const Candidate& candidate, int bufferSize, double rate)
{
    auto& manager = engine.deviceManager();
    if (manager.getCurrentAudioDeviceType() != candidate.type)
        manager.setCurrentAudioDeviceType(candidate.type, true);
    auto setup = manager.getAudioDeviceSetup();
    setup.outputDeviceName = candidate.output;
    setup.inputDeviceName = candidate.input;
    setup.useDefaultInputChannels = true;
    setup.useDefaultOutputChannels = true;
    if (bufferSize > 0)
        setup.bufferSize = bufferSize;
    if (rate > 0.0)
        setup.sampleRate = rate;
    auto error = manager.setAudioDeviceSetup(setup, true);
    auto* device = manager.getCurrentAudioDevice();
    if (error.isEmpty() && (device == nullptr || ! device->isOpen()))
        error = device != nullptr && device->getLastError().isNotEmpty() ? device->getLastError() : juce::String("device did not open");
    return error;
}

WrapperRouting DeviceTuner::routingOfOpenDevice(const Interface& hardware, const juce::StringArray& otherHardware) const
{
    auto* device = engine.deviceManager().getCurrentAudioDevice();
    if (device == nullptr)
        return WrapperRouting::unknown;
    return wrapperRouting(hardware.name, otherHardware, device->getOutputChannelNames(), device->getInputChannelNames(), hardware.hasInput);
}

bool DeviceTuner::showControlPanel(const Candidate& candidate)
{
    if (isRunning())
        return false;
    auto* device = engine.deviceManager().getCurrentAudioDevice();
    if (device == nullptr || ! device->isOpen() || device->getTypeName() != candidate.type || device->getName() != candidate.output)
    {
        if (open(candidate, 0, 0.0).isNotEmpty())
            return false;
        device = engine.deviceManager().getCurrentAudioDevice();
    }
    if (device == nullptr || ! device->hasControlPanel())
        return false;
    engine.diagnosticLog().log(Logger::Level::info, "[Setup] showing the control panel of \"" + candidate.output + "\"");
    device->showControlPanel();
    return true;
}

juce::String DeviceTuner::apply(const Trial& trial)
{
    return isRunning() ? juce::String("busy") : open(trial.candidate, trial.bufferSize, trial.sampleRate);
}

void DeviceTuner::timerCallback()
{
    const auto elapsed = juce::Time::getMillisecondCounter() - phaseStart;
    switch (phase)
    {
        case Phase::open:
            openNextCandidate();
            break;
        case Phase::settle:
            // Callbacks must have arrived; some drivers take a moment after a restart.
            if ((elapsed >= settleFor && engine.stability().running) || elapsed >= settleLimitMs)
            {
                engine.resetStability();
                phase = Phase::measure;
                phaseStart = juce::Time::getMillisecondCounter();
            }
            else if (elapsed < settleFor)
                engine.resetStability();
            break;
        case Phase::measure:
            if (elapsed >= measureMs)
                finishTrial();
            break;
        case Phase::idle:
            break;
    }
}

void DeviceTuner::openNextCandidate()
{
    // Fast enough already: slower kinds of driver cannot win.
    if (candidateIndex >= target.candidates.size() || rate(bestStableLatency()) == Rating::great)
    {
        finish();
        return;
    }
    const auto& candidate = target.candidates[candidateIndex];
    // Shared WASAPI is the low-latency mode with larger buffers: never faster.
    if (candidate.type == "Windows Audio")
        for (const auto& trial : trials)
            if (trial.candidate.type == "Windows Audio (Low Latency Mode)" && trial.candidate.output == candidate.output && trial.stable())
            {
                ++candidateIndex;
                return;
            }

    report();
    auto error = open(candidate, 0, 0.0);
    auto* device = engine.deviceManager().getCurrentAudioDevice();
    if (error.isEmpty() && device != nullptr)
    {
        sizes = bufferSizesToTry(device->getAvailableBufferSizes());
        sampleRate = device->getAvailableSampleRates().contains(48000.0) ? 48000.0 : device->getCurrentSampleRate();
        if (sizes.empty())
            sizes.push_back(device->getCurrentBufferSizeSamples());
    }
    if (error.isNotEmpty())
    {
        Trial failed;
        failed.candidate = candidate;
        failed.error = error;
        trials.push_back(failed);
        engine.diagnosticLog().log(Logger::Level::warning, "[Setup] " + candidate.type + " \"" + candidate.output + "\": " + error);
        ++candidateIndex;
        report();
        return;
    }
    if (candidate.generic)
        engine.diagnosticLog().log(Logger::Level::info, "[Setup] " + candidate.output + " channels: outputs ["
                                   + device->getOutputChannelNames().joinIntoString(", ") + "], inputs ["
                                   + device->getInputChannelNames().joinIntoString(", ") + "]");
    // A wrapper that is set to other hardware would measure that hardware.
    if (candidate.generic && routingOfOpenDevice(target, others) == WrapperRouting::elsewhere)
    {
        Trial skipped;
        skipped.candidate = candidate;
        skipped.misrouted = true;
        skipped.error = candidate.output + " is set to another device";
        trials.push_back(skipped);
        engine.diagnosticLog().log(Logger::Level::warning, "[Setup] " + candidate.output + " does not drive \"" + target.name + "\" (outputs: "
                                   + device->getOutputChannelNames().joinIntoString(", ") + "; inputs: "
                                   + device->getInputChannelNames().joinIntoString(", ") + "), skipped");
        ++candidateIndex;
        report();
        return;
    }
    sizeIndex = 0;
    applyNextSize();
}

void DeviceTuner::applyNextSize()
{
    const auto& candidate = target.candidates[candidateIndex];
    const auto size = sizes[sizeIndex];
    const auto error = open(candidate, size, sampleRate);
    if (error.isNotEmpty())
    {
        Trial failed;
        failed.candidate = candidate;
        failed.bufferSize = size;
        failed.sampleRate = sampleRate;
        failed.error = error;
        trials.push_back(failed);
        engine.diagnosticLog().log(Logger::Level::warning, "[Setup] " + candidate.type + " buffer " + juce::String(size) + ": " + error);
        ++candidateIndex;
        phase = Phase::open;
        report();
        return;
    }
    phase = Phase::settle;
    settleFor = sizeIndex == 0 ? driverSettleMs : settleMs;
    phaseStart = juce::Time::getMillisecondCounter();
    report();
}

void DeviceTuner::finishTrial()
{
    const auto measured = engine.stability();
    auto* device = engine.deviceManager().getCurrentAudioDevice();
    Trial trial;
    trial.candidate = target.candidates[candidateIndex];
    trial.opened = device != nullptr && device->isOpen();
    trial.running = measured.running;
    trial.peakLoad = measured.peakLoad;
    trial.dropouts = measured.dropouts;
    if (trial.opened)
    {
        // The driver decides: it may have opened another size or rate than asked for.
        trial.bufferSize = device->getCurrentBufferSizeSamples();
        trial.sampleRate = device->getCurrentSampleRate();
        trial.latencyMs = engine.estimatedLatencyMilliseconds();
    }
    if (trial.opened && ! trial.running)
        trial.error = "no audio callbacks";
    trials.push_back(trial);
    engine.diagnosticLog().log(Logger::Level::info, "[Setup] " + trial.candidate.type + " \"" + trial.candidate.output + "\" buffer "
                               + juce::String(trial.bufferSize) + ": " + juce::String(trial.latencyMs, 1) + " ms, peak load "
                               + juce::String(juce::roundToInt(trial.peakLoad * 100.0)) + " %, dropouts " + juce::String(trial.dropouts)
                               + (trial.stable() ? ", stable" : ", NOT stable"));

    // Smaller buffers only while this one ran cleanly.
    if (trial.stable() && sizeIndex + 1 < sizes.size())
    {
        ++sizeIndex;
        applyNextSize();
        return;
    }
    ++candidateIndex;
    phase = Phase::open;
    report();
}

double DeviceTuner::bestStableLatency() const
{
    const auto best = pickBest(trials);
    return best >= 0 && trials[static_cast<size_t>(best)].stable() ? trials[static_cast<size_t>(best)].latencyMs : 1.0e9;
}

void DeviceTuner::finish()
{
    stopTimer();
    phase = Phase::idle;
    Outcome outcome;
    outcome.trials = trials;
    outcome.chosen = pickBest(trials);
    if (outcome.chosen >= 0)
    {
        const auto& winner = trials[static_cast<size_t>(outcome.chosen)];
        outcome.error = open(winner.candidate, winner.bufferSize, winner.sampleRate);
        outcome.applied = outcome.error.isEmpty();
        engine.diagnosticLog().log(outcome.applied ? Logger::Level::info : Logger::Level::error,
                                   "[Setup] chose " + winner.candidate.type + " \"" + winner.candidate.output + "\", buffer "
                                   + juce::String(winner.bufferSize) + ", " + juce::String(winner.latencyMs, 1) + " ms"
                                   + (outcome.applied ? juce::String() : ": " + outcome.error));
    }
    if (! outcome.applied)
    {
        // Nothing usable: back to what was open before.
        auto& manager = engine.deviceManager();
        manager.setCurrentAudioDeviceType(originalType, true);
        manager.setAudioDeviceSetup(originalSetup, true);
        if (outcome.error.isEmpty())
            for (const auto& trial : trials)
                if (trial.error.isNotEmpty()) { outcome.error = trial.error; break; }
    }
    engine.setProbeMode(static_cast<Probe::Mode>(previousMode));
    engine.resetStability();
    const auto done = onDone;
    if (done)
        done(outcome);
}

void DeviceTuner::report()
{
    if (! onProgress)
        return;
    Progress progress;
    progress.trials = trials;
    const auto total = std::max<size_t>(1, target.candidates.size());
    const auto within = phase == Phase::open || sizes.empty() ? 0.0
        : (static_cast<double>(sizeIndex) + (phase == Phase::measure ? 0.6 : 0.2)) / static_cast<double>(sizes.size());
    progress.fraction = juce::jlimit(0.0, 1.0, (static_cast<double>(std::min(candidateIndex, total)) + within) / static_cast<double>(total));
    if (candidateIndex < target.candidates.size())
    {
        progress.driver = driverLabel(target.candidates[candidateIndex].type);
        progress.bufferSize = phase == Phase::open || sizes.empty() ? 0 : sizes[std::min(sizeIndex, sizes.size() - 1)];
    }
    onProgress(progress);
}
} // namespace setup
