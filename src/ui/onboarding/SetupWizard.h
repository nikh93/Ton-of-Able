#pragma once

#include <array>
#include <functional>
#include <memory>
#include <vector>

#include <juce_gui_basics/juce_gui_basics.h>

#include "audio/setup/DeviceTuner.h"
#include "audio/setup/SetupLogic.h"

class AudioEngine;

namespace nam::ui
{
/**
    The setup assistant: an overlay over the whole window that takes the user
    from "nothing configured" to "playing" in five steps.

      1. Interface   choose the audio interface
      2. Latenz      the fastest driver and buffer size that run without dropouts
      3. Genau       the real latency, measured with a cable from output to input
      4. Pegel       set the guitar's input level
      5. Fertig      summary

    The output stays silent until the level step, so nothing can feed back
    while cables are being moved. Runs on the message thread.
*/
class SetupWizard final : public juce::Component
{
public:
    enum class Step { interface, latency, loopback, level, done };

    SetupWizard(AudioEngine&, const juce::String& ampName);
    ~SetupWizard() override;

    /** The assistant is through (completed) or was skipped. */
    std::function<void(bool completed)> onFinished;

    /** The card that holds the current step, in this component's coordinates. */
    [[nodiscard]] juce::Rectangle<int> cardBounds() const { return scaled(card); }
    [[nodiscard]] Step currentStep() const noexcept { return step; }
    /** True while a measurement runs (the previews wait for it). */
    [[nodiscard]] bool isBusy() const;
    /** Presses the main button or the secondary one (for the previews). */
    void pressPrimary() { primaryPressed(); }
    void pressSecondary() { secondaryPressed(); }
    /** Presses "Einrichtung überspringen" (for --intro-preview). */
    void pressSkip() { finish(false); }

    void paint(juce::Graphics&) override;
    void paintOverChildren(juce::Graphics&) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress&) override;
    void mouseDown(const juce::MouseEvent&) override {}
    void mouseUp(const juce::MouseEvent&) override;
    void mouseMove(const juce::MouseEvent&) override;

private:
    class Button;
    class InterfaceList;
    enum class LoopState { idle, running, success, failed, checking, cableStillIn };
    struct Tip
    {
        juce::String text, action;
        std::function<void()> run;
    };

    void tick();
    void goTo(Step);
    void primaryPressed();
    void secondaryPressed();
    void finish(bool completed);
    void refreshInterfaces();
    void startTuning();
    void tuningDone(const setup::DeviceTuner::Outcome&);
    void buildTips();
    void showWrapperPanel(const setup::Candidate&);
    void goBackTo(Step);
    /** The finished step of the bar at the top under a point of this component, or -1. */
    [[nodiscard]] int finishedStepAt(juce::Point<int>) const;
    void showDriverMenu();
    void chooseTrial(int index);
    [[nodiscard]] std::vector<int> selectableTrials() const;
    [[nodiscard]] juce::String trialName(const setup::Trial&) const;
    void restoreWinner();
    [[nodiscard]] juce::StringArray otherInterfaceNames() const;
    [[nodiscard]] bool wrapperInDoubt() const;
    void startLoopback(bool quickCheck);
    void loopbackDone();
    void updateLevel(float seconds);
    void updateButtons();
    void layoutStep();
    /** Layout coordinates to this component's: large windows show the assistant enlarged. */
    [[nodiscard]] juce::Rectangle<int> scaled(juce::Rectangle<int> area) const
    {
        return (area.toFloat() * scale).getSmallestIntegerContainer();
    }

    void paintStepper(juce::Graphics&, juce::Rectangle<int>) const;
    void paintInterfaceStep(juce::Graphics&, juce::Rectangle<float>) const;
    void paintLatencyStep(juce::Graphics&, juce::Rectangle<float>) const;
    void paintLoopbackStep(juce::Graphics&, juce::Rectangle<float>) const;
    void paintLevelStep(juce::Graphics&, juce::Rectangle<float>) const;
    void paintDoneStep(juce::Graphics&, juce::Rectangle<float>) const;
    void paintGauge(juce::Graphics&, juce::Rectangle<float>) const;

    [[nodiscard]] const setup::Interface* selectedInterface() const;
    [[nodiscard]] juce::String title() const;
    [[nodiscard]] juce::String subtitle() const;
    [[nodiscard]] double latencyNow() const;
    [[nodiscard]] setup::KnownInterface knownInterface() const;
    [[nodiscard]] juce::String driverSummary() const;

    AudioEngine& engine;
    juce::String ampName;
    setup::DeviceTuner tuner;
    Step step = Step::interface;

    // Interface.
    std::vector<setup::Interface> interfaces;
    int preferred = -1;

    // Latency.
    bool tuning = false, tuned = false;
    setup::DeviceTuner::Progress progress;
    setup::DeviceTuner::Outcome outcome;
    std::vector<Tip> tips;
    float shownMs = 0.0f; // the gauge's needle, easing towards the result
    // A wrapper driver's panel was opened from a tip: it is open instead of the
    // winner, and the search starts again once it drives the chosen interface.
    bool wrapperPanelShown = false;
    setup::Candidate wrapperShown;
    float wrapperCheckIn = 0.0f;

    // Loopback.
    LoopState loopState = LoopState::idle;
    juce::uint32 loopStarted = 0;
    double measuredMs = -1.0, reportedMs = -1.0;
    bool loopDisturbed = false; // the input was not quiet before the measurement

    // Level.
    std::array<float, 2> heldDb { -100.0f, -100.0f }; // loudest stroke of the last seconds
    std::array<float, 2> heldAge { 0.0f, 0.0f };
    float meterDb = -100.0f;
    setup::Level level = setup::Level::silent;
    bool levelSeenGood = false;

    // Layout and animation.
    juce::Rectangle<int> stepper, heading, card, footer; // in layout coordinates
    float scale = 1.0f;
    double time = 0.0;
    juce::uint32 lastTick = 0;
    juce::Image leaving;          // the previous step, fading out
    float leavingAlpha = 0.0f;
    int direction = 1;

    std::unique_ptr<Button> primary, secondary, back, skip, rescan, loopPanel, driverChoice;
    std::array<std::unique_ptr<Button>, 3> tipButtons;
    std::unique_ptr<InterfaceList> list;
    juce::Viewport listView;
    std::unique_ptr<juce::VBlankAttachment> frames;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SetupWizard)
};
} // namespace nam::ui
