#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>

#include <juce_audio_utils/juce_audio_utils.h>

#include "RigChain.h"
#include "setup/SetupProbe.h"
#include "config/AppSettings.h"
#include "daw/ArrangementEngine.h"
#include "diagnostics/DeviceLogging.h"
#include "diagnostics/FlightRecorder.h"
#include "diagnostics/Logger.h"
#include "diagnostics/PerformanceMonitor.h"
#include "diagnostics/SystemProbe.h"
#include "playback/FilePlayer.h"
#include "playback/Recorder.h"

struct SoundState;

class AudioEngine final : private juce::AudioIODeviceCallback, private juce::MidiInputCallback,
                          private juce::ChangeListener
{
public:
    enum class SourceMode : unsigned char { live, wav };
    struct MeterSnapshot
    {
        float inputPeak = 0.0f;
        float outputPeak = 0.0f;
        double cpuLoad = 0.0;
    };

    AudioEngine();
    ~AudioEngine() override;

    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    juce::AudioDeviceManager& deviceManager() noexcept { return manager; }
    const juce::AudioDeviceManager& deviceManager() const noexcept { return manager; }
    AppSettings& appSettings() noexcept { return settings; }
    void loadNamAsync(const juce::File& modelFile) { rig.loadNamAsync(modelFile); }
    juce::String activeNamName() const { return rig.activeNamName(); }
    void setNamPedal(const juce::String& filePath, bool bypass, float inputDb, float outputDb) { rig.setNamPedal(filePath, bypass, inputDb, outputDb); }
    juce::String activeNamPedalName() const { return rig.activeNamPedalName(); }
    juce::String namPedalError() const { return rig.namPedalError(); }
    juce::Result loadIr(const juce::File& file) { return rig.loadIr(file); }
    juce::String activeIrName() const { return rig.activeIrName(); }
    juce::Result loadWav(const juce::File& file) { return filePlayer.load(file); }
    void setSourceMode(SourceMode mode) noexcept { sourceMode.store(mode, std::memory_order_release); }
    SourceMode getSourceMode() const noexcept { return sourceMode.load(std::memory_order_acquire); }
    FilePlayer& player() noexcept { return filePlayer; }
    juce::Result startRecording(const juce::File& target);
    /** Stops the rig recording and completes its WAV file. Message thread. */
    void stopRecording();
    bool isRecording() const noexcept { return recorder.isRecording(); }
    void setInputGainDb(float value) noexcept { rig.setInputGainDb(value); }
    void setOutputGainDb(float value) noexcept { rig.setOutputGainDb(value); }
    void setBassDb(float value) noexcept { rig.setBassDb(value); }
    void setMidDb(float value) noexcept { rig.setMidDb(value); }
    void setTrebleDb(float value) noexcept { rig.setTrebleDb(value); }
    void setNamBypassed(bool value) noexcept { rig.setNamBypassed(value); }
    void setDriveBypassed(bool value) noexcept { rig.setDriveBypassed(value); }
    void setIrBypassed(bool value) noexcept { rig.setIrBypassed(value); }
    void setAutoWahBypassed(bool value) noexcept { rig.setAutoWahBypassed(value); }
    void setChorusBypassed(bool value) noexcept { rig.setChorusBypassed(value); }
    void setDelayBypassed(bool value) noexcept { rig.setDelayBypassed(value); }
    void setReverbBypassed(bool value) noexcept { rig.setReverbBypassed(value); }
    void setGraphicEqBypassed(bool value) noexcept { rig.setGraphicEqBypassed(value); }
    void setGraphicEqBandDb(int band, float db) noexcept { rig.setGraphicEqBandDb(band, db); }
    void setPitch(bool bypassed, float semitones, float mix, bool formant, bool highQuality, bool analogOctave) noexcept { rig.setPitch(bypassed, semitones, mix, formant, highQuality, analogOctave); }
    int pitchLatencySamples() const noexcept { return rig.pitchLatencySamples(); }
    void applyEffectState(const SoundState& state) { rig.applyEffectState(state); }
    void setWahPosition(float position) noexcept { rig.setWahPosition(position); }
    MeterSnapshot meterSnapshot() const noexcept;
    double estimatedLatencyMilliseconds() const;
    /** The callback's timing. xruns also counts the blocks that took longer than they last: certain dropouts. */
    PerformanceMonitor::Snapshot performanceSnapshot() const noexcept
    {
        auto snapshot = performanceMonitor.snapshot();
        snapshot.xruns += flight.counters().overruns;
        return snapshot;
    }
    /** Block-by-block record of the callback and of what was heard, for problem reports. */
    FlightRecorder& flightRecorder() noexcept { return flight; }
    SystemProbe& systemProbe() noexcept { return machine; }
    /** Driver, device, rate, buffer, channels and latencies as one line. Message thread. */
    juce::String describeAudioSetup() { return manager.describeCurrentSetup(); }
    std::vector<Logger::Entry> recentLogEntries() const { return logger.recentEntries(); }
    Logger& diagnosticLog() noexcept { return logger; }
    const std::atomic<float>& inputPeakSource() const noexcept { return inputPeak; }
    const std::atomic<float>& outputPeakSource() const noexcept { return outputPeak; }
    juce::String lastError() const;
    /** The live rig's signal chain (layout, plugins). Message thread. */
    RigChain& rigChain() noexcept { return rig; }
    /** Opens every MIDI input so keyboards can play instruments in the chain. Message thread. */
    void enableMidiInputs();
    /** Processing latency of the live rig (IR, drive oversampling, VST3). */
    int rigLatencySamples() const { return rig.latencySamples(); }
    daw::ArrangementEngine& arrangement() noexcept { return arrangementEngine; }
    /** Diagnostic (--device-test): switches through every driver type twice and
        between the largest and smallest buffer size while the rig keeps running
        on a silent input, logs each result and restores the original device.
        done receives the number of failed steps. Message thread. */
    void runDeviceSwitchTest(std::function<void(int failures)> done);

    //==============================================================================
    // Setup assistant (see audio/setup). Message thread.

    /** off: normal playing. mute: the rig runs, the output is silent. load: a
        test tone instead of the guitar loads the rig, the output is silent. */
    void setProbeMode(setup::Probe::Mode mode) noexcept { probe.setMode(mode); }
    [[nodiscard]] setup::Probe::Mode probeMode() const noexcept { return probe.currentMode(); }

    /** How the callback has run since the last resetStability(). */
    struct Stability
    {
        double peakLoad = 0.0; // second-longest callback relative to the time of one block (one stray block does not count)
        int dropouts = 0;      // xruns reported by the driver, late callbacks and callbacks longer than their block
        bool running = false;  // callbacks arrive
    };
    void resetStability();
    [[nodiscard]] Stability stability() const;

    /** Loopback measurement with a cable from an output to an input: plays
        short bursts on every output and records the inputs. */
    void startLoopback(int bursts, float gain) noexcept { probe.startLoopback(bursts, gain); }
    [[nodiscard]] bool loopbackFinished() const noexcept { return probe.loopbackFinished(); }
    [[nodiscard]] setup::LoopbackResult loopbackResult() const { return probe.loopbackResult(); }
    [[nodiscard]] double loopbackPeakDb(int channel) const { return probe.loopbackPeakDb(channel); }

    /** Loudest raw sample on one of the first two inputs since the last call. */
    [[nodiscard]] float takeInputPeak(int channel) noexcept { return probe.takeInputPeak(channel); }
    /** Which active input the rig listens to (0 = the first). Kept in the settings. */
    void setLiveInputChannel(int channel);
    [[nodiscard]] int liveInputChannel() const noexcept { return liveInput.load(std::memory_order_relaxed); }

    /** The interface's real round trip (output to input, in samples) from the
        loopback measurement, as long as driver, device, rate and buffer are
        the ones it was measured with; otherwise -1. */
    [[nodiscard]] int measuredRoundTripSamples() const;
    void storeMeasuredRoundTrip(int samples);
    /** Input + buffer + output as the driver reports them, in samples (-1 without a device). */
    [[nodiscard]] int reportedRoundTripSamples() const;
    /** Writes the current device selection to the settings right away. */
    void saveDeviceState();

private:
    void audioDeviceAboutToStart(juce::AudioIODevice*) override;
    void audioDeviceStopped() override;
    void audioDeviceError(const juce::String& errorMessage) override;
    void changeListenerCallback(juce::ChangeBroadcaster*) override;
    void handleIncomingMidiMessage(juce::MidiInput*, const juce::MidiMessage&) override;
    void audioDeviceIOCallbackWithContext(const float* const* inputChannelData,
                                          int numInputChannels,
                                          float* const* outputChannelData,
                                          int numOutputChannels,
                                          int numSamples,
                                          const juce::AudioIODeviceCallbackContext&) override;

    bool preferLowLatencyDeviceType();
    struct DeviceTestRun;
    void deviceTestStep();
    std::shared_ptr<DeviceTestRun> deviceTest;
    void activateDefaultChannelsIfNoneActive();

    // Routes JUCE's own log output (ASIO driver diagnostics) into the log file.
    struct JuceLogForwarder final : juce::Logger
    {
        explicit JuceLogForwarder(::Logger& target) : log(target) {}
        void logMessage(const juce::String& message) override { log.log(::Logger::Level::debug, message); }
        ::Logger& log;
    };

    // First, so it outlives the device manager and every other member.
    Logger logger;
    JuceLogForwarder juceLogForwarder { logger };
    AppSettings settings;
    LoggingAudioDeviceManager manager { logger };
    std::atomic<float> inputPeak { 0.0f };
    std::atomic<float> outputPeak { 0.0f };
    RigChain rig;
    juce::MidiMessageCollector keyboardCollector; // MIDI keyboards -> "keys" in the rig
    juce::MidiBuffer keyboardMidi;
    juce::AudioBuffer<float> monoBuffer;
    juce::AudioBuffer<float> dryBuffer; // what the rig was fed, kept for recordings of the rig
    juce::AudioBuffer<float> stereoBuffer;
    std::atomic<double> activeSampleRate { 48000.0 };
    std::atomic<SourceMode> sourceMode { SourceMode::live };
    FilePlayer filePlayer;
    Recorder recorder;
    double recordingSampleRate = 0.0; // rate in the header of the running rig recording
    daw::ArrangementEngine arrangementEngine;
    PerformanceMonitor performanceMonitor;
    FlightRecorder flight;
    SystemProbe machine;
    std::uint64_t lastOverrunLogNs = 0; // audio thread
    setup::Probe probe;
    std::atomic<int> liveInput { 0 };
    int xrunBaseline = 0;                // driver xruns at the last resetStability()
    juce::String measuredFor;            // device setup of the loopback measurement
    int measuredRoundTrip = -1;
    std::atomic<bool> firstCallbackLogged { false };
    std::atomic<bool> oversizedBlockLogged { false };
    // Driver contract checks: callbacks only between aboutToStart and stopped,
    // never two at once, with the announced channel counts.
    std::atomic<bool> deviceRunning { false };
    std::atomic<int> callbacksInFlight { 0 };
    std::atomic<int> announcedInputs { 0 };
    std::atomic<int> announcedOutputs { 0 };
    std::atomic<bool> concurrentCallbackLogged { false };
    std::atomic<bool> callbackWhileStoppedLogged { false };
    std::atomic<bool> channelMismatchLogged { false };
    juce::String defaultChannelsTriedFor; // device whose empty channel selection was last repaired
    juce::String lastDeviceError;
    juce::CriticalSection errorLock;
};
