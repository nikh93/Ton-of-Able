#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

/** What the computer was doing while the audio ran: twice a second a sample of
    the load per core, this program's share, the clock speed, free memory and the
    graphics card; every few seconds the CPU time of every process. A problem
    report takes the last minutes out of it.

    Standard C++ and the platform's own calls only (no JUCE). Values the platform
    does not give are -1. The times are steady-clock nanoseconds, the clock of
    FlightRecorder::now(). */
class SystemProbe final
{
public:
    struct Sample
    {
        std::uint64_t timeNs = 0;
        float cpuTotal = -1.0f;        // percent of all cores
        float busiestCore = -1.0f;     // percent: the audio thread needs one core, not the average
        float processCpu = -1.0f;      // this program, percent of one core
        float cpuSpeed = -1.0f;        // percent of the nominal clock: clearly below 100 = throttled (heat, power saving)
        float gpu = -1.0f;             // percent of the graphics card (3D)
        float memoryFreeMb = -1.0f;
        float processMemoryMb = -1.0f;
        std::vector<float> cores;      // percent per core
    };

    struct ProcessLoad
    {
        std::string name;
        std::uint32_t id = 0;
        double percentOfCore = 0.0;
    };

    SystemProbe();
    ~SystemProbe();
    SystemProbe(const SystemProbe&) = delete;
    SystemProbe& operator=(const SystemProbe&) = delete;

    void start();
    void stop();

    /** The samples from fromNs on (the last five minutes are kept). */
    [[nodiscard]] std::vector<Sample> samplesSince(std::uint64_t fromNs) const;
    /** The processes that used the most CPU time between about fromNs and now, busiest first;
        spanSeconds is the time actually covered (0: not known yet). */
    [[nodiscard]] std::vector<ProcessLoad> busiestProcesses(std::uint64_t fromNs, int count, double& spanSeconds) const;

    [[nodiscard]] static std::uint64_t now() noexcept;

private:
    struct Process
    {
        std::string name;
        std::uint32_t id = 0;
        std::uint64_t cpuNs = 0;
    };
    struct ProcessSnapshot
    {
        std::uint64_t timeNs = 0;
        std::vector<Process> processes;
    };
    struct CoreTimes
    {
        std::uint64_t busy = 0, total = 0;
    };
    struct Platform;

    void run();
    void takeSample();
    // Platform part.
    [[nodiscard]] static std::vector<CoreTimes> readCores();
    [[nodiscard]] static std::uint64_t readProcessCpuNs();
    static void readMemory(float& freeMb, float& processMb);
    [[nodiscard]] static std::vector<Process> readProcesses();
    void readCounters(float& speed, float& gpu);

    mutable std::mutex mutex;
    std::deque<Sample> samples;
    std::deque<ProcessSnapshot> processSnapshots;
    std::vector<CoreTimes> previousCores;
    std::uint64_t previousProcessNs = 0, previousTimeNs = 0;
    Platform* platform = nullptr;

    std::thread thread;
    std::mutex wakeMutex;
    std::condition_variable wake;
    bool stopping = false;
};
