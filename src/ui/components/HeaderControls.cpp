#include "HeaderControls.h"

#include "AmberTheme.h"

namespace nam::ui
{
using Theme = AmberTheme;

namespace
{
constexpr float tabPadding = 20.0f;
juce::Font tabFont() { return Theme::font(13.5f, true).withExtraKerningFactor(0.05f); }
juce::Font chipFont() { return Theme::font(14.0f); }
}

void SegmentedTabs::setTabs(std::vector<Tab> newTabs)
{
    tabs = std::move(newTabs);
    current = juce::jlimit(0, std::max(0, static_cast<int>(tabs.size()) - 1), current);
    repaint();
}

void SegmentedTabs::setSelected(int index)
{
    if (index != current && juce::isPositiveAndBelow(index, static_cast<int>(tabs.size())))
    {
        current = index;
        repaint();
    }
}

int SegmentedTabs::idealWidth() const
{
    auto width = 6.0f;
    for (const auto& tab : tabs)
        width += juce::GlyphArrangement::getStringWidth(tabFont(), tab.label) + 2.0f * tabPadding;
    return juce::roundToInt(std::ceil(width));
}

juce::Rectangle<float> SegmentedTabs::segment(int index) const
{
    // Segments share the width in proportion to their labels.
    const auto inner = getLocalBounds().toFloat().reduced(3.0f);
    auto total = 0.0f, before = 0.0f, own = 0.0f;
    for (int i = 0; i < static_cast<int>(tabs.size()); ++i)
    {
        const auto width = juce::GlyphArrangement::getStringWidth(tabFont(), tabs[static_cast<size_t>(i)].label) + 2.0f * tabPadding;
        if (i < index) before += width;
        if (i == index) own = width;
        total += width;
    }
    if (total <= 0.0f)
        return {};
    const auto scale = inner.getWidth() / total;
    return { inner.getX() + before * scale, inner.getY(), own * scale, inner.getHeight() };
}

int SegmentedTabs::indexAt(juce::Point<float> point) const
{
    for (int i = 0; i < static_cast<int>(tabs.size()); ++i)
        if (segment(i).contains(point))
            return i;
    return -1;
}

void SegmentedTabs::paint(juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    const auto radius = std::min(10.0f, bounds.getHeight() * 0.5f);
    Theme::drawWell(g, bounds, radius);
    for (int i = 0; i < static_cast<int>(tabs.size()); ++i)
    {
        const auto area = segment(i);
        const auto isCurrent = i == current;
        if (isCurrent)
        {
            const auto chip = area.reduced(0.5f);
            g.setColour(juce::Colours::black.withAlpha(0.35f));
            AmberTheme::fillRounded(g, chip.translated(0.0f, 1.5f), radius - 3.0f);
            g.setGradientFill({ Theme::control().brighter(0.16f), 0.0f, chip.getY(), Theme::control().darker(0.02f), 0.0f, chip.getBottom(), false });
            AmberTheme::fillRounded(g, chip, radius - 3.0f);
            g.setColour(juce::Colours::white.withAlpha(0.11f));
            AmberTheme::strokeRounded(g, chip, radius - 3.0f, 1.0f);
            // The accent: a short line under the label.
            g.setColour(Theme::amber());
            AmberTheme::fillRounded(g, chip.withSizeKeepingCentre(18.0f, 2.0f).withBottomY(chip.getBottom() - 3.0f), 1.0f);
        }
        g.setFont(tabFont());
        g.setColour(isCurrent ? Theme::amberBright() : i == hovered ? Theme::text() : Theme::subduedText());
        g.drawText(tabs[static_cast<size_t>(i)].label, area.translated(0.0f, isCurrent ? -1.0f : 0.0f), juce::Justification::centred, false);
    }
}

void SegmentedTabs::mouseMove(const juce::MouseEvent& event)
{
    const auto index = indexAt(event.position);
    if (index != hovered)
    {
        hovered = index;
        setMouseCursor(index >= 0 && index != current ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
        repaint();
    }
}

void SegmentedTabs::mouseExit(const juce::MouseEvent&)
{
    hovered = -1;
    repaint();
}

void SegmentedTabs::mouseDown(const juce::MouseEvent& event)
{
    const auto index = indexAt(event.position);
    if (index < 0 || index == current)
        return;
    current = index;
    repaint();
    if (onChange)
        onChange(index);
}

juce::String SegmentedTabs::getTooltip()
{
    const auto index = indexAt(getMouseXYRelative().toFloat());
    return index >= 0 ? tabs[static_cast<size_t>(index)].tooltip : juce::String();
}

//==============================================================================
StatusChip::StatusChip()
{
    setMouseCursor(juce::MouseCursor::PointingHandCursor);
}

void StatusChip::setText(const juce::String& newText)
{
    if (text != newText)
    {
        text = newText;
        repaint();
    }
}

void StatusChip::setState(State newState)
{
    if (state != newState)
    {
        state = newState;
        repaint();
    }
}

int StatusChip::idealWidth() const
{
    return juce::roundToInt(std::ceil(juce::GlyphArrangement::getStringWidth(chipFont(), text))) + 40;
}

void StatusChip::paint(juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat().reduced(0.5f);
    const auto radius = bounds.getHeight() * 0.5f;
    const auto over = isMouseOver();
    g.setColour(juce::Colours::white.withAlpha(over ? 0.08f : 0.035f));
    AmberTheme::fillRounded(g, bounds, radius);
    g.setColour(juce::Colours::white.withAlpha(over ? 0.16f : 0.07f));
    AmberTheme::strokeRounded(g, bounds, radius, 1.0f);

    auto content = getLocalBounds().reduced(12, 0);
    const auto led = content.removeFromLeft(8).toFloat().withSizeKeepingCentre(8.0f, 8.0f);
    Theme::drawLed(g, led, state != State::off, state == State::ok ? Theme::positive() : Theme::amber());
    content.removeFromLeft(8);
    g.setFont(chipFont());
    g.setColour(state == State::attention ? Theme::amberBright() : over ? Theme::text() : Theme::subduedText().brighter(0.15f));
    g.drawFittedText(text, content, juce::Justification::centredLeft, 1, 0.85f);
}

void StatusChip::mouseUp(const juce::MouseEvent& event)
{
    if (event.mouseWasClicked() && onClick)
        onClick();
}
} // namespace nam::ui
