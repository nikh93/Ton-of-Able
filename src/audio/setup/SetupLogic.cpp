#include "SetupLogic.h"

#include <algorithm>
#include <cmath>

namespace setup
{
namespace
{
constexpr auto asio = "ASIO";
constexpr auto wasapiShared = "Windows Audio";

bool containsAny(const juce::String& text, std::initializer_list<const char*> words)
{
    for (const auto* word : words)
        if (text.containsIgnoreCase(word))
            return true;
    return false;
}

/** "Lautsprecher (Scarlett 2i2 USB)" -> "Scarlett 2i2 USB": Windows names an
    endpoint after its role and puts the hardware in brackets. */
juce::String hardwareOf(const juce::String& endpoint)
{
    // The first bracket: names such as "Realtek(R) Audio" carry brackets of their own.
    const auto open = endpoint.indexOfChar('(');
    const auto close = endpoint.lastIndexOfChar(')');
    if (open >= 0 && close > open + 1)
    {
        // "2- Scarlett 2i2 USB": Windows numbers a device that was plugged into another port.
        auto name = endpoint.substring(open + 1, close).trim();
        const auto dash = name.indexOf("- ");
        if (dash > 0 && dash <= 2 && name.substring(0, dash).containsOnly("0123456789"))
            name = name.substring(dash + 2).trim();
        return name;
    }
    return endpoint.trim();
}

/** The words that identify hardware, without the ones every driver name carries. */
juce::StringArray significantWords(const juce::String& name)
{
    juce::StringArray words;
    // "Realtek(R) Audio" is the same hardware as "Realtek HD Audio output".
    words.addTokens(name.toLowerCase().replace("(r)", " ").replace("(tm)", " ").retainCharacters("abcdefghijklmnopqrstuvwxyz0123456789 "), " ", {});
    words.removeEmptyStrings();
    for (const auto* filler : { "asio", "usb", "audio", "driver", "device", "the", "and", "high", "definition", "interface",
                                "thunderbolt", "firewire", "streaming", "wdm", "series", "generation", "gen" })
        words.removeString(filler);
    for (int index = words.size(); --index >= 0;)
        if (words[index].length() < 3)
            words.remove(index);
    return words;
}

bool shareHardware(const juce::String& a, const juce::String& b)
{
    const auto wordsOfB = significantWords(b);
    for (const auto& word : significantWords(a))
        if (wordsOfB.contains(word))
            return true;
    return false;
}

const DriverDevices* find(const std::vector<DriverDevices>& drivers, const juce::String& type)
{
    for (const auto& driver : drivers)
        if (driver.type == type)
            return &driver;
    return nullptr;
}

int priorityOf(const juce::String& type)
{
    const auto index = driverPriority().indexOf(type);
    return index >= 0 ? index : 1000;
}

void sortByPriority(std::vector<Candidate>& candidates)
{
    std::stable_sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b)
    {
        // A wrapper driver comes after the interface's own drivers of the same kind.
        return priorityOf(a.type) * 2 + (a.generic ? 1 : 0) < priorityOf(b.type) * 2 + (b.generic ? 1 : 0);
    });
}
} // namespace

juce::StringArray driverPriority()
{
    return { asio, "Windows Audio (Exclusive Mode)", "Windows Audio (Low Latency Mode)", wasapiShared, "JACK", "ALSA" };
}

juce::String driverLabel(const juce::String& type)
{
    if (type == "Windows Audio (Exclusive Mode)") return "WASAPI Exklusiv";
    if (type == "Windows Audio (Low Latency Mode)") return "WASAPI Low Latency";
    if (type == wasapiShared) return "WASAPI";
    return type;
}

bool isGenericAsio(const juce::String& driverName)
{
    return containsAny(driverName, { "ASIO4ALL", "FlexASIO", "Generic Low Latency", "Realtek ASIO", "ASIO2WASAPI",
                                     "JackRouter", "Voicemeeter", "FL Studio ASIO", "ReaRoute", "Magix Low Latency" });
}

KnownInterface knownInterface(const juce::String& deviceName)
{
    // "iRig HD X", also as "iRig HDX" or inside a WASAPI endpoint name; not the HD or HD 2.
    const auto compact = deviceName.toLowerCase().removeCharacters(" -_");
    return compact.contains("irighdx") ? KnownInterface::irigHdX : KnownInterface::generic;
}

bool looksLikeBluetooth(const juce::String& deviceName)
{
    return containsAny(deviceName, { "Bluetooth", "Hands-Free", "Handsfree", "AirPods", "Buds", "WH-1000", "WF-1000",
                                     "Headset", "Freisprech" });
}

