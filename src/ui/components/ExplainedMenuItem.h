#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "AmberTheme.h"

namespace nam::ui
{
/** A popup menu entry with a short explanation in smaller, subdued text below its
    title: what the choice covers, for menus whose entries need more than a name.
    Add it with addExplainedItem(); clicking it runs the item's action as usual. */
class ExplainedMenuItem final : public juce::PopupMenu::CustomComponent
{
public:
    ExplainedMenuItem(juce::String titleText, juce::String explanationText)
        : title(std::move(titleText)), explanation(std::move(explanationText))
    {
        setInterceptsMouseClicks(false, false); // the menu handles hover and click
    }

    void getIdealSize(int& idealWidth, int& idealHeight) override
    {
        idealWidth = width;
        idealHeight = padding + juce::roundToInt(titleFont().getHeight() * 1.3f) + 2 + juce::roundToInt(explanationLayout().getHeight()) + padding;
    }

    void paint(juce::Graphics& g) override
    {
        const auto* item = getItem();
        const auto active = item == nullptr || item->isEnabled;
        auto row = getLocalBounds().reduced(4, 1);
        if (isItemHighlighted() && active)
        {
            g.setColour(AmberTheme::amber().withAlpha(0.2f));
            AmberTheme::fillRounded(g, row.toFloat(), 6.0f);
        }
        auto area = row.withTrimmedLeft(indent).withTrimmedRight(10).withTrimmedTop(padding - 1);
        const auto alpha = active ? 1.0f : 0.4f;
        g.setColour((isItemHighlighted() && active ? AmberTheme::amberBright() : AmberTheme::text()).withMultipliedAlpha(alpha));
        g.setFont(titleFont());
        g.drawText(title, area.removeFromTop(juce::roundToInt(titleFont().getHeight() * 1.3f)), juce::Justification::centredLeft, true);
        area.removeFromTop(2);
        explanationLayout(AmberTheme::subduedText().withMultipliedAlpha(alpha)).draw(g, area.toFloat());
    }

private:
    static constexpr int width = 460, padding = 6, indent = 26; // indent lines up with the plain items' text
    static juce::Font titleFont() { return AmberTheme::font(14.5f); }

    juce::TextLayout explanationLayout(juce::Colour colour = AmberTheme::subduedText()) const
    {
        juce::AttributedString text;
        text.append(explanation, AmberTheme::font(12.5f), colour);
        text.setLineSpacing(1.0f);
        juce::TextLayout layout;
        layout.createLayout(text, static_cast<float>(width - 8 - indent - 10));
        return layout;
    }

    juce::String title, explanation;
};

/** Adds an ExplainedMenuItem that runs action when chosen. */
inline void addExplainedItem(juce::PopupMenu& menu, const juce::String& title, const juce::String& explanation,
                             std::function<void()> action, bool enabled = true)
{
    juce::PopupMenu::Item item(title);
    item.customComponent = new ExplainedMenuItem(title, explanation);
    item.action = std::move(action);
    item.isEnabled = enabled;
    menu.addItem(std::move(item));
}
} // namespace nam::ui
