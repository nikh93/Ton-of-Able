#pragma once

#include <vector>

#include <juce_core/juce_core.h>

/**
    The decisions of the setup assistant, free of devices and UI so they can be
    unit-tested: which entries of the driver lists belong to one interface, which
    buffer sizes are worth trying, which trial wins, how a loopback recording
    turns into a latency and what a guitar level means.
*/
namespace setup
{
/** Driver types in the order they are tried: the fastest kind first. */
juce::StringArray driverPriority();

/** Short name of a driver type for the UI ("WASAPI Exklusiv" instead of "Windows Audio (Exclusive Mode)"). */
juce::String driverLabel(const juce::String& type);

/** ASIO4ALL, FlexASIO and other wrappers that are not written for one interface. */
bool isGenericAsio(const juce::String& driverName);

/** Wireless outputs add 100 ms and more, whatever the driver. */
bool looksLikeBluetooth(const juce::String& deviceName);
/** Interfaces whose controls the assistant explains for the cable measurement. */
enum class KnownInterface { generic, irigHdX };
KnownInterface knownInterface(const juce::String& deviceName);

struct VendorLink
{
    juce::String vendor, url;
    juce::String driver; // the driver's name when the link leads to that one driver
    [[nodiscard]] bool found() const { return url.isNotEmpty(); }
};

/** The manufacturer's driver download page for a device name, if the maker is known. */
VendorLink vendorDriverPage(const juce::String& deviceName);

/** The devices one driver type offers. */
struct DriverDevices
{
    juce::String type;
    juce::StringArray outputs, inputs;
    int defaultOutput = -1, defaultInput = -1;
};

/** One way to open an interface. */
struct Candidate
{
    juce::String type, output, input;
    bool generic = false; // a universal ASIO wrapper
};

/** One piece of hardware, with every driver that can open it. */
struct Interface
{
    juce::String name;
    std::vector<Candidate> candidates; // in driverPriority() order
    bool bluetooth = false;
    bool ownAsio = false;       // an ASIO driver written for this interface
    bool systemDefault = false; // the output the operating system currently plays through
    bool hasInput = true;
    VendorLink vendor;
};

/** Groups the driver lists by hardware. The best first choice is at preferredIndex(). */
std::vector<Interface> groupInterfaces(const std::vector<DriverDevices>& drivers);
int preferredIndex(const std::vector<Interface>& interfaces);

/** A wrapper such as ASIO4ALL drives whatever is switched on in its own panel,
    which need not be the interface the user chose. Its channel names tell:
    ASIO4ALL calls them "iRig HD X 1", "Realtek(R) Audio 2". */
enum class WrapperRouting
{
    unknown,  // the channel names say nothing about hardware ("Input 0")
    target,   // the first output and input belong to the interface
    elsewhere // they belong to other hardware, or to several devices at once
};
WrapperRouting wrapperRouting(const juce::String& hardware, const juce::StringArray& otherHardware,
                              const juce::StringArray& outputChannels, const juce::StringArray& inputChannels, bool needsInput);

/** Buffer sizes worth a trial, largest first: at most four between 64 and 256
    samples, or the smallest one the driver offers if it has none in that range. */
std::vector<int> bufferSizesToTry(const juce::Array<int>& available);

enum class Rating { great, playable, slow };
/** Below 10 ms nobody notices, up to 20 ms is playable, beyond that it drags. */
Rating rate(double milliseconds);

/** One driver and buffer size that was run with the rig under load. */
struct Trial
{
    Candidate candidate;
    double sampleRate = 0.0;
    int bufferSize = 0;
    double latencyMs = 0.0;   // input + buffer + output as reported by the driver, plus the rig
    double peakLoad = 0.0;    // longest callback (bar one stray block) relative to the time of one block
    int dropouts = 0;         // driver xruns and late callbacks
    bool opened = false, running = false;
    bool misrouted = false;   // a wrapper that is set to other hardware: not tried
    juce::String error;

    [[nodiscard]] bool stable() const { return opened && running && dropouts == 0 && peakLoad < 0.8; }
};

/** Index of the trial to use: the fastest stable one, one size up where the
    fastest leaves less than half of the time as reserve. -1 if nothing ran. */
int pickBest(const std::vector<Trial>& trials);

//==============================================================================
/** The test sound of the loopback measurement: a short windowed sweep. */
std::vector<float> probeBurst(double sampleRate);

struct LoopbackTiming
{
    int firstBurst = 0, interval = 0, bursts = 0, total = 0; // in samples
};
LoopbackTiming loopbackTiming(double sampleRate, int bursts);

struct LoopbackResult
{
    bool detected = false;
    int delaySamples = 0;
    double confidence = 0.0; // normalised correlation of the weakest burst
    double idleDb = -120.0;  // level on the input before the first burst went out
    /** Something was already sounding on the input (feedback through the interface's
        direct monitoring, hum): the measured delay may be off. */
    [[nodiscard]] bool disturbed() const noexcept { return idleDb > -40.0; }
};

/** Finds the bursts in a recording that started together with the playback. */
LoopbackResult findLoopbackDelay(const float* recording, int numSamples, double sampleRate, int bursts);

//==============================================================================
enum class Level { silent, low, good, hot, clipping };
/** What the loudest strokes of the last seconds say about the input gain. */
Level judgeLevel(float peakDb);
} // namespace setup
