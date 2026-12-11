#pragma once

#include <atomic>
#include <memory>
#include <vector>

#include <juce_audio_devices/juce_audio_devices.h>

/**
    Audio devices that exist only in software, for trying the setup assistant
    without hardware (--setup-demo) and for its previews. They carry the names
    of the Windows driver types, run callbacks in real time, drop out below a
    buffer size of their own and can loop their output back to the input like a
    cable does.
*/
namespace setup::simulation
{
struct DeviceSpec
{
    juce::String output, input;
    std::vector<int> bufferSizes;
    int inputLatency = 0, outputLatency = 0; // what the "driver" reports
    int hiddenLatency = 0;                   // what it adds without saying so
    int smallestStableBuffer = 0;            // below this it reports dropouts
};

/** Demo switches, read by the running device. */
struct Controls
{
    std::atomic<bool> cableLoop { false };    // a cable from the output to the input
    std::atomic<float> howl { 0.0f };         // level of a feedback tone while the cable is in (0: none)
    std::atomic<float> guitarPeak { 0.0f };   // level of a strummed guitar on input 1 (0: silence)
};
Controls& controls();

/** Turns the simulation on: the device manager then lists only simulated drivers. */
void enable();
[[nodiscard]] bool enabled();

/** The demo's driver types (ASIO and the WASAPI modes with an interface, onboard sound and a Bluetooth headset). */
std::vector<std::unique_ptr<juce::AudioIODeviceType>> createDeviceTypes();

/** One driver type with the given devices (for tests). */
std::unique_ptr<juce::AudioIODeviceType> createDeviceType(const juce::String& typeName, std::vector<DeviceSpec> devices);
} // namespace setup::simulation
