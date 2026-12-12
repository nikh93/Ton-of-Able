#include "SetupWizard.h"

#include <cmath>

#include "audio/AudioEngine.h"
#include "ui/components/AmberTheme.h"
#include "ui/components/BrandLogo.h"

namespace nam::ui
{
namespace
{
using Theme = AmberTheme;
using setup::Level;
using setup::Rating;

// MSVC can interpret plain narrow literals using the active Windows code page.
juce::String de(const char* utf8Text) { return juce::String::fromUTF8(utf8Text); }

/** "5,8": German decimal comma. */
juce::String number(double value, int decimals = 1) { return juce::String(value, decimals).replaceCharacter('.', ','); }

juce::Colour ratingColour(Rating rating)
{
    return rating == Rating::great ? Theme::positive() : rating == Rating::playable ? Theme::amber() : Theme::danger();
}

juce::String ratingWord(Rating rating)
{
    return rating == Rating::great ? de("Sehr gut") : rating == Rating::playable ? de("Spielbar") : de("Zu langsam");
}

juce::String ratingSentence(Rating rating)
{
    return rating == Rating::great ? de("Schneller, als man es spürt. Hier gibt es nichts mehr zu tun.")
         : rating == Rating::playable ? de("Damit lässt sich spielen – mit den Tipps unten geht es noch direkter.")
                                      : de("Das fühlt sich beim Spielen zäh an. Die Tipps unten helfen.");
}

void drawCheck(juce::Graphics& g, juce::Rectangle<float> area, juce::Colour colour, float thickness = 2.0f)
{
    juce::Path check;
    check.startNewSubPath(area.getX() + area.getWidth() * 0.18f, area.getY() + area.getHeight() * 0.54f);
    check.lineTo(area.getX() + area.getWidth() * 0.42f, area.getY() + area.getHeight() * 0.76f);
    check.lineTo(area.getX() + area.getWidth() * 0.84f, area.getY() + area.getHeight() * 0.27f);
    g.setColour(colour);
    g.strokePath(check, juce::PathStrokeType(thickness, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void drawCross(juce::Graphics& g, juce::Rectangle<float> area, juce::Colour colour, float thickness = 2.0f)
{
    const auto r = area.reduced(area.getWidth() * 0.26f);
    g.setColour(colour);
    g.drawLine(r.getX(), r.getY(), r.getRight(), r.getBottom(), thickness);
    g.drawLine(r.getRight(), r.getY(), r.getX(), r.getBottom(), thickness);
}

/** A small rounded label; returns its width. */
float drawPill(juce::Graphics& g, const juce::String& text, float x, float centreY, juce::Colour colour, bool strong = false)
{
    const auto font = Theme::font(11.5f, true);
    const auto width = juce::GlyphArrangement::getStringWidth(font, text) + 16.0f;
    const juce::Rectangle<float> pill(x, centreY - 10.0f, width, 20.0f);
    g.setColour(colour.withAlpha(strong ? 0.22f : 0.12f));
    AmberTheme::fillRounded(g, pill, 10.0f);
    g.setColour(colour.withAlpha(strong ? 0.55f : 0.3f));
    AmberTheme::strokeRounded(g, pill.reduced(0.5f), 9.5f, 1.0f);
    g.setColour(strong ? colour.brighter(0.25f) : colour.interpolatedWith(Theme::text(), 0.35f));
    g.setFont(font);
    g.drawText(text, pill, juce::Justification::centred, false);
    return width;
}

float pillWidth(const juce::String& text)
{
    return juce::GlyphArrangement::getStringWidth(Theme::font(11.5f, true), text) + 16.0f;
}

constexpr float gaugeScaleMs = 30.0f;
} // namespace

//==============================================================================
class SetupWizard::Button final : public juce::Button
{
public:
    enum class Style { primary, secondary, ghost };

    explicit Button(Style look) : juce::Button({}), style(look)
    {
        setWantsKeyboardFocus(false);
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
    }

    void paintButton(juce::Graphics& g, bool over, bool down) override
    {
        const auto bounds = getLocalBounds().toFloat().reduced(0.5f);
        const auto enabled = isEnabled();
        const auto radius = juce::jmin(9.0f, bounds.getHeight() * 0.5f);
        if (style == Style::primary)
        {
            auto fill = Theme::amber();
            if (! enabled) fill = Theme::control().brighter(0.08f);
            else if (down) fill = fill.darker(0.15f);
            else if (over) fill = Theme::amberBright();
            if (enabled)
            {
                // The warm light of the button on the surface below.
                g.setColour(Theme::amber().withAlpha(over ? 0.2f : 0.11f));
                AmberTheme::fillRounded(g, bounds.expanded(3.0f).translated(0.0f, 2.0f), radius + 3.0f);
            }
            g.setGradientFill(juce::ColourGradient(fill.brighter(0.14f), 0.0f, bounds.getY(), fill.darker(0.1f), 0.0f, bounds.getBottom(), false));
            AmberTheme::fillRounded(g, bounds.reduced(2.0f), radius);
            g.setColour(juce::Colours::white.withAlpha(enabled ? 0.3f : 0.06f));
            AmberTheme::strokeRounded(g, bounds.reduced(2.5f), radius, 1.0f);
            g.setColour(enabled ? Theme::onText() : Theme::faintText());
            g.setFont(Theme::font(15.5f, true));
        }
        else if (style == Style::secondary)
        {
            auto fill = Theme::control();
            if (down) fill = fill.darker(0.15f);
            else if (over && enabled) fill = fill.brighter(0.12f);
            g.setColour(fill.withMultipliedAlpha(enabled ? 1.0f : 0.5f));
            AmberTheme::fillRounded(g, bounds.reduced(2.0f), radius);
            g.setColour(juce::Colours::white.withAlpha(over && enabled ? 0.18f : 0.09f));
            AmberTheme::strokeRounded(g, bounds.reduced(2.5f), radius, 1.0f);
            g.setColour(enabled ? Theme::text() : Theme::faintText());
            g.setFont(Theme::font(14.5f));
        }
        else
        {
            g.setColour(! enabled ? Theme::faintText() : over ? Theme::text() : Theme::subduedText());
            g.setFont(Theme::font(14.0f));
        }
        g.drawFittedText(getButtonText(), getLocalBounds().reduced(8, 0), juce::Justification::centred, 1, 0.85f);
    }

private:
    Style style;
};

//==============================================================================
class SetupWizard::InterfaceList final : public juce::Component
{
public:
    static constexpr int rowHeight = 66;

    void setItems(const std::vector<setup::Interface>* items, int preferredIndex)
    {
        interfaces = items;
        preferred = preferredIndex;
        selectedIndex = preferredIndex;
        setSize(getWidth(), juce::jmax(rowHeight, static_cast<int>(items->size()) * rowHeight));
        repaint();
    }

    [[nodiscard]] int selected() const noexcept { return selectedIndex; }
    std::function<void()> onChange, onConfirm;

    void paint(juce::Graphics& g) override
    {
        if (interfaces == nullptr)
            return;
        for (int index = 0; index < static_cast<int>(interfaces->size()); ++index)
        {
            const auto& entry = (*interfaces)[static_cast<size_t>(index)];
            const auto row = juce::Rectangle<int>(0, index * rowHeight, getWidth(), rowHeight - 8).toFloat();
            const auto chosen = index == selectedIndex;
            Theme::drawInsetCard(g, row, 10.0f, chosen);
            if (index == hovered && ! chosen)
            {
                g.setColour(juce::Colours::white.withAlpha(0.035f));
                AmberTheme::fillRounded(g, row, 10.0f);
            }

            // Radio mark.
            const auto dot = juce::Rectangle<float>(18.0f, 18.0f).withCentre({ row.getX() + 27.0f, row.getCentreY() });
            g.setColour(chosen ? Theme::amber() : Theme::faintText());
            g.drawEllipse(dot, 1.6f);
            if (chosen)
                g.fillEllipse(dot.reduced(4.5f));

            // Right: what speaks for or against this entry.
            auto right = row.getRight() - 16.0f;
            const auto tag = [&](const juce::String& text, juce::Colour colour)
            {
                right -= pillWidth(text);
                drawPill(g, text, right, row.getCentreY(), colour, true);
                right -= 8.0f;
            };
            if (entry.bluetooth) tag(de("Bluetooth · zu langsam"), Theme::danger());
            else if (! entry.hasInput) tag(de("Kein Eingang"), Theme::amber());
            if (index == preferred && ! entry.bluetooth) tag(de("Empfohlen"), Theme::positive());

            // Name and the drivers that can open it.
            const auto textLeft = row.getX() + 50.0f;
            g.setColour(chosen ? Theme::text() : Theme::text().withAlpha(0.86f));
            g.setFont(Theme::font(16.0f, true));
            g.drawText(entry.name, juce::Rectangle<float>(textLeft, row.getY() + 8.0f, right - textLeft, 22.0f), juce::Justification::centredLeft, true);
            auto x = textLeft;
            const auto y = row.getY() + 42.0f;
            juce::StringArray kinds;
            bool wrapper = false, wasapi = false;
            for (const auto& candidate : entry.candidates)
            {
                if (candidate.generic) wrapper = true;
                else if (candidate.type.startsWith("Windows Audio")) wasapi = true;
                else kinds.addIfNotAlreadyThere(candidate.type);
            }
            if (entry.ownAsio)
                x += drawPill(g, "ASIO-Treiber", x, y, Theme::amber()) + 6.0f;
            for (const auto& kind : kinds)
                if (kind != "ASIO")
                    x += drawPill(g, kind, x, y, Theme::subduedText()) + 6.0f;
            if (wrapper) x += drawPill(g, "ASIO4ALL", x, y, Theme::subduedText()) + 6.0f;
            if (wasapi) drawPill(g, "WASAPI", x, y, Theme::subduedText());
        }
    }

    void mouseMove(const juce::MouseEvent& event) override { setHovered(event.y / rowHeight); }
    void mouseExit(const juce::MouseEvent&) override { setHovered(-1); }
    void mouseDown(const juce::MouseEvent& event) override
    {
        const auto index = event.y / rowHeight;
        if (interfaces != nullptr && juce::isPositiveAndBelow(index, static_cast<int>(interfaces->size())) && index != selectedIndex)
        {
            selectedIndex = index;
            repaint();
            if (onChange) onChange();
        }
    }
    void mouseDoubleClick(const juce::MouseEvent&) override { if (onConfirm) onConfirm(); }

private:
    void setHovered(int index)
    {
        if (index != hovered)
        {
            hovered = index;
            repaint();
        }
    }

    const std::vector<setup::Interface>* interfaces = nullptr;
    int preferred = -1, selectedIndex = -1, hovered = -1;
};

//==============================================================================
SetupWizard::SetupWizard(AudioEngine& audio, const juce::String& amp) : engine(audio), ampName(amp), tuner(audio)
{
    setOpaque(true);
    setWantsKeyboardFocus(true);
    // Silent until the level step: cables get moved, and the first sound should not be a surprise.
    engine.setProbeMode(setup::Probe::Mode::mute);

    primary = std::make_unique<Button>(Button::Style::primary);
    secondary = std::make_unique<Button>(Button::Style::secondary);
    back = std::make_unique<Button>(Button::Style::ghost);
    skip = std::make_unique<Button>(Button::Style::ghost);
    rescan = std::make_unique<Button>(Button::Style::secondary);
    loopPanel = std::make_unique<Button>(Button::Style::secondary);
    for (auto* button : { primary.get(), secondary.get(), back.get(), skip.get(), rescan.get() })
        addAndMakeVisible(*button);
    addChildComponent(*loopPanel);
    driverChoice = std::make_unique<Button>(Button::Style::secondary);
    addChildComponent(*driverChoice);
    driverChoice->setButtonText(de("Ändern"));
    driverChoice->onClick = [this] { showDriverMenu(); };
    loopPanel->setButtonText(de("Treiber-Panel"));
    loopPanel->onClick = [this]
    {
        if (auto* current = engine.deviceManager().getCurrentAudioDevice())
            current->showControlPanel();
    };
    for (auto& button : tipButtons)
    {
        button = std::make_unique<Button>(Button::Style::secondary);
        addChildComponent(*button);
    }
    back->setButtonText(de("Zurück"));
    skip->setButtonText(de("Einrichtung überspringen"));
    rescan->setButtonText(de("Neu suchen"));
    primary->onClick = [this] { primaryPressed(); };
    secondary->onClick = [this] { secondaryPressed(); };
    skip->onClick = [this] { finish(false); };
    rescan->onClick = [this] { refreshInterfaces(); };
    back->onClick = [this]
    {
        if (step != Step::interface)
            goBackTo(static_cast<Step>(static_cast<int>(step) - 1));
    };

    list = std::make_unique<InterfaceList>();
    list->onChange = [this] { updateButtons(); };
    list->onConfirm = [this] { primaryPressed(); };
    listView.setViewedComponent(list.get(), false);
    listView.setScrollBarsShown(true, false);
    addAndMakeVisible(listView);

    refreshInterfaces();
    updateButtons();
    lastTick = juce::Time::getMillisecondCounter();
    frames = std::make_unique<juce::VBlankAttachment>(this, [this] { tick(); });
}

SetupWizard::~SetupWizard()
{
    frames.reset();
    if (tuner.isRunning())
        tuner.cancel();
    engine.setProbeMode(setup::Probe::Mode::off);
}

bool SetupWizard::isBusy() const
{
    const auto needleMoving = step == Step::latency && tuned && outcome.chosen >= 0 && std::abs(static_cast<float>(latencyNow()) - shownMs) > 0.05f;
    return tuning || needleMoving || loopState == LoopState::running || loopState == LoopState::checking || leavingAlpha > 0.0f;
}

const setup::Interface* SetupWizard::selectedInterface() const
{
    const auto index = list->selected();
    return juce::isPositiveAndBelow(index, static_cast<int>(interfaces.size())) ? &interfaces[static_cast<size_t>(index)] : nullptr;
}

setup::KnownInterface SetupWizard::knownInterface() const
{
    if (const auto* chosen = selectedInterface())
    {
        if (setup::knownInterface(chosen->name) != setup::KnownInterface::generic)
            return setup::knownInterface(chosen->name);
        for (const auto& candidate : chosen->candidates)
            for (const auto& name : { candidate.output, candidate.input })
                if (setup::knownInterface(name) != setup::KnownInterface::generic)
                    return setup::knownInterface(name);
    }
    if (auto* device = engine.deviceManager().getCurrentAudioDevice())
        return setup::knownInterface(device->getName());
    return setup::KnownInterface::generic;
}

double SetupWizard::latencyNow() const { return engine.estimatedLatencyMilliseconds(); }

juce::String SetupWizard::driverSummary() const
{
    auto* device = engine.deviceManager().getCurrentAudioDevice();
    if (device == nullptr || ! device->isOpen())
        return de("Kein Gerät geöffnet");
    const auto kilohertz = device->getCurrentSampleRate() / 1000.0;
    auto driver = setup::driverLabel(device->getTypeName());
    if (setup::isGenericAsio(device->getName()))
        driver = device->getName();
    return driver + de(" · ") + juce::String(device->getCurrentBufferSizeSamples()) + " Samples" + de(" · ")
         + number(kilohertz, std::abs(kilohertz - std::round(kilohertz)) < 0.01 ? 0 : 1) + " kHz";
}

void SetupWizard::refreshInterfaces()
{
    interfaces = setup::groupInterfaces(setup::listDrivers(engine.deviceManager()));
    preferred = setup::preferredIndex(interfaces);
    list->setItems(&interfaces, preferred);
    layoutStep();
    updateButtons();
    repaint();
}

//==============================================================================
juce::String SetupWizard::title() const
{
    switch (step)
    {
        case Step::interface: return de("Willkommen bei JamFoundry");
        case Step::latency:   return tuning ? de("Wir suchen die schnellste Einstellung")
                                   : outcome.chosen >= 0 ? de("Deine Latenz") : de("Das hat noch nicht geklappt");
        case Step::loopback:  return de("Jetzt messen wir genau");
        case Step::level:     return de("Gitarre einpegeln");
        case Step::done:      return de("Alles bereit");
    }
    return {};
}

juce::String SetupWizard::subtitle() const
{
    switch (step)
    {
        case Step::interface:
            return de("In zwei Minuten spielbereit. Wähle dein Audio-Interface – Treiber, Puffer und Pegel stellen wir gemeinsam ein.");
        case Step::latency:
            if (tuning)
                return ampName + de(" läuft stumm mit. So gilt das Ergebnis fürs echte Spielen, nicht für eine leere App.");
            if (outcome.chosen < 0)
                return de("Kein Treiber dieses Interfaces ließ sich öffnen. Meist hält ein anderes Programm das Gerät fest.");
            return de("Die Zeit vom Anschlag bis zum Ton – gemessen mit ") + ampName + ".";
        case Step::loopback:
            if (knownInterface() == setup::KnownInterface::irigHdX && loopState == LoopState::idle)
                return de("iRig HD X erkannt. So stellst du es ein, damit ein Kabel vom Amp Out in den Eingang die echte Latenz zeigt.");
            return de("Treiber geben ihre Latenz oft zu optimistisch an. Ein Kabel vom Ausgang in den Eingang zeigt den echten Wert.");
        case Step::level:
            return de("Gitarre einstecken, Volume-Regler an der Gitarre voll auf – und ein paar Mal kräftig anschlagen.");
        case Step::done:
            return de("Dein Rig ist eingestellt. Den Assistenten findest du jederzeit in den Audio-Einstellungen wieder.");
    }
    return {};
}

void SetupWizard::updateButtons()
{
    const auto set = [](Button& button, const juce::String& text, bool visible, bool enabled = true)
    {
        button.setButtonText(text);
        button.setVisible(visible);
        button.setEnabled(enabled);
    };
    back->setVisible(step != Step::interface);
    back->setButtonText(tuning ? de("Abbrechen") : de("Zurück"));
    skip->setVisible(step != Step::done);
    rescan->setVisible(step == Step::interface);
    driverChoice->setVisible(step == Step::latency && ! tuning && tuned && outcome.chosen >= 0 && ! wrapperPanelShown
                             && selectableTrials().size() > 1);
    loopPanel->setVisible(step == Step::loopback && (loopState == LoopState::idle || loopState == LoopState::failed) && wrapperInDoubt());
    listView.setVisible(step == Step::interface);
    switch (step)
    {
        case Step::interface:
            set(*primary, de("Latenz messen"), true, selectedInterface() != nullptr);
            set(*secondary, {}, false);
            break;
        case Step::latency:
            if (tuning)
            {
                set(*primary, de("Messung läuft …"), true, false);
                set(*secondary, {}, false);
            }
            else if (outcome.chosen >= 0 && ! wrapperPanelShown)
            {
                set(*primary, de("Weiter"), true);
                set(*secondary, de("Erneut messen"), true);
            }
            else
            {
                set(*primary, de("Erneut messen"), true);
                set(*secondary, {}, false);
            }
            break;
        case Step::loopback:
            switch (loopState)
            {
                case LoopState::idle:
                    set(*primary, de("Messung starten"), true);
                    set(*secondary, de("Ohne Kabel weiter"), true);
                    break;
                case LoopState::running:
                case LoopState::checking:
                    set(*primary, de("Messung läuft …"), true, false);
                    set(*secondary, {}, false);
                    break;
                case LoopState::success:
                    set(*primary, de("Weiter"), true);
                    set(*secondary, de("Erneut messen"), true);
                    break;
                case LoopState::failed:
                    set(*primary, de("Erneut messen"), true);
                    set(*secondary, de("Ohne Kabel weiter"), true);
                    break;
                case LoopState::cableStillIn:
                    set(*primary, de("Kabel ist ab – weiter"), true);
                    set(*secondary, {}, false);
                    break;
            }
            break;
        case Step::level:
            set(*primary, level == Level::good || levelSeenGood ? de("Weiter") : de("Trotzdem weiter"), true);
            set(*secondary, {}, false);
            break;
        case Step::done:
            set(*primary, de("Los geht's"), true);
            set(*secondary, {}, false);
            break;
    }
    const auto showTips = step == Step::latency && ! tuning && tuned;
    for (size_t index = 0; index < tipButtons.size(); ++index)
    {
        const auto visible = showTips && index < tips.size() && tips[index].run != nullptr;
        tipButtons[index]->setVisible(visible);
        if (visible)
        {
            tipButtons[index]->setButtonText(tips[index].action);
            tipButtons[index]->onClick = tips[index].run;
        }
    }
    layoutStep();
}

void SetupWizard::goTo(Step next)
{
    if (next == step)
        return;
    // The step that leaves fades out over the new one.
    leaving = createComponentSnapshot(scaled(heading.getUnion(card).getUnion(footer).expanded(8)), true, 1.0f);
    leavingAlpha = 1.0f;
    direction = static_cast<int>(next) > static_cast<int>(step) ? 1 : -1;
    step = next;

    // Audible from the level step on, with a slow fade-in.
    engine.setProbeMode(step == Step::level || step == Step::done ? setup::Probe::Mode::off : setup::Probe::Mode::mute);
    if (step == Step::loopback && loopState != LoopState::success)
        loopState = LoopState::idle;
    if (step == Step::level)
    {
        heldDb = { -100.0f, -100.0f };
        heldAge = { 0.0f, 0.0f };
        meterDb = -100.0f;
        juce::ignoreUnused(engine.takeInputPeak(0), engine.takeInputPeak(1));
    }
    updateButtons();
    repaint();
}

void SetupWizard::goBackTo(Step earlier)
{
    if (static_cast<int>(earlier) >= static_cast<int>(step))
        return;
    if (tuning)
    {
        tuner.cancel();
        tuning = false;
    }
    restoreWinner();
    goTo(earlier);
}

int SetupWizard::finishedStepAt(juce::Point<int> position) const
{
    const auto point = (position.toFloat() / scale).toInt();
    if (! stepper.contains(point) || stepper.getWidth() <= 0)
        return -1;
    const auto index = (point.x - stepper.getX()) * 5 / stepper.getWidth();
    return index < static_cast<int>(step) ? index : -1;
}

void SetupWizard::mouseUp(const juce::MouseEvent& event)
{
    // A finished step in the bar at the top leads back to it.
    if (const auto index = finishedStepAt(event.getPosition()); index >= 0 && ! event.mouseWasDraggedSinceMouseDown())
        goBackTo(static_cast<Step>(index));
}

void SetupWizard::mouseMove(const juce::MouseEvent& event)
{
    setMouseCursor(finishedStepAt(event.getPosition()) >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
}

void SetupWizard::primaryPressed()
{
    if (! primary->isEnabled() || ! primary->isVisible())
        return;
    switch (step)
    {
        case Step::interface:
            goTo(Step::latency);
            startTuning();
            break;
        case Step::latency:
            if (tuned && outcome.chosen >= 0 && ! wrapperPanelShown) goTo(Step::loopback);
            else startTuning();
            break;
        case Step::loopback:
            // Before the rig becomes audible: make sure the cable is out, or it would howl.
            startLoopback(loopState == LoopState::success || loopState == LoopState::cableStillIn);
            break;
        case Step::level:
            goTo(Step::done);
            break;
        case Step::done:
            finish(true);
            break;
    }
}

void SetupWizard::secondaryPressed()
{
    if (! secondary->isEnabled() || ! secondary->isVisible())
        return;
    if (step == Step::latency)
        startTuning();
    else if (step == Step::loopback)
        startLoopback(loopState != LoopState::success);
}

void SetupWizard::finish(bool completed)
{
    if (tuner.isRunning())
        tuner.cancel();
    tuning = false;
    restoreWinner();
    engine.setProbeMode(setup::Probe::Mode::off);
    engine.saveDeviceState();
    if (onFinished)
        onFinished(completed);
}

bool SetupWizard::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::returnKey)
        primaryPressed();
    else if (key == juce::KeyPress::escapeKey && back->isVisible())
        back->triggerClick();
    // Every key stays here: the app's shortcuts are off while the assistant is open.
    return true;
}

//==============================================================================
void SetupWizard::startTuning()
{
    const auto* target = selectedInterface();
    if (target == nullptr)
        return;
    tuning = true;
    tuned = false;
    wrapperPanelShown = false;
    tips.clear();
    progress = {};
    outcome = {};
    shownMs = 0.0f;
    loopState = LoopState::idle;
    measuredMs = -1.0;
    tuner.start(*target, otherInterfaceNames(),
                [this](const setup::DeviceTuner::Progress& update) { progress = update; repaint(scaled(card)); },
                [this](const setup::DeviceTuner::Outcome& result) { tuningDone(result); });
    updateButtons();
    repaint();
}

void SetupWizard::tuningDone(const setup::DeviceTuner::Outcome& result)
{
    outcome = result;
    tuning = false;
    tuned = true;
    engine.setProbeMode(setup::Probe::Mode::mute);
    if (outcome.applied)
        engine.saveDeviceState();
    buildTips();
    updateButtons();
    repaint();
}

void SetupWizard::buildTips()
{
    tips.clear();
    const auto* target = selectedInterface();
    if (target == nullptr)
        return;
    // The wrapper was left out because its own panel points at other hardware.
    for (const auto& trial : outcome.trials)
        if (trial.misrouted)
        {
            const auto wrapper = trial.candidate;
            tips.push_back({ wrapper.output + de(" steht auf einem anderen Gerät und wurde übersprungen. Im Treiber-Panel nur „")
                                 + target->name + de("“ einschalten, alles andere aus – dann messen wir von selbst neu."),
                             de("Treiber-Panel"), [this, wrapper] { showWrapperPanel(wrapper); } });
            break;
        }
    if (outcome.chosen < 0)
    {
        tips.push_back({ de("Andere Audio-Programme schließen (DAW, Browser-Tabs mit Ton, Videokonferenz) und erneut messen."), {}, {} });
        tips.push_back({ de("Interface aus- und wieder einstecken, am besten direkt am Rechner statt an einem USB-Hub."), {}, {} });
        return;
    }
    // Judged by the winner: after the wrapper's panel was opened, something else is open.
    if (setup::rate(outcome.trials[static_cast<size_t>(outcome.chosen)].latencyMs) == Rating::great)
        return;

    const auto open = [](const juce::String& url) { return [url] { juce::URL(url).launchInDefaultBrowser(); }; };
    bool wrapperInstalled = false;
    for (const auto& candidate : target->candidates)
        wrapperInstalled = wrapperInstalled || candidate.generic;
    auto* device = engine.deviceManager().getCurrentAudioDevice();

    if (target->bluetooth)
        tips.push_back({ de("Bluetooth-Kopfhörer brauchen über 100 ms. Kopfhörer oder Boxen mit Kabel am Interface anschließen."), {}, {} });
    if (! target->ownAsio && ! target->bluetooth)
    {
        if (target->vendor.found())
            tips.push_back(target->vendor.driver.isNotEmpty()
                ? Tip { de("Den „") + target->vendor.driver + de("“ von ") + target->vendor.vendor
                            + de(" installieren – kostenlos im IK-Konto, sobald das Gerät registriert ist. Danach „Erneut messen“."),
                        target->vendor.driver, open(target->vendor.url) }
                : Tip { de("Den Original-ASIO-Treiber von ") + target->vendor.vendor + de(" installieren – das bringt meist am meisten. Danach „Erneut messen“."),
                        de("Treiber von ") + target->vendor.vendor, open(target->vendor.url) });
        else
            tips.push_back({ de("Hat dein Interface einen eigenen ASIO-Treiber? Von der Support-Seite des Herstellers installieren, dann „Erneut messen“."), {}, {} });
        if (! wrapperInstalled && engine.deviceManager().getCurrentAudioDeviceType() != "ASIO")
            tips.push_back({ de("Kein Treiber vom Hersteller? ASIO4ALL ist ein kostenloser Universal-Treiber – installieren und erneut messen."),
                             "asio4all.org", open("https://asio4all.org/") });
    }
    if (device != nullptr && device->hasControlPanel() && device->getCurrentBufferSizeSamples() > 64)
        tips.push_back({ de("Im Treiber-Panel eine kleinere Puffergröße einstellen (64 oder 128 Samples), dann erneut messen."),
                         de("Treiber-Panel"), [this]
                         {
                             if (auto* current = engine.deviceManager().getCurrentAudioDevice())
                                 current->showControlPanel();
                         } });
    if (tips.size() < tipButtons.size())
        tips.push_back({ de("Andere Audio-Programme schließen und den Laptop ans Netzteil hängen – im Akkubetrieb bremst Windows."), {}, {} });
    if (tips.size() > tipButtons.size())
        tips.resize(tipButtons.size());
}

juce::String SetupWizard::trialName(const setup::Trial& trial) const
{
    auto name = trial.candidate.generic ? trial.candidate.output : setup::driverLabel(trial.candidate.type);
    if (trial.bufferSize > 0)
        name << de(" · ") << trial.bufferSize << " Samples";
    return name;
}

std::vector<int> SetupWizard::selectableTrials() const
{
    // Everything that ran without dropouts, and the current choice whatever it is.
    std::vector<int> indices;
    for (int index = 0; index < static_cast<int>(outcome.trials.size()); ++index)
        if (outcome.trials[static_cast<size_t>(index)].stable() || index == outcome.chosen)
            indices.push_back(index);
    return indices;
}

void SetupWizard::showDriverMenu()
{
    juce::PopupMenu menu;
    menu.addSectionHeader(de("Treiber und Puffer"));
    for (const auto index : selectableTrials())
    {
        const auto& trial = outcome.trials[static_cast<size_t>(index)];
        menu.addItem(index + 1, trialName(trial) + de("  –  ") + number(trial.latencyMs) + " ms", true, index == outcome.chosen);
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(driverChoice.get()),
                       [self = juce::Component::SafePointer<SetupWizard>(this)](int choice)
                       {
                           if (self != nullptr && choice > 0)
                               self->chooseTrial(choice - 1);
                       });
}

void SetupWizard::chooseTrial(int index)
{
    if (tuning || ! tuned || index == outcome.chosen || ! juce::isPositiveAndBelow(index, static_cast<int>(outcome.trials.size())))
        return;
    const auto error = tuner.apply(outcome.trials[static_cast<size_t>(index)]);
    if (error.isNotEmpty())
    {
        // The earlier choice stays open.
        if (outcome.chosen >= 0)
            juce::ignoreUnused(tuner.apply(outcome.trials[static_cast<size_t>(outcome.chosen)]));
        return;
    }
    outcome.chosen = index;
    // The cable measurement belonged to the other driver.
    loopState = LoopState::idle;
    measuredMs = -1.0;
    engine.setProbeMode(setup::Probe::Mode::mute);
    engine.saveDeviceState();
    buildTips();
    updateButtons();
    repaint();
}

juce::StringArray SetupWizard::otherInterfaceNames() const
{
    juce::StringArray names;
    const auto* chosen = selectedInterface();
    for (const auto& entry : interfaces)
        if (&entry != chosen)
            names.add(entry.name);
    return names;
}

void SetupWizard::showWrapperPanel(const setup::Candidate& wrapper)
{
    if (tuning)
        return;
    // The panel belongs to the open driver: the wrapper replaces the winner until the next search.
    if (! tuner.showControlPanel(wrapper))
        return;
    engine.setProbeMode(setup::Probe::Mode::mute);
    wrapperPanelShown = true;
    wrapperShown = wrapper;
    wrapperCheckIn = 1.0f;
    updateButtons();
    repaint();
}

void SetupWizard::restoreWinner()
{
    if (! wrapperPanelShown)
        return;
    wrapperPanelShown = false;
    if (tuned && outcome.chosen >= 0)
        juce::ignoreUnused(tuner.apply(outcome.trials[static_cast<size_t>(outcome.chosen)]));
}

bool SetupWizard::wrapperInDoubt() const
{
    // A wrapper plays through whatever is switched on in its own panel; its
    // channel names are a hint at best, so the panel is always within reach.
    auto* device = engine.deviceManager().getCurrentAudioDevice();
    return device != nullptr && device->hasControlPanel() && setup::isGenericAsio(device->getName());
}

void SetupWizard::startLoopback(bool quickCheck)
{
    auto* device = engine.deviceManager().getCurrentAudioDevice();
    if (device == nullptr || ! device->isOpen())
    {
        // Nothing to measure and nothing that could feed back.
        if (quickCheck) goTo(Step::level);
        else loopState = LoopState::failed;
        updateButtons();
        return;
    }
    loopState = quickCheck ? LoopState::checking : LoopState::running;
    loopStarted = juce::Time::getMillisecondCounter();
    // The check is one quiet tick; the measurement three clear ones.
    engine.startLoopback(quickCheck ? 1 : 3, quickCheck ? 0.05f : 0.25f);
    updateButtons();
    repaint();
}

void SetupWizard::loopbackDone()
{
    const auto finished = engine.loopbackFinished();
    const auto result = finished ? engine.loopbackResult() : setup::LoopbackResult {};
    {
        auto* open = engine.deviceManager().getCurrentAudioDevice();
        engine.diagnosticLog().log(Logger::Level::info, juce::String("[Setup] loopback ") + (loopState == LoopState::checking ? "check" : "measurement")
                                   + (finished ? "" : " timed out") + ": " + (result.detected ? "detected" : "not detected")
                                   + ", delay " + juce::String(result.delaySamples) + " samples, confidence " + juce::String(result.confidence, 2)
                                   + ", idle " + juce::String(result.idleDb, 1) + " dB, input peaks " + juce::String(engine.loopbackPeakDb(0), 1) + " / "
                                   + juce::String(engine.loopbackPeakDb(1), 1) + " dBFS, device "
                                   + (open != nullptr ? open->getTypeName() + " \"" + open->getName() + "\", outputs "
                                                            + juce::String(open->getActiveOutputChannels().countNumberOfSetBits()) + ", inputs "
                                                            + juce::String(open->getActiveInputChannels().countNumberOfSetBits())
                                                      : juce::String("none")));
    }
    if (loopState == LoopState::checking)
    {
        if (result.detected)
        {
            loopState = LoopState::cableStillIn;
            updateButtons();
        }
        else
        {
            loopState = measuredMs >= 0.0 ? LoopState::success : LoopState::idle;
            goTo(Step::level);
        }
        repaint();
        return;
    }
    // A howl does not stop the measurement; it only tells how far to trust it.
    loopDisturbed = finished && result.disturbed();
    auto* device = engine.deviceManager().getCurrentAudioDevice();
    if (result.detected && device != nullptr && device->getCurrentSampleRate() > 0.0)
    {
        const auto rate = device->getCurrentSampleRate();
        reportedMs = 1000.0 * (engine.reportedRoundTripSamples() + engine.rigLatencySamples()) / rate;
        engine.storeMeasuredRoundTrip(result.delaySamples);
        measuredMs = latencyNow();
        loopState = LoopState::success;
    }
    else
        loopState = LoopState::failed;
    updateButtons();
    repaint();
}

void SetupWizard::updateLevel(float seconds)
{
    for (int channel = 0; channel < 2; ++channel)
    {
        const auto index = static_cast<size_t>(channel);
        const auto db = juce::Decibels::gainToDecibels(engine.takeInputPeak(channel), -100.0f);
        heldAge[index] += seconds;
        // The loudest stroke counts and stays for three seconds.
        if (db >= heldDb[index] || heldAge[index] > 3.0f)
        {
            if (db >= heldDb[index])
                heldAge[index] = 0.0f;
            heldDb[index] = heldAge[index] > 3.0f ? juce::jmax(db, heldDb[index] - 40.0f * seconds) : db;
        }
        if (channel == engine.liveInputChannel())
            meterDb = db > meterDb ? db : juce::jmax(db, meterDb - 45.0f * seconds);
    }
    // The guitar is where the signal is: follow it to the second input.
    const auto current = engine.liveInputChannel();
    const auto other = 1 - current;
    if (heldDb[static_cast<size_t>(other)] > -45.0f && heldDb[static_cast<size_t>(other)] > heldDb[static_cast<size_t>(current)] + 15.0f)
    {
        engine.setLiveInputChannel(other);
        meterDb = -100.0f;
    }
    const auto judged = setup::judgeLevel(heldDb[static_cast<size_t>(engine.liveInputChannel())]);
    if (judged == Level::good)
        levelSeenGood = true;
    else if (judged == Level::hot || judged == Level::clipping)
        levelSeenGood = false;
    if (judged != level)
    {
        level = judged;
        updateButtons();
    }
}

void SetupWizard::tick()
{
    const auto now = juce::Time::getMillisecondCounter();
    const auto seconds = juce::jlimit(0.0f, 0.1f, static_cast<float>(now - lastTick) / 1000.0f);
    lastTick = now;
    time += seconds;

    if (leavingAlpha > 0.0f)
    {
        leavingAlpha = juce::jmax(0.0f, leavingAlpha - seconds / 0.26f);
        if (leavingAlpha <= 0.0f)
            leaving = {};
        repaint();
    }
    if (step == Step::latency && tuned && outcome.chosen >= 0)
    {
        const auto target = static_cast<float>(latencyNow());
        shownMs += (target - shownMs) * juce::jmin(1.0f, seconds * 5.0f);
        if (std::abs(target - shownMs) < 0.02f)
            shownMs = target;
    }
    // The wrapper's panel is open: once it drives the chosen interface, measure again.
    if (wrapperPanelShown && ! tuning && step == Step::latency && (wrapperCheckIn -= seconds) <= 0.0f)
    {
        wrapperCheckIn = 0.5f;
        auto* device = engine.deviceManager().getCurrentAudioDevice();
        const auto* target = selectedInterface();
        if (device != nullptr && device->isOpen() && target != nullptr && device->getName() == wrapperShown.output
            && tuner.routingOfOpenDevice(*target, otherInterfaceNames()) == setup::WrapperRouting::target)
            startTuning();
    }
    if ((loopState == LoopState::running || loopState == LoopState::checking)
        && (engine.loopbackFinished() || now - loopStarted > 3000))
        loopbackDone();
    if (step == Step::level)
        updateLevel(seconds);

    // The moving parts only; while drivers are being timed, at half the rate.
    static int frame = 0;
    if (tuning && (++frame & 1) != 0)
        return;
    repaint(scaled(card));
    repaint(scaled(heading.withWidth(70)));
}

//==============================================================================
void SetupWizard::resized()
{
    // Big windows enlarge the assistant (up to 140 %), like the rig behind it.
    scale = juce::jlimit(1.0f, 1.4f, juce::jmin(static_cast<float>(getWidth()) / 1500.0f, static_cast<float>(getHeight()) / 900.0f));
    const auto transform = juce::AffineTransform::scale(scale);
    for (auto* child : getChildren())
        child->setTransform(transform);
    const auto bounds = (getLocalBounds().toFloat() / scale).toNearestInt();
    const auto width = juce::jmin(820, bounds.getWidth() - 96);
    const auto column = bounds.withSizeKeepingCentre(width, bounds.getHeight());
    skip->setBounds(bounds.getRight() - 236, 20, 216, 30);
    stepper = column.withY(30).withHeight(58);

    constexpr int headingHeight = 78, cardHeight = 404, footerHeight = 50, gap = 18;
    const auto contentHeight = headingHeight + gap + cardHeight + gap + footerHeight;
    const auto top = juce::jmax(stepper.getBottom() + 22, stepper.getBottom() + (bounds.getHeight() - stepper.getBottom() - contentHeight) * 2 / 5);
    heading = column.withY(top).withHeight(headingHeight);
    card = column.withY(heading.getBottom() + gap).withHeight(cardHeight);
    footer = column.withY(card.getBottom() + gap).withHeight(footerHeight);

    auto row = footer;
    primary->setBounds(row.removeFromRight(216));
    row.removeFromRight(10);
    secondary->setBounds(row.removeFromRight(190).reduced(0, 3));
    back->setBounds(row.removeFromLeft(110).reduced(0, 6));
    layoutStep();
}

void SetupWizard::layoutStep()
{
    if (card.isEmpty())
        return;
    // Interface: the list between the caption and the rescan row.
    auto inner = card.reduced(20, 0).withTrimmedTop(48).withTrimmedBottom(58);
    listView.setBounds(inner);
    list->setSize(listView.getMaximumVisibleWidth(), juce::jmax(InterfaceList::rowHeight, static_cast<int>(interfaces.size()) * InterfaceList::rowHeight));
    rescan->setBounds(card.getRight() - 20 - 124, card.getBottom() - 46, 124, 32);

    // Latency: a button at the right end of each tip.
    const auto right = card.reduced(26, 24).withTrimmedLeft(292);
    for (size_t index = 0; index < tipButtons.size(); ++index)
    {
        const auto tipRow = juce::Rectangle<int>(right.getX(), right.getY() + 180 + static_cast<int>(index) * 58, right.getWidth(), 50);
        tipButtons[index]->setBounds(tipRow.withTrimmedLeft(tipRow.getWidth() - 148).reduced(0, 9));
    }
    // Latency: another driver, at the right end of the "Treiber" row.
    driverChoice->setBounds(card.getRight() - 26 - 84, card.getY() + 24 + 71, 84, 27);
    // Loopback: a wrapper driver's panel, in the card's top right corner.
    loopPanel->setBounds(card.getRight() - 26 - 148, card.getY() + 22, 148, 32);
}

void SetupWizard::paint(juce::Graphics& g)
{
    Theme::fillBackdrop(g, getLocalBounds());
    g.addTransform(juce::AffineTransform::scale(scale));
    const auto bounds = (getLocalBounds().toFloat() / scale).getSmallestIntegerContainer();
    // The glow of the forge behind the card.
    {
        const auto centre = juce::Point<float>(static_cast<float>(bounds.getCentreX()), static_cast<float>(card.getY()) - 60.0f);
        juce::ColourGradient glow(juce::Colour(0xffe9a84c).withAlpha(0.075f), centre.x, centre.y,
                                  juce::Colour(0x00e9a84c), centre.x, centre.y + static_cast<float>(bounds.getWidth()) * 0.5f, true);
        g.setGradientFill(glow);
        g.fillRect(bounds);
    }
    paintStepper(g, stepper);

    // Heading: the logo, alive, and what this step is about.
    auto head = heading;
    const auto mark = head.removeFromLeft(58).toFloat().withSizeKeepingCentre(52.0f, 60.0f);
    BrandLogo::Pose pose;
    pose.bars = BrandLogo::livelyBars(time, 0.8f);
    BrandLogo::drawMark(g, mark, pose);
    head.removeFromLeft(14);
    g.setColour(Theme::text());
    g.setFont(Theme::font(29.0f, true));
    g.drawText(title(), head.removeFromTop(38), juce::Justification::centredLeft, true);
    g.setColour(Theme::subduedText());
    g.setFont(Theme::font(15.0f));
    g.drawFittedText(subtitle(), head.withTrimmedTop(2), juce::Justification::topLeft, 2, 1.0f);

    const auto surface = card.toFloat();
    Theme::drawCard(g, surface, 14.0f);
    switch (step)
    {
        case Step::interface: paintInterfaceStep(g, surface); break;
        case Step::latency:   paintLatencyStep(g, surface); break;
        case Step::loopback:  paintLoopbackStep(g, surface); break;
        case Step::level:     paintLevelStep(g, surface); break;
        case Step::done:      paintDoneStep(g, surface); break;
    }
}

void SetupWizard::paintOverChildren(juce::Graphics& g)
{
    if (leavingAlpha <= 0.0f || ! leaving.isValid())
        return;
    // The old step slides away and fades; the new one is already underneath.
    const auto area = scaled(heading.getUnion(card).getUnion(footer).expanded(8));
    const auto eased = leavingAlpha * leavingAlpha;
    g.setColour(Theme::background().withAlpha(juce::jmin(1.0f, eased * 1.25f)));
    g.fillRect(area);
    g.setOpacity(eased);
    g.drawImageAt(leaving, area.getX() - juce::roundToInt(static_cast<float>(direction) * 36.0f * scale * (1.0f - eased)), area.getY());
}

void SetupWizard::paintStepper(juce::Graphics& g, juce::Rectangle<int> area) const
{
    const juce::String labels[] = { "Interface", "Latenz", "Genau messen", "Pegel", "Fertig" };
    constexpr int count = 5;
    const auto current = static_cast<int>(step);
    const auto cell = static_cast<float>(area.getWidth()) / count;
    const auto y = static_cast<float>(area.getY()) + 15.0f;
    for (int index = 0; index < count; ++index)
    {
        const auto x = static_cast<float>(area.getX()) + cell * (static_cast<float>(index) + 0.5f);
        if (index + 1 < count)
        {
            // The line to the next step fills once this one is done.
            const juce::Rectangle<float> line(x + 20.0f, y - 1.0f, cell - 40.0f, 2.0f);
            g.setColour(juce::Colours::white.withAlpha(0.08f));
            AmberTheme::fillRounded(g, line, 1.0f);
            if (index < current)
            {
                g.setColour(Theme::amber().withAlpha(0.8f));
                AmberTheme::fillRounded(g, line, 1.0f);
            }
        }
        const auto dot = juce::Rectangle<float>(28.0f, 28.0f).withCentre({ x, y });
        if (index < current)
        {
            g.setColour(Theme::amber());
            g.fillEllipse(dot);
            drawCheck(g, dot.reduced(5.0f), Theme::onText(), 2.2f);
        }
        else if (index == current)
        {
            g.setColour(Theme::amber().withAlpha(0.14f));
            g.fillEllipse(dot.expanded(5.0f));
            g.setColour(Theme::surface());
            g.fillEllipse(dot);
            g.setColour(Theme::amber());
            g.drawEllipse(dot.reduced(0.8f), 1.8f);
            g.setFont(Theme::font(13.5f, true));
            g.drawText(juce::String(index + 1), dot, juce::Justification::centred, false);
        }
        else
        {
            g.setColour(Theme::surface());
            g.fillEllipse(dot);
            g.setColour(juce::Colours::white.withAlpha(0.12f));
            g.drawEllipse(dot.reduced(0.5f), 1.0f);
            g.setColour(Theme::faintText());
            g.setFont(Theme::font(13.0f));
            g.drawText(juce::String(index + 1), dot, juce::Justification::centred, false);
        }
        g.setColour(index == current ? Theme::text() : index < current ? Theme::subduedText() : Theme::faintText());
        g.setFont(Theme::font(12.5f, index == current));
        g.drawText(labels[index], juce::Rectangle<float>(x - cell * 0.5f, y + 19.0f, cell, 18.0f), juce::Justification::centred, false);
    }
}

void SetupWizard::paintInterfaceStep(juce::Graphics& g, juce::Rectangle<float> surface) const
{
    const auto area = surface.toNearestInt().reduced(22, 0);
    Theme::drawCaption(g, "AUDIO-INTERFACE", area.withHeight(48));
    if (interfaces.empty())
    {
        g.setColour(Theme::subduedText());
        g.setFont(Theme::font(16.0f));
        g.drawFittedText(de("Kein Audiogerät gefunden.\nInterface anschließen, einschalten und „Neu suchen“ drücken."),
                         area.withTrimmedTop(48).withTrimmedBottom(58), juce::Justification::centred, 3);
    }
    g.setColour(Theme::faintText());
    g.setFont(Theme::font(13.5f));
    g.drawFittedText(de("Dein Interface fehlt? Anschließen und einschalten, dann neu suchen."),
                     area.withTop(area.getBottom() - 54).withTrimmedRight(140), juce::Justification::centredLeft, 1, 0.9f);
}

void SetupWizard::paintGauge(juce::Graphics& g, juce::Rectangle<float> area) const
{
    const auto centre = area.getCentre();
    const auto radius = juce::jmin(area.getWidth(), area.getHeight()) * 0.5f - 12.0f;
    const auto start = -juce::MathConstants<float>::pi * 0.75f, sweep = juce::MathConstants<float>::pi * 1.5f;
    const auto arc = [&](float from, float to, float r)
    {
        juce::Path path;
        path.addCentredArc(centre.x, centre.y, r, r, 0.0f, start + sweep * from, start + sweep * to, true);
        return path;
    };
    const juce::PathStrokeType thick(11.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);

    // The track, tinted where it turns from good to playable to slow.
    g.setColour(Theme::well());
    g.strokePath(arc(0.0f, 1.0f, radius), thick);
    const juce::PathStrokeType thin(3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::butt);
    g.setColour(Theme::positive().withAlpha(0.45f));
    g.strokePath(arc(0.0f, 10.0f / gaugeScaleMs - 0.008f, radius + 11.0f), thin);
    g.setColour(Theme::amber().withAlpha(0.45f));
    g.strokePath(arc(10.0f / gaugeScaleMs + 0.008f, 20.0f / gaugeScaleMs - 0.008f, radius + 11.0f), thin);
    g.setColour(Theme::danger().withAlpha(0.45f));
    g.strokePath(arc(20.0f / gaugeScaleMs + 0.008f, 1.0f, radius + 11.0f), thin);
    g.setFont(Theme::font(11.0f, true));
    g.setColour(Theme::faintText());
    for (const auto mark : { 10.0f, 20.0f })
    {
        const auto angle = start + sweep * mark / gaugeScaleMs;
        const auto point = centre.getPointOnCircumference(radius + 26.0f, angle);
        g.drawText(juce::String(juce::roundToInt(mark)), juce::Rectangle<float>(26.0f, 14.0f).withCentre(point), juce::Justification::centred, false);
    }

    if (tuning)
    {
        // A light runs round the track while drivers are being tried.
        const auto head = static_cast<float>(std::fmod(time * 0.55, 1.0));
        for (int piece = 0; piece < 14; ++piece)
        {
            const auto to = head - 0.018f * static_cast<float>(piece);
            const auto from = to - 0.03f;
            if (to <= 0.0f)
                break;
            g.setColour(Theme::amberBright().withAlpha(0.9f * std::pow(1.0f - static_cast<float>(piece) / 14.0f, 2.0f)));
            g.strokePath(arc(juce::jmax(0.0f, from), juce::jmin(1.0f, to), radius), thick);
        }
        g.setColour(Theme::amber());
        g.setFont(Theme::captionFont(12.0f));
        g.drawText(progress.driver.toUpperCase(), juce::Rectangle<float>(area.getX(), centre.y - 46.0f, area.getWidth(), 16.0f), juce::Justification::centred, false);
        g.setColour(Theme::text());
        g.setFont(Theme::font(46.0f, true));
        g.drawText(progress.bufferSize > 0 ? juce::String(progress.bufferSize) : de("…"),
                   juce::Rectangle<float>(area.getX(), centre.y - 30.0f, area.getWidth(), 52.0f), juce::Justification::centred, false);
        g.setColour(Theme::subduedText());
        g.setFont(Theme::font(13.5f));
        g.drawText(progress.bufferSize > 0 ? de("Samples Puffer") : de("Treiber wird geöffnet"),
                   juce::Rectangle<float>(area.getX(), centre.y + 24.0f, area.getWidth(), 18.0f), juce::Justification::centred, false);
        return;
    }
    if (outcome.chosen < 0)
    {
        drawCross(g, juce::Rectangle<float>(64.0f, 64.0f).withCentre(centre), Theme::danger().withAlpha(0.85f), 5.0f);
        return;
    }

    const auto rating = setup::rate(shownMs);
    const auto colour = ratingColour(rating);
    const auto fraction = juce::jlimit(0.0f, 1.0f, shownMs / gaugeScaleMs);
    g.setColour(colour.withAlpha(0.16f));
    g.strokePath(arc(0.0f, fraction, radius), juce::PathStrokeType(21.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour(colour);
    g.strokePath(arc(0.0f, fraction, radius), thick);
    const auto tip = centre.getPointOnCircumference(radius, start + sweep * fraction);
    g.setColour(juce::Colours::white.withAlpha(0.9f));
    g.fillEllipse(juce::Rectangle<float>(7.0f, 7.0f).withCentre(tip));

    g.setColour(Theme::text());
    g.setFont(Theme::font(58.0f, true));
    g.drawText(number(shownMs), juce::Rectangle<float>(area.getX(), centre.y - 44.0f, area.getWidth(), 64.0f), juce::Justification::centred, false);
    g.setColour(Theme::subduedText());
    g.setFont(Theme::font(15.0f));
    g.drawText("Millisekunden", juce::Rectangle<float>(area.getX(), centre.y + 18.0f, area.getWidth(), 20.0f), juce::Justification::centred, false);
    const auto word = ratingWord(rating);
    drawPill(g, word, centre.x - pillWidth(word) * 0.5f, centre.y + 58.0f, colour, true);
}

void SetupWizard::paintLatencyStep(juce::Graphics& g, juce::Rectangle<float> surface) const
{
    auto inner = surface.reduced(26.0f, 24.0f);
    paintGauge(g, inner.removeFromLeft(266.0f).withTrimmedBottom(26.0f));
    inner.removeFromLeft(26.0f);
    g.setColour(juce::Colours::white.withAlpha(0.06f));
    g.fillRect(inner.getX() - 13.0f, inner.getY() + 6.0f, 1.0f, inner.getHeight() - 12.0f);
    auto column = inner.toNearestInt();

    const auto trialRow = [&](const setup::Trial& trial, juce::Rectangle<int> row, bool winner)
    {
        const auto stable = trial.stable();
        const auto mark = row.removeFromLeft(22).toFloat().withSizeKeepingCentre(16.0f, 16.0f);
        if (stable) drawCheck(g, mark, winner ? Theme::positive() : Theme::subduedText());
        else drawCross(g, mark, Theme::danger().withAlpha(0.8f), 1.8f);
        row.removeFromLeft(6);
        auto value = row.removeFromRight(126);
        g.setFont(Theme::font(14.0f, winner));
        g.setColour(winner ? Theme::text() : stable ? Theme::subduedText().brighter(0.2f) : Theme::faintText().brighter(0.2f));
        g.drawText(trialName(trial), row, juce::Justification::centredLeft, true);
        g.setColour(stable ? (winner ? Theme::positive() : Theme::subduedText()) : Theme::danger().withAlpha(0.85f));
        g.drawText(trial.misrouted ? de("anderes Gerät") : ! trial.opened ? de("nicht verfügbar") : ! trial.running ? de("kein Ton") : stable ? number(trial.latencyMs) + " ms" : de("Aussetzer"),
                   value, juce::Justification::centredRight, false);
    };

    if (tuning)
    {
        Theme::drawCaption(g, "MESSUNG", column.removeFromTop(24));
        column.removeFromTop(6);
        const auto visible = 9;
        const auto first = juce::jmax(0, static_cast<int>(progress.trials.size()) - visible);
        for (auto index = first; index < static_cast<int>(progress.trials.size()); ++index)
            trialRow(progress.trials[static_cast<size_t>(index)], column.removeFromTop(27), false);
        // The trial that runs right now.
        if (progress.driver.isNotEmpty())
        {
            auto row = column.removeFromTop(27);
            const auto pulse = 0.5f + 0.5f * static_cast<float>(std::sin(time * 6.0));
            Theme::drawLed(g, row.removeFromLeft(22).toFloat().withSizeKeepingCentre(8.0f, 8.0f), true, Theme::amber().withAlpha(0.5f + 0.5f * pulse));
            row.removeFromLeft(6);
            g.setColour(Theme::text());
            g.setFont(Theme::font(14.0f, true));
            g.drawText(progress.driver + (progress.bufferSize > 0 ? de(" · ") + juce::String(progress.bufferSize) + " Samples" : juce::String()),
                       row, juce::Justification::centredLeft, true);
        }
        // Progress along the bottom of the card.
        const auto bar = surface.reduced(26.0f, 0.0f).withY(surface.getBottom() - 30.0f).withHeight(5.0f);
        g.setColour(Theme::well());
        AmberTheme::fillRounded(g, bar, 2.5f);
        g.setColour(Theme::amber());
        AmberTheme::fillRounded(g, bar.withWidth(juce::jmax(5.0f, bar.getWidth() * static_cast<float>(progress.fraction))), 2.5f);
        return;
    }

    if (outcome.chosen < 0)
    {
        Theme::drawCaption(g, "ERGEBNIS", column.removeFromTop(24));
        g.setColour(Theme::danger());
        g.setFont(Theme::font(19.0f, true));
        g.drawText(de("Kein Treiber ließ sich öffnen"), column.removeFromTop(34), juce::Justification::centredLeft, true);
        g.setColour(Theme::subduedText());
        g.setFont(Theme::font(13.5f));
        g.drawFittedText(outcome.error, column.removeFromTop(40), juce::Justification::topLeft, 2, 0.9f);
    }
    else
    {
        const auto rating = setup::rate(latencyNow());
        Theme::drawCaption(g, "ERGEBNIS", column.removeFromTop(24));
        g.setColour(Theme::text());
        g.setFont(Theme::font(14.5f));
        g.drawFittedText(ratingSentence(rating), column.removeFromTop(44), juce::Justification::topLeft, 2, 1.0f);
        column.removeFromTop(4);
        const auto& winner = outcome.trials[static_cast<size_t>(outcome.chosen)];
        const auto detail = [&](const juce::String& label, const juce::String& value, int trim = 0)
        {
            auto row = column.removeFromTop(25);
            g.setColour(Theme::faintText().brighter(0.25f));
            g.setFont(Theme::font(13.5f));
            g.drawText(label, row.removeFromLeft(118), juce::Justification::centredLeft, false);
            g.setColour(Theme::text());
            g.setFont(Theme::font(14.0f, true));
            g.drawText(value, row.withTrimmedRight(trim), juce::Justification::centredLeft, true);
        };
        detail("Treiber", driverSummary(), driverChoice->isVisible() ? 92 : 0);
        detail("Reserve", juce::String(juce::roundToInt(100.0 * (1.0 - juce::jlimit(0.0, 1.0, winner.peakLoad)))) + de(" % Rechenzeit frei")
                          + (winner.stable() ? juce::String() : de(" · mit Aussetzern")));
    }

    if (tips.empty())
    {
        // Nothing to improve: what was tried, with the winner marked.
        Theme::drawCaption(g, de("GETESTET – DIE SCHNELLSTE STABILE EINSTELLUNG GEWINNT"),
                           juce::Rectangle<int>(column.getX(), card.getY() + 24 + 152, column.getWidth(), 24));
        auto rows = juce::Rectangle<int>(column.getX(), card.getY() + 24 + 182, column.getWidth(), 7 * 25);
        const auto first = juce::jmax(0, static_cast<int>(outcome.trials.size()) - 7);
        for (auto index = first; index < static_cast<int>(outcome.trials.size()); ++index)
            trialRow(outcome.trials[static_cast<size_t>(index)], rows.removeFromTop(25), index == outcome.chosen);
        return;
    }
    Theme::drawCaption(g, outcome.chosen >= 0 ? de("SO WIRD ES SCHNELLER") : de("DAS HILFT"),
                       juce::Rectangle<int>(column.getX(), card.getY() + 24 + 152, column.getWidth(), 24));
    for (size_t index = 0; index < tips.size(); ++index)
    {
        const auto row = juce::Rectangle<int>(column.getX(), card.getY() + 24 + 180 + static_cast<int>(index) * 58, column.getWidth(), 50);
        Theme::drawInsetCard(g, row.toFloat(), 9.0f);
        g.setColour(Theme::amber());
        g.setFont(Theme::font(13.0f, true));
        g.drawText(juce::String(static_cast<int>(index) + 1), row.withWidth(34), juce::Justification::centred, false);
        g.setColour(Theme::text().withAlpha(0.92f));
        g.setFont(Theme::font(13.2f));
        g.drawFittedText(tips[index].text, row.withTrimmedLeft(34).withTrimmedRight(tips[index].run != nullptr ? 158 : 12),
                         juce::Justification::centredLeft, 3, 0.9f);
    }
}

void SetupWizard::paintLoopbackStep(juce::Graphics& g, juce::Rectangle<float> surface) const
{
    auto inner = surface.reduced(26.0f, 22.0f);
    const auto running = loopState == LoopState::running || loopState == LoopState::checking;
    const auto colour = loopState == LoopState::success ? (loopDisturbed ? Theme::amber() : ratingColour(setup::rate(measuredMs)))
                      : loopState == LoopState::failed || loopState == LoopState::cableStillIn ? Theme::danger()
                      : Theme::amber();

    // The interface with a cable from its output to its input.
    auto picture = inner.removeFromTop(176.0f);
    const auto box = picture.withSizeKeepingCentre(430.0f, 92.0f).translated(0.0f, -30.0f);
    Theme::drawInsetCard(g, box, 12.0f);
    g.setColour(Theme::faintText());
    g.setFont(Theme::captionFont(10.5f));
    g.drawText("AUDIO-INTERFACE", box.withHeight(24.0f).translated(0.0f, 4.0f), juce::Justification::centred, false);
    const auto jack = [&](float x, const juce::String& label, bool labelOnLeft)
    {
        const auto centre = juce::Point<float>(x, box.getCentreY() + 10.0f);
        g.setColour(Theme::well());
        g.fillEllipse(juce::Rectangle<float>(34.0f, 34.0f).withCentre(centre));
        g.setColour(colour);
        g.drawEllipse(juce::Rectangle<float>(34.0f, 34.0f).withCentre(centre), 2.0f);
        g.setColour(juce::Colours::black);
        g.fillEllipse(juce::Rectangle<float>(13.0f, 13.0f).withCentre(centre));
        g.setColour(Theme::subduedText());
        g.setFont(Theme::font(11.5f, true));
        g.drawText(label, juce::Rectangle<float>(labelOnLeft ? x - 108.0f : x + 28.0f, centre.y - 9.0f, 80.0f, 18.0f),
                   labelOnLeft ? juce::Justification::centredRight : juce::Justification::centredLeft, false);
        return centre;
    };
    const auto irig = knownInterface() == setup::KnownInterface::irigHdX;
    const auto input = jack(box.getX() + 132.0f, irig ? "INPUT" : "INPUT 1", true);
    const auto output = jack(box.getRight() - 132.0f, irig ? "AMP OUT" : "OUTPUT", false);
    juce::Path cable;
    cable.startNewSubPath(output);
    const auto depth = box.getBottom() + 74.0f;
    cable.cubicTo(output.x, depth, input.x, depth, input.x, input.y);
    g.setColour(colour.withAlpha(0.16f));
    g.strokePath(cable, juce::PathStrokeType(9.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour(colour.withAlpha(loopState == LoopState::idle ? 0.55f : 0.9f));
    g.strokePath(cable, juce::PathStrokeType(3.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    // The signal travels along the cable: slowly while waiting, fast while measuring.
    if (loopState == LoopState::idle || running || loopState == LoopState::success)
    {
        const auto length = cable.getLength();
        const auto speed = running ? 1.6 : 0.35;
        for (int index = 0; index < 3; ++index)
        {
            const auto position = static_cast<float>(std::fmod(time * speed + index / 3.0, 1.0));
            const auto point = cable.getPointAlongPath(position * length);
            const auto fade = std::sin(position * juce::MathConstants<float>::pi);
            g.setColour(juce::Colours::white.withAlpha(0.85f * fade));
            g.fillEllipse(juce::Rectangle<float>(7.0f, 7.0f).withCentre(point));
            g.setColour(colour.withAlpha(0.35f * fade));
            g.fillEllipse(juce::Rectangle<float>(17.0f, 17.0f).withCentre(point));
        }
    }

    inner.removeFromTop(6.0f);
    auto text = inner.toNearestInt();
    if (loopState == LoopState::success)
    {
        g.setColour(colour.brighter(0.1f));
        g.setFont(Theme::font(34.0f, true));
        g.drawText(number(measuredMs) + " ms" + de(" · ") + (loopDisturbed ? de("unsicher") : ratingWord(setup::rate(measuredMs))), text.removeFromTop(46), juce::Justification::centred, false);
        g.setColour(Theme::text());
        g.setFont(Theme::font(14.5f));
        const auto difference = measuredMs - reportedMs;
        if (loopDisturbed)
            g.setColour(Theme::amberBright());
        g.drawFittedText(loopDisturbed
                             ? de("Am Eingang lag schon vor dem Messton ein Signal an – der Wert kann danebenliegen. Direct Monitoring ausschalten, Gain herunterdrehen und erneut messen.")
                             : std::abs(difference) < 0.3
                             ? de("Der Treiber hat ehrlich gerechnet: Gemessen und gemeldet stimmen überein.")
                             : de("Echte Latenz – der Treiber meldet ") + number(reportedMs) + de(" ms. Ab jetzt rechnen wir mit dem gemessenen Wert, auch beim Aufnehmen."),
                         text.removeFromTop(42).reduced(loopDisturbed ? 90 : 0, 0), juce::Justification::centred, 2, 1.0f);
        text.removeFromTop(8);
        const auto note = text.removeFromTop(46).toFloat().withSizeKeepingCentre(560.0f, 46.0f);
        Theme::drawInsetCard(g, note, 9.0f, true);
        g.setColour(Theme::amberBright());
        g.setFont(Theme::font(14.5f, true));
        g.drawText(de("Jetzt das Kabel abziehen und die Gitarre in Eingang 1 stecken."), note, juce::Justification::centred, true);
        return;
    }
    if (loopState == LoopState::cableStillIn)
    {
        g.setColour(Theme::danger());
        g.setFont(Theme::font(20.0f, true));
        g.drawText(de("Das Kabel steckt noch"), text.removeFromTop(36), juce::Justification::centred, false);
        g.setColour(Theme::text());
        g.setFont(Theme::font(14.5f));
        g.drawFittedText(de("Ausgang und Eingang sind noch verbunden – mit eingeschaltetem Rig würde es laut pfeifen. Kabel abziehen, Gitarre einstecken, dann weiter."),
                         text.removeFromTop(50).reduced(60, 0), juce::Justification::centred, 2);
        return;
    }
    if (loopState == LoopState::failed)
    {
        g.setColour(Theme::danger());
        g.setFont(Theme::font(20.0f, true));
        g.drawText(loopDisturbed ? de("Es pfeift oder brummt am Eingang") : de("Am Eingang kam nichts an"), text.removeFromTop(36), juce::Justification::centred, false);
        g.setColour(Theme::text());
        g.setFont(Theme::font(14.5f));
        g.drawFittedText(loopDisturbed
                             ? de("Der Messton ging in einem Dauerton unter – meist eine Rückkopplung über das Direct Monitoring. Am Interface ausschalten, Gain auf etwa die Hälfte und noch einmal messen.")
                             : knownInterface() == setup::KnownInterface::irigHdX
                             ? de("Steht FX/THRU auf FX (Knopf drücken bis FX/THRU, nach links drehen)? In THRU kommt am Amp Out nur die Gitarre an, nicht der Messton. Kabel vom Amp Out in den Eingang, dann noch einmal messen.")
                             : de("Steckt das Kabel in einem Ausgang und in Eingang 1 oder 2? Gain am Eingang auf etwa die Hälfte, Lautstärke des Ausgangs aufdrehen und noch einmal messen."),
                         text.removeFromTop(50).reduced(60, 0), juce::Justification::centred, 2);
        if (! loopDisturbed && wrapperInDoubt())
        {
            // A wrapper plays through whatever is switched on in its own panel.
            const auto* chosen = selectedInterface();
            auto* device = engine.deviceManager().getCurrentAudioDevice();
            text.removeFromTop(8);
            g.setColour(Theme::amberBright());
            g.drawFittedText((device != nullptr ? device->getName() : juce::String("ASIO")) + de(" spielt über das Gerät, das in seinem eigenen Panel eingeschaltet ist. „Treiber-Panel“ oben rechts öffnen, nur „")
                                 + (chosen != nullptr ? chosen->name : de("dein Interface")) + de("“ einschalten, alles andere aus – dann noch einmal messen."),
                             text.removeFromTop(40).reduced(60, 0), juce::Justification::centred, 2);
        }
        return;
    }
    if (running)
    {
        g.setColour(Theme::text());
        g.setFont(Theme::font(20.0f, true));
        g.drawText(loopState == LoopState::checking ? de("Prüfe, ob das Kabel ab ist …") : de("Messung läuft …"), text.removeFromTop(36), juce::Justification::centred, false);
        return;
    }
    // Idle: what to do, step by step.
    // The iRig HD X has one knob for everything; its Amp Out only carries the
    // computer's signal in FX mode (IK Multimedia, iRig HD X user manual).
    auto steps = irig
        ? std::vector<juce::String> {
              de("Knopf drücken, bis FX/THRU blau leuchtet, dann nach links drehen (FX). Direct Monitoring geht dabei aus."),
              de("Knopf drücken, bis Loopback+ blau leuchtet, dann nach links drehen (aus)."),
              de("Kopfhörer absetzen und den Verstärker am Amp Out abziehen – es klickt dreimal kurz."),
              de("Ein Klinkenkabel vom Amp Out in den Gitarreneingang stecken."),
              de("„Messung starten“ drücken. Das dauert eine Sekunde.") }
        : std::vector<juce::String> {
              de("Am Interface Direct Monitoring und 48 V (Phantomspeisung) ausschalten."),
              de("Lautstärke am Interface herunterdrehen und Kopfhörer absetzen – es klickt dreimal kurz."),
              de("Ein Klinkenkabel (kein XLR) von einem Ausgang (Line Out oder Kopfhörer) in Eingang 1 stecken."),
              de("„Messung starten“ drücken. Das dauert eine Sekunde.") };
    if (wrapperInDoubt())
    {
        // ASIO4ALL and its kind: the device is chosen in the driver's own window.
        const auto* chosen = selectedInterface();
        steps.insert(steps.begin(), de("„Treiber-Panel“ oben rechts öffnen und dort nur „") + (chosen != nullptr ? chosen->name : de("dein Interface"))
                                        + de("“ einschalten, alles andere aus."));
    }
    auto rows = text.withSizeKeepingCentre(juce::jmin(640, text.getWidth()), text.getHeight());
    const auto rowHeight = juce::jmin(38, rows.getHeight() / static_cast<int>(steps.size()));
    for (int index = 0; index < static_cast<int>(steps.size()); ++index)
    {
        auto row = rows.removeFromTop(rowHeight);
        const auto dot = row.removeFromLeft(34).toFloat().withSizeKeepingCentre(24.0f, 24.0f);
        g.setColour(Theme::amber().withAlpha(0.16f));
        g.fillEllipse(dot);
        g.setColour(Theme::amber());
        g.setFont(Theme::font(13.0f, true));
        g.drawText(juce::String(index + 1), dot, juce::Justification::centred, false);
        row.removeFromLeft(8);
        g.setColour(Theme::text().withAlpha(0.92f));
        g.setFont(Theme::font(14.5f));
        g.drawFittedText(steps[index], row, juce::Justification::centredLeft, 2, 0.95f);
    }
}

void SetupWizard::paintLevelStep(juce::Graphics& g, juce::Rectangle<float> surface) const
{
    auto inner = surface.reduced(30.0f, 26.0f).toNearestInt();
    const auto colour = level == Level::good ? Theme::positive() : level == Level::silent ? Theme::subduedText()
                      : level == Level::clipping ? Theme::danger() : Theme::amber();
    const auto advice = level == Level::silent ? de("Noch kein Signal")
                      : level == Level::low ? de("Zu leise – Gain am Interface aufdrehen")
                      : level == Level::good ? de("Passt genau")
                      : level == Level::hot ? de("Etwas zu heiß – Gain leicht zurückdrehen")
                                            : de("Übersteuert – Gain zurückdrehen");
    const auto detail = level == Level::silent ? de("Kabel prüfen, Volume an der Gitarre aufdrehen und den Eingang auf INST / Hi-Z schalten.")
                      : level == Level::low ? de("Dreh den Gain-Regler des Eingangs langsam hoch, bis kräftige Anschläge im grünen Bereich landen.")
                      : level == Level::good ? de("Deine lautesten Anschläge liegen im Zielbereich. So klingen die Amps, wie sie gedacht sind.")
                      : level == Level::hot ? de("Fast am Anschlag: Ein kleines Stück zurück, damit harte Anschläge nicht verzerren.")
                                            : de("Der Eingang verzerrt. Gain zurückdrehen, bis die rote Marke nicht mehr erreicht wird.");

    // Verdict.
    auto head = inner.removeFromTop(34);
    Theme::drawLed(g, head.removeFromLeft(22).toFloat().withSizeKeepingCentre(12.0f, 12.0f), level != Level::silent, colour);
    head.removeFromLeft(8);
    g.setColour(level == Level::silent ? Theme::text() : colour.brighter(0.15f));
    g.setFont(Theme::font(23.0f, true));
    g.drawText(advice, head, juce::Justification::centredLeft, true);
    const auto channel = de("Eingang ") + juce::String(engine.liveInputChannel() + 1);
    drawPill(g, channel, static_cast<float>(head.getRight()) - pillWidth(channel), static_cast<float>(head.getCentreY()), Theme::subduedText());
    g.setColour(Theme::subduedText());
    g.setFont(Theme::font(14.5f));
    g.drawFittedText(detail, inner.removeFromTop(44), juce::Justification::centredLeft, 2);
    inner.removeFromTop(22);

    // The meter: -60 to 0 dB with the target zone.
    const auto meter = inner.removeFromTop(40).toFloat();
    const auto toX = [&meter](float db) { return meter.getX() + meter.getWidth() * juce::jlimit(0.0f, 1.0f, (db + 60.0f) / 60.0f); };
    Theme::drawWell(g, meter, 8.0f);
    {
        juce::Graphics::ScopedSaveState clip(g);
        juce::Path shape;
        shape.addPath(AmberTheme::roundedShape(meter.reduced(2.0f), 6.0f));
        g.reduceClipRegion(shape);
        g.setColour(Theme::positive().withAlpha(0.13f));
        g.fillRect(juce::Rectangle<float>(toX(-20.0f), meter.getY(), toX(-6.0f) - toX(-20.0f), meter.getHeight()));
        g.setColour(Theme::danger().withAlpha(0.16f));
        g.fillRect(juce::Rectangle<float>(toX(-1.0f), meter.getY(), meter.getRight() - toX(-1.0f), meter.getHeight()));
        if (meterDb > -60.0f)
        {
            const auto bar = juce::Rectangle<float>(meter.getX(), meter.getY() + 7.0f, toX(meterDb) - meter.getX(), meter.getHeight() - 14.0f);
            juce::ColourGradient fill(Theme::positive().darker(0.2f), meter.getX(), 0.0f, Theme::danger(), meter.getRight(), 0.0f, false);
            fill.addColour(0.66, Theme::positive());
            fill.addColour(0.9, Theme::amber());
            g.setGradientFill(fill);
            AmberTheme::fillRounded(g, bar, 4.0f);
        }
    }
    const auto held = heldDb[static_cast<size_t>(engine.liveInputChannel())];
    if (held > -60.0f)
    {
        const auto x = toX(held);
        g.setColour(colour.brighter(0.2f));
        AmberTheme::fillRounded(g, juce::Rectangle<float>(x - 1.5f, meter.getY() + 3.0f, 3.0f, meter.getHeight() - 6.0f), 1.5f);
    }
    auto ticks = inner.removeFromTop(34).toFloat();
    g.setFont(Theme::font(11.5f));
    for (const auto db : { -60, -48, -36, -20, -12, -6, 0 })
    {
        const auto x = toX(static_cast<float>(db));
        g.setColour(juce::Colours::white.withAlpha(0.16f));
        g.fillRect(x - 0.5f, ticks.getY() + 2.0f, 1.0f, 5.0f);
        g.setColour(Theme::faintText().brighter(0.2f));
        g.drawText(db == 0 ? juce::String("0 dB") : juce::String(db), juce::Rectangle<float>(48.0f, 14.0f).withCentre({ x, ticks.getY() + 16.0f }),
                   juce::Justification::centred, false);
    }
    g.setColour(Theme::positive().withAlpha(0.9f));
    g.setFont(Theme::captionFont(10.5f));
    g.drawText("ZIELBEREICH", juce::Rectangle<float>(toX(-20.0f), meter.getY() - 16.0f, toX(-6.0f) - toX(-20.0f), 14.0f), juce::Justification::centred, false);
    inner.removeFromTop(14);

    // What you hear, and what to check.
    const auto note = inner.removeFromTop(52).toFloat();
    Theme::drawInsetCard(g, note, 9.0f);
    g.setColour(Theme::text());
    g.setFont(Theme::font(14.0f));
    g.drawFittedText(de("Du hörst jetzt ") + ampName + de(". Zu laut oder zu leise? Das regelst du am Lautstärke-Regler deines Interfaces."),
                     note.toNearestInt().reduced(16, 0), juce::Justification::centredLeft, 2);
    inner.removeFromTop(12);
    g.setColour(Theme::faintText().brighter(0.2f));
    g.setFont(Theme::font(13.0f));
    g.drawFittedText(de("Kein Ton zu sehen, obwohl du spielst? Dann steckt die Gitarre vielleicht in einem anderen Eingang – wir erkennen Eingang 1 und 2 automatisch."),
                     inner.removeFromTop(36), juce::Justification::topLeft, 2);
}

void SetupWizard::paintDoneStep(juce::Graphics& g, juce::Rectangle<float> surface) const
{
    auto inner = surface.reduced(30.0f, 26.0f);
    // The logo plays along with the rig.
    const auto left = inner.removeFromLeft(230.0f);
    const auto output = juce::jlimit(0.0f, 1.0f, engine.outputPeakSource().load() * 2.5f);
    BrandLogo::Pose pose;
    pose.bars = BrandLogo::livelyBars(time, 0.9f + output);
    pose.heat = 0.25f + 0.25f * output;
    BrandLogo::drawMark(g, left.withSizeKeepingCentre(178.0f, 206.0f), pose);
    inner.removeFromLeft(18.0f);

    auto rows = inner.toNearestInt();
    Theme::drawCaption(g, "DEIN SETUP", rows.removeFromTop(26));
    rows.removeFromTop(6);
    const auto row = [&](const juce::String& label, const juce::String& value, juce::Colour mark, bool ok)
    {
        auto area = rows.removeFromTop(58);
        const auto line = area.removeFromBottom(8);
        g.setColour(juce::Colours::white.withAlpha(0.05f));
        g.fillRect(line.withHeight(1).translated(0, 3));
        const auto icon = area.removeFromLeft(34).toFloat().withSizeKeepingCentre(24.0f, 24.0f);
        g.setColour(mark.withAlpha(0.16f));
        g.fillEllipse(icon);
        if (ok) drawCheck(g, icon.reduced(4.0f), mark, 2.2f);
        else
        {
            g.setColour(mark);
            g.setFont(Theme::font(15.0f, true));
            g.drawText("!", icon, juce::Justification::centred, false);
        }
        area.removeFromLeft(10);
        g.setColour(Theme::faintText().brighter(0.3f));
        g.setFont(Theme::captionFont(10.5f));
        g.drawText(label, area.removeFromTop(20), juce::Justification::bottomLeft, false);
        g.setColour(Theme::text());
        g.setFont(Theme::font(16.0f, true));
        g.drawText(value, area, juce::Justification::centredLeft, true);
    };
    const auto* chosen = selectedInterface();
    const auto latency = latencyNow();
    const auto open = latency >= 0.0;
    row("INTERFACE", chosen != nullptr && tuned ? chosen->name : de("Nicht eingerichtet"), Theme::positive(), chosen != nullptr && tuned && open);
    row("TREIBER", driverSummary(), Theme::positive(), open);
    row("LATENZ", open ? number(latency) + " ms" + de(" · ") + (engine.measuredRoundTripSamples() >= 0 ? de("mit Kabel gemessen") : de("laut Treiber"))
                       : de("Kein Gerät geöffnet"),
        open ? ratingColour(setup::rate(latency)) : Theme::danger(), open && setup::rate(latency) != Rating::slow);
    row("PEGEL", levelSeenGood ? de("Im Zielbereich") : de("Noch nicht eingepegelt"), levelSeenGood ? Theme::positive() : Theme::amber(), levelSeenGood);
    row("AMP", ampName, Theme::positive(), true);
}
} // namespace nam::ui
