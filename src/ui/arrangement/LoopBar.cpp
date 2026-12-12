#include "LoopBar.h"

#include "daw/DawText.h"
#include "ui/components/AmberTheme.h"
#include "ui/shortcuts/Shortcuts.h"

namespace nam::ui
{
using daw::text;
using Theme = AmberTheme;

namespace
{
juce::String decimal(double value, int places = 1)
{
    return juce::String(value, std::abs(value - std::round(value)) < 0.05 ? 0 : places).replaceCharacter('.', ',');
}

juce::String barsWord(int bars) { return juce::String(bars) + text(bars == 1 ? " Takt" : " Takte"); }
} // namespace

LoopBar::LoopBar(daw::ArrangementController& c, TimelineComponent& t, int width) : controller(c), timeline(t), labelWidth(width)
{
    halve.setButtonText(text("÷2"));
    twice.setButtonText(text("×2"));
    hintToggle.setButtonText("?");
    hintToggle.setClickingTogglesState(true);
    hintToggle.setToggleState(true, juce::dontSendNotification);
    previous.setConnectedEdges(juce::Button::ConnectedOnRight);
    next.setConnectedEdges(juce::Button::ConnectedOnLeft);
    halve.setConnectedEdges(juce::Button::ConnectedOnRight);
    twice.setConnectedEdges(juce::Button::ConnectedOnLeft);
    // A hint about the last gesture would be stale once the loop is moved from here.
    previous.onClick = [this] { topic = Topic::none; controller.shiftLoop(-1); };
    next.onClick = [this] { topic = Topic::none; controller.shiftLoop(1); };
    halve.onClick = [this] { topic = Topic::none; controller.scaleLoop(0.5); };
    twice.onClick = [this] { topic = Topic::none; controller.scaleLoop(2.0); };
    hintToggle.onClick = [this] { setHintsShown(hintToggle.getToggleState()); };
    for (auto* button : std::initializer_list<juce::Button*> { &previous, &next, &halve, &twice, &hintToggle })
    {
        button->setWantsKeyboardFocus(false);
        addAndMakeVisible(*button);
    }
    setInterceptsMouseClicks(false, true);
}

juce::String LoopBar::key(juce::CommandID id) const
{
    if (keyText)
        if (const auto keys = keyText(id); keys.isNotEmpty())
            return keys;
    if (const auto* command = findCommand(id); command != nullptr && ! command->defaultKeys.empty())
        return describeKey(command->defaultKeys.front());
    return {};
}

void LoopBar::setHintsShown(bool shown)
{
    showHints = shown;
    hintToggle.setToggleState(shown, juce::dontSendNotification);
    hintToggle.setTooltip(shown ? text("Erklärungen ausblenden") : text("Erklärungen zum Loop einblenden"));
    repaint();
}

void LoopBar::setTopic(Topic newTopic, int value, double seconds)
{
    topic = newTopic;
    topicValue = value;
    topicUntil = juce::Time::getMillisecondCounter() + static_cast<juce::uint32>(seconds * 1000.0);
    repaint();
}

void LoopBar::cue(TimelineComponent::LoopCue kind, int value)
{
    switch (kind)
    {
        case TimelineComponent::LoopCue::ranged: setTopic(Topic::ranged); break;
        case TimelineComponent::LoopCue::part: setTopic(Topic::part, value); break;
        case TimelineComponent::LoopCue::repeated: setTopic(Topic::repeated, value); break;
        case TimelineComponent::LoopCue::movedWithClips: setTopic(Topic::movedWithClips); break;
    }
}

void LoopBar::freeLoopFound(int bars, double bpm)
{
    topicBpm = bpm;
    setTopic(Topic::found, bars, 45.0);
}

bool LoopBar::wanted() const
{
    const auto& state = controller.state();
    return controller.isRecordingFree() || (state.loopEnabled && state.hasLoop());
}

void LoopBar::openNow()
{
    height = wanted() ? openHeight : 0;
    refresh();
}

int LoopBar::update()
{
    if (topic != Topic::none && juce::Time::getMillisecondCounter() > topicUntil)
        topic = Topic::none;
    const auto target = wanted() ? openHeight : 0;
    if (height != target && ! juce::ModifierKeys::getCurrentModifiersRealtime().isAnyMouseButtonDown())
        height = target > height ? std::min(target, height + 12) : std::max(target, height - 12);
    if (height > 0)
        refresh();
    return height;
}

juce::String LoopBar::hint() const
{
    namespace cmd = commands;
    if (controller.isRecordingFree())
        return text("Spiel deinen Loop – ohne Klick und Vorzähler. ") + key(cmd::record) + text(" schließt ihn und er läuft gleich weiter, ")
             + key(cmd::playStop) + text(" stoppt. Tempo und Takte ergeben sich aus dem, was du spielst.");
    if (controller.isRecordingLoop())
        return text("Jede Runde wird ein Take. Nach dem Stopp wählst du im Clip unter TAKE den besten (") + key(cmd::previousTake) + " / " + key(cmd::nextTake) + ").";
    switch (topic)
    {
        case Topic::found:
            return text("Loop erkannt: ") + barsWord(topicValue) + text(" bei ") + decimal(topicBpm) + text(" BPM. Zählst du anders? Wähle links die Taktzahl – das Tempo folgt.");
        case Topic::counted:
            return text("Das Raster liegt jetzt auf dem Loop: ") + barsWord(topicValue) + text(" bei ") + decimal(controller.state().bpm) + text(" BPM. ")
                 + key(cmd::undo) + text(" nimmt es zurück.");
        case Topic::ranged:
            return text("Balken ziehen verschiebt, Enden ändern die Länge · Alt = ohne Raster · Doppelklick in der Loop-Spur = Songteil oder Takt · Rechtsklick = mehr");
        case Topic::part:
            return (topicValue > 0 ? text("Der Loop liegt auf dem Songteil. ") : text("Der Loop liegt auf diesem Takt. "))
                 + key(cmd::loopNext) + text(" springt eine Loop-Länge weiter, ") + key(cmd::loopDouble) + text(" verdoppelt.");
        case Topic::repeated:
            return juce::String(topicValue) + text(topicValue == 1 ? " Kopie angelegt" : " Kopien angelegt") + text(" – jede ist ein eigener Clip. ")
                 + key(cmd::undo) + text(" nimmt sie zurück.");
        case Topic::movedWithClips:
            return text("Der Loop lag genau über dem Clip und ist mitgewandert.");
        case Topic::none: break;
    }
    if (controller.engine().isPlaying())
        return key(cmd::loopNext) + text(" und ") + key(cmd::loopPrevious) + text(" springen eine Loop-Länge weiter oder zurück – Teil für Teil üben, ohne anzuhalten.");
    if (timeline.selectionRange())
        return text("Griff unten rechts im Clip ziehen = wiederholen · Liegt der Loop genau über dem Clip, wandert er beim Verschieben mit.");
    return key(cmd::record) + text(" nimmt im Loop Runde für Runde als Take auf · ") + key(cmd::loopSelection) + text(" legt den Loop auf die ausgewählten Clips.");
}

void LoopBar::rebuildCounts()
{
    counts.clear();
    const auto& state = controller.state();
    if (controller.loopCounts().empty() || controller.engine().isRecording())
        return;
    const auto length = state.loopEnd - state.loopStart;
    const auto now = static_cast<double>(length) / controller.grid().samplesPerBar();
    const auto isNow = [now](int bars) { return std::abs(now - bars) < 0.002; };
    for (const auto bars : { 1, 2, 3, 4, 6, 8, 12, 16, 24, 32 })
    {
        const auto bpm = daw::looptempo::tempoFor(length, state.sampleRate, bars, state.beatsPerBar, state.beatUnit);
        const auto usual = (bars & (bars - 1)) == 0 && bpm >= 45.0 && bpm <= 220.0;
        if (! usual && ! isNow(bars))
            continue;
        auto* button = counts.add(new juce::TextButton(juce::String(bars)));
        button->setWantsKeyboardFocus(false);
        button->setToggleState(isNow(bars), juce::dontSendNotification);
        button->setTooltip(text("Der Loop zählt als ") + barsWord(bars) + text(": Tempo ") + decimal(bpm) + text(" BPM. Die Aufnahmen bleiben, wie sie sind – das Taktraster richtet sich nach dem Loop."));
        button->onClick = [this, bars]
        {
            if (controller.fitTempoToLoop(bars))
                setTopic(Topic::counted, bars, 20.0);
        };
        addAndMakeVisible(button);
    }
    const auto last = counts.size() - 1;
    for (int index = 0; index <= last; ++index)
        counts[index]->setConnectedEdges((index > 0 ? juce::Button::ConnectedOnLeft : 0) | (index < last ? juce::Button::ConnectedOnRight : 0));
}

void LoopBar::refresh()
{
    const auto& state = controller.state();
    const auto grid = controller.grid();
    auto& engine = controller.engine();
    juce::String status;
    if (controller.isRecordingFree())
    {
        const auto punch = engine.punchInPosition();
        const auto seconds = punch == daw::ArrangementEngine::punchAtNextBlock ? 0.0 : std::max(0.0, static_cast<double>(engine.position() - punch) / grid.sampleRate);
        status = text("FREIE AUFNAHME  ") + juce::String(static_cast<int>(seconds) / 60) + ":" + juce::String(static_cast<int>(seconds) % 60).paddedLeft('0', 2);
    }
    else if (state.hasLoop())
    {
        // "Takt 5–8" when the loop lies on bar lines, else its positions.
        const auto bar = grid.samplesPerBar();
        const auto first = static_cast<double>(state.loopStart) / bar, last = static_cast<double>(state.loopEnd) / bar;
        const auto onLines = std::abs(first - std::round(first)) * bar < 8.0 && std::abs(last - std::round(last)) * bar < 8.0;
        const auto from = static_cast<int>(std::round(first)) + 1, to = static_cast<int>(std::round(last));
        status = onLines ? (to > from ? text("Takt ") + juce::String(from) + text("–") + juce::String(to) : text("Takt ") + juce::String(from))
                         : grid.formatPosition(state.loopStart) + text(" – ") + grid.formatPosition(state.loopEnd);
        if (! onLines || to > from)
            status << text(" · ") << TimelineComponent::barsText(grid, state.loopEnd - state.loopStart);
    }
    const auto countsKey = juce::String(state.loopEnd - state.loopStart) + "|" + juce::String(state.bpm, 6) + "|" + juce::String(state.beatsPerBar)
                         + "/" + juce::String(state.beatUnit) + "|" + juce::String(static_cast<int>(controller.loopCounts().size())) + (engine.isRecording() ? "r" : "");
    if (countsKey != shownCounts)
    {
        shownCounts = countsKey;
        rebuildCounts();
        resized();
    }
    const auto idle = ! engine.isRecording() && state.hasLoop();
    for (auto* button : std::initializer_list<juce::Button*> { &previous, &next, &halve, &twice })
        button->setVisible(idle);
    previous.setEnabled(state.loopStart >= state.loopEnd - state.loopStart);
    if (previous.getTooltip().isEmpty())
    {
        previous.setTooltip(text("Eine Loop-Länge zurück (") + key(commands::loopPrevious) + ")");
        next.setTooltip(text("Eine Loop-Länge weiter (") + key(commands::loopNext) + text(") – beim Abspielen springt die Wiedergabe mit"));
        halve.setTooltip(text("Loop halbieren (") + key(commands::loopHalve) + ")");
        twice.setTooltip(text("Loop verdoppeln (") + key(commands::loopDouble) + ")");
        setHintsShown(showHints);
    }
    const auto line = showHints ? hint() : juce::String();
    if (status != shownStatus || line != shownHint)
    {
        shownStatus = status;
        shownHint = line;
        repaint();
    }
}

void LoopBar::resized()
{
    auto area = juce::Rectangle<int>(0, 0, getWidth(), openHeight).reduced(0, 6);
    statusArea = area.removeFromLeft(labelWidth).reduced(12, 0);
    area.removeFromLeft(8);
    area.removeFromRight(10);
    hintToggle.setBounds(area.removeFromRight(26));
    area.removeFromRight(10);
    previous.setBounds(area.removeFromLeft(30));
    next.setBounds(area.removeFromLeft(30));
    area.removeFromLeft(8);
    halve.setBounds(area.removeFromLeft(34));
    twice.setBounds(area.removeFromLeft(34));
    area.removeFromLeft(16);
    countsLabelArea = countsUnitArea = {};
    if (! counts.isEmpty())
    {
        countsLabelArea = area.removeFromLeft(62);
        for (auto* button : counts)
            button->setBounds(area.removeFromLeft(button->getButtonText().length() > 1 ? 34 : 28));
        area.removeFromLeft(6);
        countsUnitArea = area.removeFromLeft(44);
        area.removeFromLeft(14);
    }
    hintArea = area;
}

void LoopBar::paint(juce::Graphics& g)
{
    const auto bounds = juce::Rectangle<int>(0, 0, getWidth(), openHeight);
    g.setColour(Theme::surface());
    g.fillRect(bounds);
    const auto recording = controller.isRecordingFree();
    const auto accent = recording ? Theme::record() : Theme::amber();
    g.setColour(accent);
    g.fillRect(bounds.withWidth(3));
    g.setColour(juce::Colours::black.withAlpha(0.5f));
    g.drawHorizontalLine(openHeight - 1, 0.0f, static_cast<float>(getWidth()));

    // Where the loop is, in the column of the track headers.
    auto status = statusArea;
    if (recording)
    {
        const auto blink = (juce::Time::getMillisecondCounter() / 400) % 2 == 0;
        g.setColour(accent.withAlpha(blink ? 1.0f : 0.45f));
        g.fillEllipse(status.removeFromLeft(16).toFloat().withSizeKeepingCentre(10.0f, 10.0f));
    }
    else
        drawIcon(g, Icon::loop, status.removeFromLeft(18).toFloat().withSizeKeepingCentre(17.0f, 17.0f), accent);
    status.removeFromLeft(6);
    if (! recording)
    {
        g.setColour(accent);
        g.setFont(juce::FontOptions(11.5f, juce::Font::bold));
        g.drawText("LOOP", status.removeFromLeft(40), juce::Justification::centredLeft, false);
    }
    g.setColour(recording ? accent : Theme::text());
    g.setFont(juce::FontOptions(13.0f, juce::Font::bold));
    g.drawText(shownStatus, status, juce::Justification::centredLeft, true);

    if (! countsLabelArea.isEmpty())
    {
        g.setColour(Theme::subduedText());
        g.setFont(juce::FontOptions(12.0f));
        g.drawText(text("zählt als"), countsLabelArea, juce::Justification::centredLeft, false);
        g.drawText(text("Takte"), countsUnitArea, juce::Justification::centredLeft, false);
    }
    if (shownHint.isNotEmpty() && hintArea.getWidth() > 80)
    {
        g.setColour(topic == Topic::found || topic == Topic::counted || recording ? Theme::text() : Theme::subduedText());
        g.setFont(juce::FontOptions(12.5f));
        g.drawFittedText(shownHint, hintArea.expanded(0, 5), juce::Justification::centredLeft, 2, 0.9f);
    }
}
} // namespace nam::ui
