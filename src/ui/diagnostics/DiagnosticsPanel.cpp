#include "DiagnosticsPanel.h"

#include "../components/AmberTheme.h"

namespace nam::ui
{
namespace
{
constexpr int maximumVisibleEntries = 6;

juce::String formatMilliseconds(double value)
{
    return juce::String(value, value < 10.0 ? 2 : 1) + " ms";
}
}

DiagnosticsPanel::DiagnosticsPanel(PerformanceProvider newPerformanceProvider,
                                   LogProvider newLogProvider,
                                   int refreshIntervalMs)
    : performanceProvider(std::move(newPerformanceProvider)),
      logProvider(std::move(newLogProvider))
{
    jassert(performanceProvider != nullptr);
    jassert(logProvider != nullptr);

    for (auto* label : { &loadLabel, &timingLabel, &blockLabel })
    {
        label->setColour(juce::Label::textColourId, AmberTheme::text());
        label->setJustificationType(juce::Justification::centredLeft);
        label->setFont(AmberTheme::font(13.5f));
        addAndMakeVisible(*label);
    }

    logView.setMultiLine(true);
    logView.setReadOnly(true);
    logView.setScrollbarsShown(true);
    logView.setCaretVisible(false);
    logView.setColour(juce::TextEditor::backgroundColourId, AmberTheme::well());
    logView.setColour(juce::TextEditor::textColourId, AmberTheme::subduedText());
    logView.setFont(juce::Font(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), 12.0f, juce::Font::plain)));
    addAndMakeVisible(logView);

    refresh();
    startTimer(juce::jmax(100, refreshIntervalMs));
}

DiagnosticsPanel::~DiagnosticsPanel()
{
    stopTimer();
}

void DiagnosticsPanel::paint(juce::Graphics& graphics)
{
    // Floats above the view: an opaque raised card with a clear frame.
    const auto bounds = getLocalBounds().toFloat();
    graphics.setGradientFill({ AmberTheme::surfaceRaised().brighter(0.03f), 0.0f, 0.0f, AmberTheme::surface(), 0.0f, bounds.getBottom(), false });
    AmberTheme::fillRounded(graphics, bounds, AmberTheme::cardRadius);
    graphics.setColour(juce::Colours::white.withAlpha(0.16f));
    AmberTheme::strokeRounded(graphics, bounds.reduced(0.5f), AmberTheme::cardRadius, 1.0f);
    AmberTheme::drawCaption(graphics, "DIAGNOSE", getLocalBounds().reduced(16, 0).removeFromTop(38));
}

void DiagnosticsPanel::resized()
{
    auto bounds = getLocalBounds().reduced(16, 0);
    bounds.removeFromTop(38);
    bounds.removeFromBottom(14);
    // The three readings side by side, the log below.
    auto readings = bounds.removeFromTop(22);
    const auto third = readings.getWidth() / 3;
    loadLabel.setBounds(readings.removeFromLeft(third));
    timingLabel.setBounds(readings.removeFromLeft(third + 30));
    blockLabel.setBounds(readings);
    bounds.removeFromTop(8);
    logView.setBounds(bounds);
}

void DiagnosticsPanel::refresh()
{
    if (performanceProvider != nullptr)
    {
        const auto snapshot = performanceProvider();
        loadLabel.setText("Auslastung: " + juce::String(snapshot.realtimeLoad * 100.0, 1) + " %", juce::dontSendNotification);
        timingLabel.setText("Block: " + formatMilliseconds(snapshot.averageMilliseconds)
                                + " Mittel / " + formatMilliseconds(snapshot.peakMilliseconds) + " Spitze",
                            juce::dontSendNotification);
        blockLabel.setText(juce::String(juce::CharPointer_UTF8("Bl\xc3\xb6" "cke: ")) + juce::String(snapshot.processedBlocks)
                               + juce::String(juce::CharPointer_UTF8("   Aussetzer: ")) + juce::String(snapshot.xruns),
                           juce::dontSendNotification);
    }

    if (logProvider != nullptr)
    {
        const auto entries = logProvider();
        juce::StringArray lines;
        const auto first = juce::jmax(0, static_cast<int>(entries.size()) - maximumVisibleEntries);
        for (int index = first; index < static_cast<int>(entries.size()); ++index)
            lines.add(formatEntry(entries[static_cast<size_t>(index)]));
        logView.setText(lines.joinIntoString("\n"), false);
    }
}

void DiagnosticsPanel::timerCallback()
{
    refresh();
}

juce::String DiagnosticsPanel::formatEntry(const Logger::Entry& entry)
{
    juce::String level;
    switch (entry.level)
    {
        case Logger::Level::debug:   level = "DBG"; break;
        case Logger::Level::info:    level = "INF"; break;
        case Logger::Level::warning: level = "WRN"; break;
        case Logger::Level::error:   level = "ERR"; break;
    }
    return entry.timestamp.formatted("%H:%M:%S") + " [" + level + "] " + entry.text;
}

juce::Colour DiagnosticsPanel::colourForLevel(Logger::Level level) noexcept
{
    return level == Logger::Level::error || level == Logger::Level::warning
             ? AmberTheme::danger() : AmberTheme::subduedText();
}
} // namespace nam::ui
