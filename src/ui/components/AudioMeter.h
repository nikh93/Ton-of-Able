#pragma once

#include <array>
#include <atomic>

#include <juce_gui_basics/juce_gui_basics.h>

namespace nam::ui
{
/**
 * Visualises a peak value supplied by an audio-thread-owned atomic. The GUI polls
 * the atomic at a display rate; no GUI calls are made from the audio callback.
 */
class AudioMeter final : public juce::Component, private juce::Timer
{
public:
    explicit AudioMeter(const std::atomic<float>* peakSource = nullptr);
    ~AudioMeter() override;

    void setPeakSource(const std::atomic<float>* peakSource) noexcept;
    void setLabel(juce::String label);
    void setDecayRate(float decibelsPerSecond) noexcept;
    /** Clears the latched overload indicator on the message thread. */
    void clearClipIndicator() noexcept;

    void paint(juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;

    std::atomic<const std::atomic<float>*> source { nullptr };
    juce::String label;
    float displayedPeak = 0.0f;
    float heldPeak = 0.0f;
    float decayPerTick = 0.06f;
    bool clipping = false;
    int clipHoldTicks = 0;
    juce::Rectangle<int> meterBounds;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AudioMeter)
};

/**
 * The last seconds of two peak values as a scrolling graph, e.g. what arrives
 * at the input and what leaves the rig. Polls like AudioMeter, only while showing.
 */
class LevelHistory final : public juce::Component, private juce::Timer
{
public:
    LevelHistory(const std::atomic<float>* inputPeak, const std::atomic<float>* outputPeak);
    ~LevelHistory() override;

    void setLabels(juce::String inputName, juce::String outputName);

    void paint(juce::Graphics&) override;
    void visibilityChanged() override;

private:
    void timerCallback() override;

    static constexpr int numPoints = 360; // twelve seconds at 30 Hz
    const std::atomic<float>* input = nullptr;
    const std::atomic<float>* output = nullptr;
    std::array<float, numPoints> inputLevels {}, outputLevels {}; // 0 .. 1 on a 60 dB scale
    int head = 0;
    float inputNow = 0.0f, outputNow = 0.0f;
    juce::String inputLabel { "Eingang" }, outputLabel { "Ausgang" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(LevelHistory)
};
} // namespace nam::ui