VendorLink vendorDriverPage(const juce::String& deviceName)
{
    struct Entry { std::initializer_list<const char*> names; const char* vendor; const char* url; };
    static const Entry entries[] = {
        { { "Focusrite", "Scarlett", "Clarett", "Saffire", "Vocaster" }, "Focusrite", "https://downloads.focusrite.com/" },
        { { "Behringer", "UMC", "U-PHORIA", "UM2" }, "Behringer", "https://www.behringer.com/downloads.html" },
        { { "Steinberg", "Yamaha", "UR22", "UR12", "UR44", "IXO" }, "Steinberg", "https://www.steinberg.net/support/downloads/" },
        { { "PreSonus", "AudioBox", "Studio 24", "Studio 26", "Quantum" }, "PreSonus", "https://www.presonus.com/" },
        { { "Audient", "EVO", "iD4", "iD14", "iD22" }, "Audient", "https://audient.com/" },
        { { "MOTU" }, "MOTU", "https://motu.com/download" },
        { { "RME", "Fireface", "Babyface", "MADIface" }, "RME", "https://rme-audio.de/downloads.html" },
        { { "Native Instruments", "Komplete Audio", "Traktor Audio" }, "Native Instruments", "https://www.native-instruments.com/" },
        { { "Universal Audio", "Apollo", "Volt " }, "Universal Audio", "https://www.uaudio.com/downloads" },
        { { "Arturia", "MiniFuse", "AudioFuse" }, "Arturia", "https://www.arturia.com/support/downloads&manuals" },
        { { "Roland", "Rubix", "QUAD-CAPTURE", "DUO-CAPTURE", "BOSS" }, "Roland", "https://www.roland.com/global/support/" },
        { { "M-Audio", "M-Track", "AIR 192" }, "M-Audio", "https://m-audio.com/support/drivers" },
        { { "Solid State Logic", "SSL 2", "SSL2" }, "Solid State Logic", "https://www.solidstatelogic.com/support-page/downloads" },
        { { "Line 6", "Line6", "HX Stomp", "POD Go", "Helix" }, "Line 6", "https://line6.com/software/" },
        { { "TASCAM", "US-1x2", "US-2x2", "US-4x4" }, "TASCAM", "https://tascam.com/" },
        { { "ZOOM", "UAC-" }, "ZOOM", "https://zoomcorp.com/" },
        { { "IK Multimedia", "iRig", "AXE I/O" }, "IK Multimedia", "https://www.ikmultimedia.com/" },
        { { "Antelope" }, "Antelope Audio", "https://en.antelopeaudio.com/" },
        { { "ESI", "MAYA", "U22" }, "ESI", "https://www.esi-audio.de/" },
        { { "Mackie", "Onyx" }, "Mackie", "https://mackie.com/" },
    };
    // The iRig HD X runs on IK's own "iRig ASIO Driver"; its page explains the
    // download, which sits behind the owner's IK account.
    if (knownInterface(deviceName) == KnownInterface::irigHdX)
        return { "IK Multimedia", "https://www.ikmultimedia.com/faq/?id=1340", "iRig ASIO Driver" };
    for (const auto& entry : entries)
        if (containsAny(deviceName, entry.names))
            return { entry.vendor, entry.url, {} };
    return {};
}

