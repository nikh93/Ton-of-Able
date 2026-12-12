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

juce::String text(const char* utf8)
{
    return juce::String(juce::CharPointer_UTF8(utf8));
}

juce::String clockTime(double seconds)
{
    const auto whole = static_cast<int>(seconds);
    return juce::String(whole / 60) + ":" + juce::String(whole % 60).paddedLeft('0', 2);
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

    // The problem report (shown once a reporter is set).
    for (auto* button : { &captureButton, &lastButton, &logButton })
    {
        button->setWantsKeyboardFocus(false);
        addChildComponent(*button);
    }
    reportLabel.setColour(juce::Label::textColourId, AmberTheme::subduedText());
    reportLabel.setJustificationType(juce::Justification::centredLeft);
    reportLabel.setFont(AmberTheme::font(12.5f));
    reportLabel.setMinimumHorizontalScale(0.7f);
    addChildComponent(reportLabel);
    captureButton.onClick = [this]
    {
        if (reporter == nullptr)
            return;
        if (reporter->isCapturing())
            reporter->finishCapture();
        else
            reporter->startCapture();
        refresh();
    };
    lastButton.onClick = [this]
    {
        if (reporter == nullptr)
            return;
        // While a capture runs this button marks the spot.
        if (reporter->isCapturing())
            reporter->mark();
        else
            reporter->reportLast();
        refresh();
    };
    logButton.onClick = [this]
    {
        if (reporter != nullptr)
            reporter->exportLog();
        refresh();
    };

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
    if (reporter != nullptr)
    {
        auto buttons = bounds.removeFromTop(26);
        const auto gap = 8;
        const auto width = (buttons.getWidth() - 2 * gap) / 3;
        captureButton.setBounds(buttons.removeFromLeft(width + 30));
        buttons.removeFromLeft(gap);
        lastButton.setBounds(buttons.removeFromLeft(width));
        buttons.removeFromLeft(gap);
        logButton.setBounds(buttons);
        bounds.removeFromTop(4);
        reportLabel.setBounds(bounds.removeFromTop(20));
        bounds.removeFromTop(6);
    }
    logView.setBounds(bounds);
}

void DiagnosticsPanel::setReporter(ProblemReporter* newReporter)
{
    reporter = newReporter;
    for (auto* component : std::initializer_list<juce::Component*> { &captureButton, &lastButton, &logButton, &reportLabel })
        component->setVisible(reporter != nullptr);
    resized();
    refresh();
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

    if (reporter != nullptr)
    {
        const auto capturing = reporter->isCapturing();
        const auto busy = reporter->isBusy();
        const auto limit = clockTime(FlightRecorder::maximumCaptureSeconds);
        captureButton.setButtonText(capturing ? "Aufnahme beenden  " + clockTime(reporter->capturedSeconds()) + " / " + limit
                                              : juce::String("Soundproblem aufnehmen"));
        captureButton.setTooltip(capturing ? text("Beendet die Aufnahme und speichert den Bericht. Nach ") + limit + text(" Minuten endet sie von selbst.")
                                           : text("Nimmt bis zu ") + limit + text(" Minuten auf, was zu hören ist, und misst dabei jeden Audioblock, die Spuren und den Rechner. "
                                                  "Starten, das Problem vorführen, beenden."));
        if (capturing)
            captureButton.setColour(juce::TextButton::buttonColourId, AmberTheme::danger().withAlpha(0.75f));
        else
            captureButton.removeColour(juce::TextButton::buttonColourId);
        lastButton.setButtonText(capturing ? text("Jetzt ist es zu hören") : juce::String("Die letzten 30 s melden"));
        lastButton.setTooltip(capturing ? text("Setzt eine Marke an diese Stelle der Aufnahme.")
                                        : text("Das Problem war gerade eben zu hören? JamFoundry schreibt immer die letzten 30 Sekunden mit und speichert sie als Bericht."));
        logButton.setButtonText("Nur Protokoll exportieren");
        logButton.setTooltip(text("Speichert Protokoll, Zustand und Rechnerauslastung ohne Tonaufnahme."));
        captureButton.setEnabled(capturing || ! busy);
        lastButton.setEnabled(capturing || ! busy);
        logButton.setEnabled(! capturing && ! busy);
        const auto status = reporter->status();
        reportLabel.setText(status.isNotEmpty() ? status
                                                : text("Etwas klingt falsch? Nimm es auf oder melde die letzten 30 Sekunden: Es entsteht eine Datei zum Verschicken."),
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
