#pragma once

#include <functional>
#include <vector>

#include <juce_audio_utils/juce_audio_utils.h>

#include "SetupLogic.h"

class AudioEngine;

namespace setup
{
/** The devices of every driver type, freshly scanned. Message thread. */
std::vector<DriverDevices> listDrivers(juce::AudioDeviceManager&);

/**
    Finds the fastest driver and buffer size for one interface that still runs
    without dropouts: opens every candidate driver in turn and steps the buffer
    size down while the rig processes a test tone and the output stays silent.
    The winner is left open. Message thread; results arrive through callbacks.
*/
class DeviceTuner final : private juce::Timer
{
public:
    struct Progress
    {
        double fraction = 0.0;     // 0..1 across the whole search
        juce::String driver;       // "ASIO", "WASAPI Exklusiv" ...
        int bufferSize = 0;        // 0 while a driver is being opened
        std::vector<Trial> trials; // finished so far
    };
    struct Outcome
    {
        std::vector<Trial> trials;
        int chosen = -1;      // index into trials, -1: nothing could be opened
        bool applied = false; // the chosen setup is open and running
        juce::String error;
    };

    explicit DeviceTuner(AudioEngine&);
    ~DeviceTuner() override;

    /** otherHardware: the names of the other interfaces, to tell where a wrapper driver points. */
    void start(const Interface&, const juce::StringArray& otherHardware,
               std::function<void(const Progress&)> progress, std::function<void(const Outcome&)> done);
    /** Stops the search and reopens what was open before it. */
    void cancel();
    [[nodiscard]] bool isRunning() const noexcept { return phase != Phase::idle; }

    /** Where the open device plays and records, judged by its channel names. */
    [[nodiscard]] WrapperRouting routingOfOpenDevice(const Interface&, const juce::StringArray& otherHardware) const;
    /** Opens a driver and shows its own settings window (ASIO). False if it has none. */
    bool showControlPanel(const Candidate&);
    /** Reopens the setup of a finished trial. Returns an error or nothing. */
    juce::String apply(const Trial&);

private:
    enum class Phase { idle, open, settle, measure };

    void timerCallback() override;
    void openNextCandidate();
    void applyNextSize();
    void finishTrial();
    void finish();
    juce::String open(const Candidate&, int bufferSize, double sampleRate);
    void report();
    [[nodiscard]] double bestStableLatency() const;

    AudioEngine& engine;
    Interface target;
    juce::StringArray others;
    std::function<void(const Progress&)> onProgress;
    std::function<void(const Outcome&)> onDone;
    Phase phase = Phase::idle;
    std::vector<Trial> trials;
    size_t candidateIndex = 0, sizeIndex = 0;
    std::vector<int> sizes;
    double sampleRate = 0.0;
    juce::uint32 phaseStart = 0, settleFor = 0;
    juce::String originalType;
    juce::AudioDeviceManager::AudioDeviceSetup originalSetup;
    int previousMode = 0;
};
} // namespace setup