std::vector<Interface> groupInterfaces(const std::vector<DriverDevices>& drivers)
{
    std::vector<Interface> interfaces;
    const auto interfaceNamed = [&interfaces](const juce::String& name) -> Interface*
    {
        for (auto& candidate : interfaces)
            if (candidate.name.equalsIgnoreCase(name))
                return &candidate;
        return nullptr;
    };

    // Windows: the WASAPI endpoints name the hardware. Each shared, low-latency
    // and exclusive mode lists the same endpoints.
    juce::StringArray wasapiTypes;
    for (const auto& driver : drivers)
        if (driver.type.startsWith(wasapiShared))
            wasapiTypes.add(driver.type);
    if (const auto* shared = ! wasapiTypes.isEmpty() ? find(drivers, wasapiTypes.contains(wasapiShared) ? juce::String(wasapiShared) : wasapiTypes[0]) : nullptr)
    {
        for (int index = 0; index < shared->outputs.size(); ++index)
        {
            const auto& output = shared->outputs[index];
            const auto hardware = hardwareOf(output);
            auto* target = interfaceNamed(hardware);
            if (target != nullptr)
            {
                // A second pair of outputs of the same interface: the first stays, unless this is the system default.
                if (index != shared->defaultOutput)
                    continue;
                target->candidates.clear();
            }
            else
            {
                interfaces.push_back({});
                target = &interfaces.back();
                target->name = hardware;
            }
            // The input of the same hardware; without one the system default records.
            juce::String input;
            for (const auto& name : shared->inputs)
                if (hardwareOf(name).equalsIgnoreCase(hardware)) { input = name; break; }
            if (input.isEmpty())
                for (const auto& name : shared->inputs)
                    if (shareHardware(name, hardware)) { input = name; break; }
            target->hasInput = input.isNotEmpty();
            if (input.isEmpty() && ! shared->inputs.isEmpty())
                input = shared->inputs[juce::jlimit(0, shared->inputs.size() - 1, shared->defaultInput)];
            target->systemDefault = target->systemDefault || index == shared->defaultOutput;
            target->bluetooth = looksLikeBluetooth(output);
            for (const auto& type : wasapiTypes)
                if (const auto* driver = find(drivers, type); driver != nullptr && driver->outputs.contains(output))
                    target->candidates.push_back({ type, output, driver->inputs.contains(input) ? input : juce::String(), false });
        }
    }

    // ASIO: a driver written for an interface joins it; wrappers are kept for later.
    juce::StringArray wrappers;
    if (const auto* driver = find(drivers, asio))
        for (const auto& name : driver->outputs)
        {
            if (isGenericAsio(name))
            {
                wrappers.add(name);
                continue;
            }
            // "Focusrite USB ASIO" drives "Scarlett 2i2 USB": the names share a word or the maker.
            const auto maker = vendorDriverPage(name).vendor;
            Interface* target = nullptr;
            for (auto& candidate : interfaces)
                if (! candidate.ownAsio && (shareHardware(candidate.name, name)
                                            || (maker.isNotEmpty() && vendorDriverPage(candidate.name).vendor == maker)))
                {
                    target = &candidate;
                    break;
                }
            if (target == nullptr)
            {
                interfaces.push_back({});
                target = &interfaces.back();
                target->name = name;
            }
            target->ownAsio = true;
            target->hasInput = true;
            target->candidates.push_back({ asio, name, name, false });
        }

    // Other systems (JACK, ALSA): every device is its own entry.
    for (const auto& driver : drivers)
    {
        if (driver.type == asio || driver.type.startsWith(wasapiShared))
            continue;
        for (const auto& output : driver.outputs)
        {
            auto* target = interfaceNamed(output);
            if (target == nullptr)
            {
                interfaces.push_back({});
                target = &interfaces.back();
                target->name = output;
                target->bluetooth = looksLikeBluetooth(output);
            }
            const auto input = driver.inputs.contains(output) ? output
                : driver.inputs.isEmpty() ? juce::String() : driver.inputs[juce::jlimit(0, driver.inputs.size() - 1, driver.defaultInput)];
            target->hasInput = target->hasInput && input.isNotEmpty();
            target->systemDefault = target->systemDefault || driver.outputs.indexOf(output) == driver.defaultOutput;
            target->candidates.push_back({ driver.type, output, input, false });
        }
    }

    // A wrapper can drive any interface that has no ASIO driver of its own. With
    // no other hardware in the list it is the only entry.
    for (const auto& wrapper : wrappers)
    {
        bool used = false;
        for (auto& target : interfaces)
            if (! target.ownAsio && ! target.bluetooth)
            {
                target.candidates.push_back({ asio, wrapper, wrapper, true });
                used = true;
            }
        if (! used && interfaces.empty())
        {
            Interface only;
            only.name = wrapper;
            only.candidates.push_back({ asio, wrapper, wrapper, true });
            interfaces.push_back(only);
        }
    }

    for (auto& entry : interfaces)
    {
        sortByPriority(entry.candidates);
        entry.vendor = vendorDriverPage(entry.name);
    }
    interfaces.erase(std::remove_if(interfaces.begin(), interfaces.end(), [](const Interface& i) { return i.candidates.empty(); }),
                     interfaces.end());
    return interfaces;
}

WrapperRouting wrapperRouting(const juce::String& hardware, const juce::StringArray& otherHardware,
                              const juce::StringArray& outputChannels, const juce::StringArray& inputChannels, bool needsInput)
{
    // The engine plays and records through the first channels.
    const auto firstIs = [](const juce::StringArray& channels, const juce::String& name)
    {
        return ! channels.isEmpty() && shareHardware(channels[0], name);
    };
    if (firstIs(outputChannels, hardware) && (! needsInput || firstIs(inputChannels, hardware)))
        return WrapperRouting::target;

    // Only with a name to go by: a driver that calls its channels "Input 0" may well be right.
    for (const auto* channels : { &outputChannels, &inputChannels })
        for (const auto& channel : *channels)
            if (shareHardware(channel, hardware))
                return WrapperRouting::elsewhere;
    for (const auto& other : otherHardware)
        if (firstIs(outputChannels, other) || firstIs(inputChannels, other))
            return WrapperRouting::elsewhere;
    return WrapperRouting::unknown;
}

