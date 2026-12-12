#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <thread>

#include <juce_gui_basics/juce_gui_basics.h>

#include "audio/AudioEngine.h"
#include "diagnostics/ProblemReport.h"

namespace nam::ui
{
/** From "that sounded wrong" to one file to send.

    Three ways in: a capture of up to three minutes (start, reproduce the
    problem, stop), the last 30 seconds the flight recorder always keeps, or
    the log and the state alone. Each asks what was heard and writes a ZIP into
    Documents/JamFoundry/Problemberichte on a background thread. Nothing is
    sent anywhere.

    Message thread. */
class ProblemReporter final : private juce::Timer
{
public:
    struct Sources
    {
        std::function<juce::String()> state;           // program, device, rig, project as text
        std::function<juce::StringArray()> trackNames; // in the order of the arrangement
    };

    ProblemReporter(AudioEngine&, Sources, juce::Component* dialogParent);
    ~ProblemReporter() override;

    void startCapture();
    /** Ends the capture and asks for the note; the capture also ends by itself after three minutes. */
    void finishCapture();
    /** "This is the spot": marks the block being played. */
    void mark();
    void reportLast();
    void exportLog();

    [[nodiscard]] bool isCapturing() const noexcept;
    [[nodiscard]] double capturedSeconds() const noexcept;
    /** A report is being asked about or written. */
    [[nodiscard]] bool isBusy() const noexcept { return prompt != nullptr || writing; }
    [[nodiscard]] juce::String status() const { return statusText; }

private:
    void timerCallback() override;
    void ask(problemreport::Input input, const juce::String& title, const juce::String& question);
    void build(problemreport::Input input);
    void finished(const juce::Result& result, const juce::File& zip);
    [[nodiscard]] problemreport::Input gather(FlightRecorder::Capture capture, const juce::String& kind) const;

    AudioEngine& engine;
    Sources sources;
    juce::Component* parent = nullptr;
    juce::String statusText;
    std::unique_ptr<juce::AlertWindow> prompt;
    std::unique_ptr<problemreport::Input> pending;
    std::thread worker;
    bool writing = false;

    JUCE_DECLARE_WEAK_REFERENCEABLE(ProblemReporter)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ProblemReporter)
};
} // namespace nam::ui
