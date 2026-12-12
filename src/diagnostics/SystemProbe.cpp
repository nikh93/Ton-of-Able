#include "SystemProbe.h"

#include <algorithm>
#include <chrono>
#include <cwchar>

#if defined(_WIN32)
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <pdh.h>
 #include <psapi.h>
 #include <tlhelp32.h>
 #if defined(_MSC_VER)
  #pragma comment(lib, "pdh.lib")
  #pragma comment(lib, "psapi.lib")
 #endif
#elif defined(__linux__)
 #include <dirent.h>
 #include <fstream>
 #include <sstream>
 #include <unistd.h>
#endif

namespace
{
constexpr std::uint64_t sampleIntervalMs = 500;
constexpr std::uint64_t processIntervalNs = 10000000000ull; // every ten seconds
constexpr std::uint64_t keptNs = 300000000000ull;           // five minutes
}

std::uint64_t SystemProbe::now() noexcept
{
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

//==============================================================================
#if defined(_WIN32)

struct SystemProbe::Platform
{
    PDH_HQUERY query = nullptr;
    PDH_HCOUNTER speed = nullptr, gpu = nullptr;
    std::vector<unsigned char> buffer;
};

namespace
{
std::uint64_t fileTime(const FILETIME& time)
{
    return (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | static_cast<std::uint64_t>(time.dwLowDateTime);
}

// SYSTEM_PROCESSOR_PERFORMANCE_INFORMATION (winternl.h), asked for by its number 8.
struct ProcessorTimes
{
    LARGE_INTEGER idle, kernel, user, reserved1[2];
    ULONG reserved2;
};
using QuerySystemInformation = LONG (WINAPI*)(int, PVOID, ULONG, PULONG);
}

std::vector<SystemProbe::CoreTimes> SystemProbe::readCores()
{
    std::vector<CoreTimes> cores;
    static const auto query = []() -> QuerySystemInformation
    {
        const auto module = GetModuleHandleW(L"ntdll.dll");
        return module != nullptr ? reinterpret_cast<QuerySystemInformation>(GetProcAddress(module, "NtQuerySystemInformation")) : nullptr;
    }();
    if (query == nullptr)
        return cores;
    SYSTEM_INFO system;
    GetSystemInfo(&system);
    // The cores of this program's processor group (at most 64).
    std::vector<ProcessorTimes> times(std::min<size_t>(256, std::max<size_t>(1, system.dwNumberOfProcessors)));
    ULONG length = 0;
    if (query(8, times.data(), static_cast<ULONG>(times.size() * sizeof(ProcessorTimes)), &length) != 0)
        return cores;
    for (size_t index = 0; index < std::min<size_t>(times.size(), length / sizeof(ProcessorTimes)); ++index)
    {
        // The kernel time contains the idle time.
        const auto total = static_cast<std::uint64_t>(times[index].kernel.QuadPart + times[index].user.QuadPart);
        const auto idle = static_cast<std::uint64_t>(times[index].idle.QuadPart);
        cores.push_back({ total > idle ? total - idle : 0, total });
    }
    return cores;
}

std::uint64_t SystemProbe::readProcessCpuNs()
{
    FILETIME created, exited, kernel, user;
    if (! GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user))
        return 0;
    return (fileTime(kernel) + fileTime(user)) * 100;
}

void SystemProbe::readMemory(float& freeMb, float& processMb)
{
    MEMORYSTATUSEX status;
    status.dwLength = sizeof(status);
    if (GlobalMemoryStatusEx(&status))
        freeMb = static_cast<float>(static_cast<double>(status.ullAvailPhys) / 1048576.0);
    PROCESS_MEMORY_COUNTERS counters;
    counters.cb = sizeof(counters);
    if (GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)))
        processMb = static_cast<float>(static_cast<double>(counters.WorkingSetSize) / 1048576.0);
}