int preferredIndex(const std::vector<Interface>& interfaces)
{
    // A real interface before onboard sound, anything before Bluetooth.
    const auto score = [](const Interface& i)
    {
        return (i.ownAsio ? 100 : 0) + (i.vendor.found() ? 40 : 0) + (i.name.containsIgnoreCase("USB") ? 20 : 0)
             + (i.hasInput ? 10 : 0) + (i.systemDefault ? 5 : 0) - (i.bluetooth ? 200 : 0);
    };
    int best = -1;
    for (int index = 0; index < static_cast<int>(interfaces.size()); ++index)
        if (best < 0 || score(interfaces[static_cast<size_t>(index)]) > score(interfaces[static_cast<size_t>(best)]))
            best = index;
    return best;
}

std::vector<int> bufferSizesToTry(const juce::Array<int>& available)
{
    std::vector<int> inRange;
    for (const auto size : available)
        if (size >= 64 && size <= 256)
            inRange.push_back(size);
    std::sort(inRange.begin(), inRange.end(), std::greater<>());
    inRange.erase(std::unique(inRange.begin(), inRange.end()), inRange.end());
    if (inRange.empty())
    {
        // Nothing in the useful range: the smallest size above it, else the largest below.
        int above = 0, below = 0;
        for (const auto size : available)
        {
            if (size > 256 && (above == 0 || size < above)) above = size;
            if (size < 64 && size > below) below = size;
        }
        if (above > 0) return { above };
        if (below > 0) return { below };
        return {};
    }
    if (inRange.size() <= 4)
        return inRange;
    // Many sizes (some drivers offer every multiple of 8): the ends and two even steps between.
    std::vector<int> picked;
    for (int step = 0; step < 4; ++step)
        picked.push_back(inRange[static_cast<size_t>(std::lround(step * (static_cast<double>(inRange.size()) - 1.0) / 3.0))]);
    return picked;
}

Rating rate(double milliseconds)
{
    return milliseconds < 10.0 ? Rating::great : milliseconds <= 20.0 ? Rating::playable : Rating::slow;
}

int pickBest(const std::vector<Trial>& trials)
{
    int best = -1;
    for (int index = 0; index < static_cast<int>(trials.size()); ++index)
    {
        const auto& trial = trials[static_cast<size_t>(index)];
        if (trial.stable() && (best < 0 || trial.latencyMs < trials[static_cast<size_t>(best)].latencyMs))
            best = index;
    }
    if (best >= 0)
    {
        // Little reserve: the next larger stable buffer of the same driver, if it was tried.
        const auto& fastest = trials[static_cast<size_t>(best)];
        if (fastest.peakLoad > 0.5)
        {
            int relaxed = -1;
            for (int index = 0; index < static_cast<int>(trials.size()); ++index)
            {
                const auto& trial = trials[static_cast<size_t>(index)];
                if (trial.stable() && trial.candidate.type == fastest.candidate.type && trial.candidate.output == fastest.candidate.output
                    && trial.bufferSize > fastest.bufferSize
                    && (relaxed < 0 || trial.bufferSize < trials[static_cast<size_t>(relaxed)].bufferSize))
                    relaxed = index;
            }
            if (relaxed >= 0)
                best = relaxed;
        }
        return best;
    }
    // Nothing ran cleanly: the one with the fewest dropouts that at least plays.
    for (int index = 0; index < static_cast<int>(trials.size()); ++index)
    {
        const auto& trial = trials[static_cast<size_t>(index)];
        if (! (trial.opened && trial.running))
            continue;
        if (best < 0)
        {
            best = index;
            continue;
        }
        const auto& current = trials[static_cast<size_t>(best)];
        if (trial.dropouts < current.dropouts || (trial.dropouts == current.dropouts && trial.peakLoad < current.peakLoad))
            best = index;
    }
    return best;
}

