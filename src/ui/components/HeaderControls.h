#pragma once

#include <functional>
#include <vector>

#include <juce_gui_basics/juce_gui_basics.h>

namespace nam::ui
{
/** The main navigation: a recessed pill with one raised segment for the
    current view. */
class SegmentedTabs final : public juce::Component, public juce::TooltipClient
{
public:
    struct Tab
    {
        juce::String label, tooltip;
    };

    void setTabs(std::vector<Tab>);
    void setSelected(int index);
    [[nodiscard]] int selected() const noexcept { return current; }
    /** Width that shows every label without squeezing. */
    [[nodiscard]] int idealWidth() const;

    /** The user picked a tab. */
    std::function<void(int)> onChange;

    void paint(juce::Graphics&) override;
    void mouseMove(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override;
    void mouseDown(const juce::MouseEvent&) override;
    juce::String getTooltip() override;

private:
    [[nodiscard]] juce::Rectangle<float> segment(int index) const;
    [[nodiscard]] int indexAt(juce::Point<float>) const;

    std::vector<Tab> tabs;
    int current = 0, hovered = -1;
};

/** A status light with a line of text that acts as a button, e.g. the audio
    device summary that opens the settings. */
class StatusChip final : public juce::Component, public juce::SettableTooltipClient
{
public:
    enum class State { ok, attention, off };

    StatusChip();
    void setText(const juce::String&);
    void setState(State);
    [[nodiscard]] int idealWidth() const;

    std::function<void()> onClick;

    void paint(juce::Graphics&) override;
    void mouseEnter(const juce::MouseEvent&) override { repaint(); }
    void mouseExit(const juce::MouseEvent&) override { repaint(); }
    void mouseUp(const juce::MouseEvent&) override;

private:
    juce::String text;
    State state = State::off;
};
} // namespace nam::ui