std::vector<SystemProbe::Process> SystemProbe::readProcesses()
{
    std::vector<Process> processes;
    const auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
        return processes;
    PROCESSENTRY32W entry;
    entry.dwSize = sizeof(entry);
    for (auto more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry))
    {
        const auto handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
        if (handle == nullptr)
            continue; // protected system processes
        FILETIME created, exited, kernel, user;
        if (GetProcessTimes(handle, &created, &exited, &kernel, &user))
        {
            char name[512] {};
            WideCharToMultiByte(CP_UTF8, 0, entry.szExeFile, -1, name, static_cast<int>(sizeof(name)) - 1, nullptr, nullptr);
            processes.push_back({ name, static_cast<std::uint32_t>(entry.th32ProcessID), (fileTime(kernel) + fileTime(user)) * 100 });
        }
        CloseHandle(handle);
    }
    CloseHandle(snapshot);
    return processes;
}

void SystemProbe::readCounters(float& speed, float& gpu)
{
    if (platform == nullptr)
    {
        platform = new Platform();
        if (PdhOpenQueryW(nullptr, 0, &platform->query) == ERROR_SUCCESS)
        {
            // English names: they work on every language of Windows.
            if (PdhAddEnglishCounterW(platform->query, L"\\Processor Information(_Total)\\% Processor Performance", 0, &platform->speed) != ERROR_SUCCESS)
                platform->speed = nullptr;
            if (PdhAddEnglishCounterW(platform->query, L"\\GPU Engine(*)\\Utilization Percentage", 0, &platform->gpu) != ERROR_SUCCESS)
                platform->gpu = nullptr;
        }
        else
            platform->query = nullptr;
    }
    if (platform->query == nullptr || PdhCollectQueryData(platform->query) != ERROR_SUCCESS)
        return;
    if (platform->speed != nullptr)
    {
        PDH_FMT_COUNTERVALUE value;
        if (PdhGetFormattedCounterValue(platform->speed, PDH_FMT_DOUBLE, nullptr, &value) == ERROR_SUCCESS)
            speed = static_cast<float>(value.doubleValue);
    }
    if (platform->gpu != nullptr)
    {
        // One value per process and engine of the card; the 3D engines together are what the task manager shows.
        DWORD size = 0, count = 0;
        PdhGetFormattedCounterArrayW(platform->gpu, PDH_FMT_DOUBLE, &size, &count, nullptr);
        if (size > 0)
        {
            platform->buffer.resize(size);
            auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(platform->buffer.data());
            if (PdhGetFormattedCounterArrayW(platform->gpu, PDH_FMT_DOUBLE, &size, &count, items) == ERROR_SUCCESS)
            {
                double sum = 0.0;
                for (DWORD index = 0; index < count; ++index)
                    if (items[index].szName != nullptr && wcsstr(items[index].szName, L"engtype_3D") != nullptr)
                        sum += items[index].FmtValue.doubleValue;
                gpu = static_cast<float>(std::min(100.0, sum));
            }
        }
    }
}

//==============================================================================
#elif defined(__linux__)

struct SystemProbe::Platform {};

namespace
{
double readNumber(const std::string& path)
{
    std::ifstream file(path);
    double value = -1.0;
    file >> value;
    return file ? value : -1.0;
}
}

std::vector<SystemProbe::CoreTimes> SystemProbe::readCores()
{
    std::vector<CoreTimes> cores;
    std::ifstream file("/proc/stat");
    std::string line;
    while (std::getline(file, line))
    {
        if (line.rfind("cpu", 0) != 0 || line.size() < 4 || line[3] < '0' || line[3] > '9')
            continue; // the sum line and everything after the cores
        std::istringstream fields(line);
        std::string name;
        fields >> name;
        std::uint64_t value = 0, total = 0, idle = 0;
        for (int index = 0; index < 8 && (fields >> value); ++index)
        {
            total += value;
            if (index == 3 || index == 4) // idle, iowait
                idle += value;
        }
        cores.push_back({ total - idle, total });
    }
    return cores;
}

std::uint64_t SystemProbe::readProcessCpuNs()
{
    std::ifstream file("/proc/self/stat");
    std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    const auto end = text.rfind(')');
    if (end == std::string::npos)
        return 0;
    std::istringstream fields(text.substr(end + 1));
    std::string skipped;
    for (int index = 0; index < 11; ++index) // state ... cmajflt
        fields >> skipped;
    std::uint64_t user = 0, kernel = 0;
    fields >> user >> kernel;
    return (user + kernel) * (1000000000ull / static_cast<std::uint64_t>(std::max(1L, sysconf(_SC_CLK_TCK))));
}