//==============================================================================
std::vector<float> probeBurst(double sampleRate)
{
    // 12 ms, 700 Hz to 7 kHz: short enough to place exactly, wide enough to
    // survive any interface's filters, and nowhere near a mains hum.
    const auto length = std::max(64, static_cast<int>(std::lround(sampleRate * 0.012)));
    std::vector<float> burst(static_cast<size_t>(length));
    const auto low = 700.0, high = 7000.0;
    const auto duration = length / sampleRate;
    const auto ratio = std::log(high / low);
    for (int index = 0; index < length; ++index)
    {
        const auto t = index / sampleRate;
        const auto phase = juce::MathConstants<double>::twoPi * low * duration / ratio * (std::exp(t / duration * ratio) - 1.0);
        const auto window = 0.5 - 0.5 * std::cos(juce::MathConstants<double>::twoPi * index / (length - 1.0));
        burst[static_cast<size_t>(index)] = static_cast<float>(std::sin(phase) * window);
    }
    return burst;
}

LoopbackTiming loopbackTiming(double sampleRate, int bursts)
{
    LoopbackTiming timing;
    timing.bursts = std::max(1, bursts);
    // Long enough for an output that mutes itself on digital silence to wake up
    // under the probe's keep-awake noise (iRig HD X: about 150 ms).
    timing.firstBurst = static_cast<int>(std::lround(sampleRate * 0.45));
    timing.interval = static_cast<int>(std::lround(sampleRate * 0.33));
    // After the last burst: room for the longest delay that is searched for.
    timing.total = timing.firstBurst + timing.interval * timing.bursts;
    return timing;
}

LoopbackResult findLoopbackDelay(const float* recording, int numSamples, double sampleRate, int bursts)
{
    LoopbackResult result;
    const auto burst = probeBurst(sampleRate);
    const auto length = static_cast<int>(burst.size());
    const auto timing = loopbackTiming(sampleRate, bursts);
    // Stay clear of the next burst.
    const auto maxLag = timing.interval - length - 1;
    double burstEnergy = 0.0;
    for (const auto sample : burst)
        burstEnergy += static_cast<double>(sample) * sample;
    if (recording == nullptr || burstEnergy <= 0.0 || maxLag <= 0)
        return result;

    // Nothing has been played before the first burst: what the input holds there
    // is feedback or hum, not the measurement.
    if (const auto idle = std::min(timing.firstBurst, numSamples); idle > 0)
    {
        double energy = 0.0;
        for (int i = 0; i < idle; ++i)
            energy += static_cast<double>(recording[i]) * recording[i];
        result.idleDb = std::max(-120.0, 10.0 * std::log10(energy / idle + 1.0e-12));
    }

    std::vector<int> delays;
    double weakest = 1.0;
    for (int index = 0; index < timing.bursts; ++index)
    {
        const auto start = timing.firstBurst + index * timing.interval;
        if (start + maxLag + length > numSamples)
            break;
        // Energy of the recording under the sliding window, kept as a running sum.
        double windowEnergy = 0.0;
        for (int i = 0; i < length; ++i)
            windowEnergy += static_cast<double>(recording[start + i]) * recording[start + i];
        double bestScore = 0.0;
        int bestLag = 0;
        for (int lag = 0; lag < maxLag; ++lag)
        {
            const auto* window = recording + start + lag;
            double sum = 0.0;
            for (int i = 0; i < length; ++i)
                sum += static_cast<double>(window[i]) * burst[static_cast<size_t>(i)];
            const auto score = windowEnergy > 1.0e-12 ? std::abs(sum) / std::sqrt(windowEnergy * burstEnergy) : 0.0;
            // Ignore windows that hold next to nothing: noise correlates by chance.
            if (score > bestScore && windowEnergy > burstEnergy * 1.0e-6)
            {
                bestScore = score;
                bestLag = lag;
            }
            windowEnergy += static_cast<double>(window[length]) * window[length] - static_cast<double>(window[0]) * window[0];
            windowEnergy = std::max(0.0, windowEnergy);
        }
        delays.push_back(bestLag);
        weakest = std::min(weakest, bestScore);
    }
    if (delays.empty())
        return result;
    std::sort(delays.begin(), delays.end());
    result.delaySamples = delays[delays.size() / 2];
    result.confidence = weakest;
    // Every burst must be found clearly and at the same place.
    result.detected = weakest > 0.5 && delays.back() - delays.front() <= 2;
    return result;
}

//==============================================================================
Level judgeLevel(float peakDb)
{
    if (peakDb < -50.0f) return Level::silent;
    if (peakDb < -20.0f) return Level::low;
    if (peakDb <= -6.0f) return Level::good;
    if (peakDb <= -1.0f) return Level::hot;
    return Level::clipping;
}
} // namespace setup