void SystemProbe::readMemory(float& freeMb, float& processMb)
{
    std::ifstream info("/proc/meminfo");
    std::string key;
    double value = 0.0;
    std::string unit;
    while (info >> key >> value)
    {
        std::getline(info, unit);
        if (key == "MemAvailable:")
        {
            freeMb = static_cast<float>(value / 1024.0);
            break;
        }
    }
    std::ifstream statm("/proc/self/statm");
    double size = 0.0, resident = 0.0;
    if (statm >> size >> resident)
        processMb = static_cast<float>(resident * static_cast<double>(sysconf(_SC_PAGESIZE)) / 1048576.0);
}

std::vector<SystemProbe::Process> SystemProbe::readProcesses()
{
    std::vector<Process> processes;
    auto* directory = opendir("/proc");
    if (directory == nullptr)
        return processes;
    const auto tick = 1000000000ull / static_cast<std::uint64_t>(std::max(1L, sysconf(_SC_CLK_TCK)));
    while (const auto* entry = readdir(directory))
    {
        const std::string name(entry->d_name);
        if (name.empty() || name.find_first_not_of("0123456789") != std::string::npos)
            continue;
        std::ifstream file("/proc/" + name + "/stat");
        std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        const auto open = text.find('('), close = text.rfind(')');
        if (open == std::string::npos || close == std::string::npos || close < open)
            continue;
        std::istringstream fields(text.substr(close + 1));
        std::string skipped;
        for (int index = 0; index < 11; ++index)
            fields >> skipped;
        std::uint64_t user = 0, kernel = 0;
        if (fields >> user >> kernel)
            processes.push_back({ text.substr(open + 1, close - open - 1), static_cast<std::uint32_t>(std::stoul(name)), (user + kernel) * tick });
    }
    closedir(directory);
    return processes;
}

void SystemProbe::readCounters(float& speed, float&)
{
    // Clock of the cores against their maximum, where the kernel tells.
    double current = 0.0, maximum = 0.0;
    int counted = 0;
    for (int core = 0; core < 256; ++core)
    {
        const auto base = "/sys/devices/system/cpu/cpu" + std::to_string(core) + "/cpufreq/";
        const auto now = readNumber(base + "scaling_cur_freq"), top = readNumber(base + "cpuinfo_max_freq");
        if (now <= 0.0 || top <= 0.0)
            break;
        current += now;
        maximum += top;
        ++counted;
    }
    if (counted > 0 && maximum > 0.0)
        speed = static_cast<float>(100.0 * current / maximum);
}

//==============================================================================
#else

struct SystemProbe::Platform {};
std::vector<SystemProbe::CoreTimes> SystemProbe::readCores() { return {}; }
std::uint64_t SystemProbe::readProcessCpuNs() { return 0; }
void SystemProbe::readMemory(float&, float&) {}
std::vector<SystemProbe::Process> SystemProbe::readProcesses() { return {}; }
void SystemProbe::readCounters(float&, float&) {}

#endif

//==============================================================================
SystemProbe::SystemProbe() = default;

SystemProbe::~SystemProbe()
{
    stop();
   #if defined(_WIN32)
    if (platform != nullptr && platform->query != nullptr)
        PdhCloseQuery(platform->query);
   #endif
    delete platform;
}

void SystemProbe::start()
{
    if (thread.joinable())
        return;
    stopping = false;
    thread = std::thread([this] { run(); });
}

void SystemProbe::stop()
{
    {
        const std::lock_guard<std::mutex> lock(wakeMutex);
        stopping = true;
    }
    wake.notify_all();
    if (thread.joinable())
        thread.join();
}

void SystemProbe::run()
{
    for (;;)
    {
        takeSample();
        std::unique_lock<std::mutex> lock(wakeMutex);
        if (wake.wait_for(lock, std::chrono::milliseconds(sampleIntervalMs), [this] { return stopping; }))
            return;
    }
}

void SystemProbe::takeSample()
{
    Sample sample;
    sample.timeNs = now();
    const auto cores = readCores();
    if (cores.size() == previousCores.size() && ! cores.empty())
    {
        std::uint64_t busy = 0, total = 0;
        for (size_t index = 0; index < cores.size(); ++index)
        {
            const auto coreBusy = cores[index].busy - std::min(cores[index].busy, previousCores[index].busy);
            const auto coreTotal = cores[index].total - std::min(cores[index].total, previousCores[index].total);
            const auto percent = coreTotal > 0 ? std::min(100.0f, 100.0f * static_cast<float>(coreBusy) / static_cast<float>(coreTotal)) : 0.0f;
            sample.cores.push_back(percent);
            sample.busiestCore = std::max(sample.busiestCore, percent);
            busy += coreBusy;
            total += coreTotal;
        }
        sample.cpuTotal = total > 0 ? std::min(100.0f, 100.0f * static_cast<float>(busy) / static_cast<float>(total)) : 0.0f;
    }
    previousCores = cores;

    const auto processNs = readProcessCpuNs();
    if (previousTimeNs != 0 && sample.timeNs > previousTimeNs && processNs >= previousProcessNs)
        sample.processCpu = 100.0f * static_cast<float>(processNs - previousProcessNs) / static_cast<float>(sample.timeNs - previousTimeNs);
    previousProcessNs = processNs;
    previousTimeNs = sample.timeNs;

    readMemory(sample.memoryFreeMb, sample.processMemoryMb);
    readCounters(sample.cpuSpeed, sample.gpu);

    std::vector<Process> processes;
    bool wantProcesses = false;
    {
        const std::lock_guard<std::mutex> lock(mutex);
        wantProcesses = processSnapshots.empty() || sample.timeNs - processSnapshots.back().timeNs >= processIntervalNs;
    }
    if (wantProcesses)
        processes = readProcesses();

    const std::lock_guard<std::mutex> lock(mutex);
    samples.push_back(std::move(sample));
    while (! samples.empty() && samples.back().timeNs - samples.front().timeNs > keptNs)
        samples.pop_front();
    if (wantProcesses)
    {
        processSnapshots.push_back({ samples.back().timeNs, std::move(processes) });
        while (processSnapshots.back().timeNs - processSnapshots.front().timeNs > keptNs)
            processSnapshots.pop_front();
    }
}

std::vector<SystemProbe::Sample> SystemProbe::samplesSince(std::uint64_t fromNs) const
{
    const std::lock_guard<std::mutex> lock(mutex);
    std::vector<Sample> result;
    for (const auto& sample : samples)
        if (sample.timeNs >= fromNs)
            result.push_back(sample);
    return result;
}

std::vector<SystemProbe::ProcessLoad> SystemProbe::busiestProcesses(std::uint64_t fromNs, int count, double& spanSeconds) const
{
    spanSeconds = 0.0;
    const std::lock_guard<std::mutex> lock(mutex);
    if (processSnapshots.size() < 2)
        return {};
    // From the last snapshot at or before fromNs (else the oldest) to the newest.
    const auto* first = &processSnapshots.front();
    for (const auto& snapshot : processSnapshots)
        if (snapshot.timeNs <= fromNs)
            first = &snapshot;
    const auto& last = processSnapshots.back();
    if (first == &last)
        first = &processSnapshots[processSnapshots.size() - 2];
    const auto span = static_cast<double>(last.timeNs - first->timeNs);
    if (span <= 0.0)
        return {};
    spanSeconds = span / 1.0e9;
    std::vector<ProcessLoad> loads;
    for (const auto& process : last.processes)
        for (const auto& before : first->processes)
            if (before.id == process.id && before.name == process.name && process.cpuNs >= before.cpuNs)
            {
                loads.push_back({ process.name, process.id, 100.0 * static_cast<double>(process.cpuNs - before.cpuNs) / span });
                break;
            }
    std::sort(loads.begin(), loads.end(), [](const ProcessLoad& a, const ProcessLoad& b) { return a.percentOfCore > b.percentOfCore; });
    if (static_cast<int>(loads.size()) > count)
        loads.resize(static_cast<size_t>(std::max(0, count)));
    return loads;
}
