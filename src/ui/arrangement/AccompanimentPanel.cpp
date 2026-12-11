#include "AccompanimentPanel.h"

#include "daw/Accompaniment.h"
#include "daw/DawText.h"
#include "ui/components/AmberTheme.h"

namespace nam::ui
{
using daw::text;
using Theme = AmberTheme;
using Layer = daw::AccompanimentStyle::Layer;

AccompanimentPanel::AccompanimentPanel(daw::ArrangementController& c, const juce::Uuid& track, std::function<juce::ValueTree()> effect,
                                       std::function<juce::ValueTree(int)> guitar)
    : controller(c), editTrack(track), spaceEffect(std::move(effect)), guitarSound(std::move(guitar))
{
    const auto* edited = controller.state().findTrack(editTrack);
    editing = edited != nullptr && edited->accompaniment.has_value();
    const auto current = editing ? edited->accompaniment->style : daw::AccompanimentStyle {};
    editingRock = editing && current.isRock();

    heading.setText(editing ? text("Begleitung: ") + edited->name : text("Begleitung aus Akkorden"), juce::dontSendNotification);
    heading.setFont(juce::FontOptions(18.0f, juce::Font::bold));
    heading.setColour(juce::Label::textColourId, Theme::amberBright());
    const auto chords = controller.state().chords.size();
    summary.setText(editing ? text("Die Spur folgt den Akkorden. Änderungen hier erzeugen sie neu.")
                            : (chords == 0 ? text("Noch keine Akkorde in der Leiste – die Spuren füllen sich, sobald welche dastehen.")
                                           : juce::String(static_cast<int>(chords)) + text(" Akkorde. Die neuen MIDI-Spuren bleiben mit der Akkordleiste verknüpft: "
                                                                                         "Ändert man Akkorde, ändert sich die Begleitung mit. Wer Noten von Hand bearbeitet, löst die Verknüpfung.")),
                     juce::dontSendNotification);
    summary.setColour(juce::Label::textColourId, Theme::subduedText());
    summary.setJustificationType(juce::Justification::topLeft);
    summary.setMinimumHorizontalScale(1.0f);

    const auto setUpToggle = [this](juce::ToggleButton& button, const juce::String& label, const juce::String& tip, bool on)
    {
        button.setButtonText(label);
        button.setTooltip(tip);
        button.setToggleState(on, juce::dontSendNotification);
        button.setColour(juce::ToggleButton::textColourId, Theme::text());
        button.setColour(juce::ToggleButton::tickColourId, Theme::amber());
        addAndMakeVisible(button);
    };
    setUpToggle(pad, text("Pad – liegende Flächen, weich verbunden"), text("Volle Akkorde in offener Lage; gemeinsame Töne klingen weiter."), ! editing || current.layer == Layer::pad);
    setUpToggle(bass, text("Sub-Bass – Grundton bzw. Basston tief"), text("Grundton oder Slash-Bass (G/H spielt H), weicher Sub-Klang."), ! editing ? true : current.layer == Layer::bass);
    setUpToggle(shimmer, text("Shimmer – Glitzer-Arpeggio hoch oben"), text("Die Akkordtöne zwei Oktaven höher, auf und ab, jede Note klingt nach."), ! editing ? true : current.layer == Layer::shimmer);
    setUpToggle(swell, text("Swell – Pad schwillt bei jedem Akkord langsam an"), text("Synth-Klang „Swell“ statt „Atmo“ (sehr langsamer Einsatz)."), false);
    setUpToggle(space, text("Raum – alles in eine Return-Spur „Atmo-Hall“ schicken"), text("Legt eine Return-Spur an (Valhalla Supermassive, sonst Dragonfly oder der eingebaute Hall) und stellt die Sends ein."), true);
    if (editing && current.layer != Layer::shimmer)
        rhythm.setEnabled(false);

    // Rock mode: a band instead of the synth layers.
    setUpToggle(guitars, text("Rhythmusgitarre – gedoppelt, links und rechts"),
                text("Powerchords auf den tiefen Saiten, zweimal verschieden eingespielt und hart links/rechts verteilt. Der Klang ist eine trockene "
                     "DI-Gitarre; jede Spur läuft durch ihr eigenes Verstärker-Modell (NAM) mit Box – in den Spur-Effekten frei änderbar."), true);
    setUpToggle(rockBass, text("E-Bass – spielt mit der Bassdrum"),
                text("Plektrum-Bass: jeder Kick der Drum-Spur ist ein Basston. In der Strophe mit Pausen auf der Snare und kurzen Vorschlägen, "
                     "im Refrain getragen auf den Zählzeiten, am Phrasenende mit Quinte und Oktave. Ändert man das Drum-Arrangement, zieht der Bass mit."), true);
    setUpToggle(rockOrgan, text("Hammond-Orgel – liegende Akkorde, Leslie folgt dem Songteil"),
                text("Tonrad-Orgel mit Röhrenzerre und Leslie: in der Strophe liegende Akkorde im leisen Register mit langsamem Leslie, im Refrain das volle "
                     "Register, jeder Takt neu angeschlagen, mit Oktave obenauf und schnellem Leslie; einen Schlag vor dem Refrain dreht der Leslie schon hoch. "
                     "Nach dem ersten Refrain bleibt das volle Register auch in der Strophe. Zugriegel und Registrierung: Instrument-Knopf der Spur. "
                     "In der Piano-Roll: Anschlag unter 64 = leises Register, ab 64 = volles, ab 96 = Leslie schnell."), false);
    setUpToggle(rockDrums, text("Schlagzeug – Rock-Grooves, den Songteilen folgend"),
                text("Legt eine Drum-Spur an: geschlossene HiHat zur Strophe, Ride zum Refrain, Fills und Crashs an den Übergängen, menschlich gespielt. "
                     "Später im Drum-Arrangement änderbar (folgt Akkordänderungen nicht von selbst)."), true);
    rockHint.setText(text("Anschlagstärke unter 64 = Palm Mute, ab 64 = offen – so lässt sich jede Note im Piano-Roll umstellen."), juce::dontSendNotification);
    rockHint.setColour(juce::Label::textColourId, Theme::subduedText());
    rockHint.setFont(juce::FontOptions(12.5f));
    rockHint.setMinimumHorizontalScale(1.0f);
    rockHint.setJustificationType(juce::Justification::topLeft);
    addAndMakeVisible(rockHint);

    const auto setUpChoice = [this](juce::Label& label, const juce::String& name, juce::ComboBox& box, const juce::StringArray& items, int selected)
    {
        label.setText(name, juce::dontSendNotification);
        label.setColour(juce::Label::textColourId, Theme::subduedText());
        addAndMakeVisible(label);
        box.addItemList(items, 1);
        box.setSelectedItemIndex(selected, juce::dontSendNotification);
        addAndMakeVisible(box);
    };
    setUpChoice(rangeLabel, text("Lage"), range, { text("Tief"), text("Mittel"), text("Hoch") }, current.range);
    setUpChoice(colourLabel, text("Farben"), colour, { text("Wie notiert"), text("Dezent (add9)"), text("Reich (7, 9, 11, 13)") }, current.colour);
    setUpChoice(rhythmLabel, text("Shimmer"), rhythm, { text("Viertel"), text("Achtel"), text("Sechzehntel") }, current.rhythm);
    setUpChoice(guitarRhythmLabel, text("Gitarren"), guitarRhythm,
                { text("Durchgehend gedämpft (Palm Mutes)"), text("Nach Songteil: Strophe gedämpft, Refrain offen"), text("Durchgehend offen") },
                editingRock ? current.rhythm : 1);
    guitarRhythm.setEnabled(! editingRock || current.layer == Layer::guitar);
    setUpChoice(guitarRiffLabel, text("Riff"), guitarRiff, daw::accompaniment::riffNames(), editingRock ? current.riff : daw::ArrangementController::RockRequest {}.riff);
    guitarRiff.setEnabled(guitarRhythm.isEnabled());
    guitarRiff.setTooltip(text("Der Rhythmus der Strophe; Refrain und weitere Teile bekommen ein dazu passendes Muster. Jedes Riff ist zwei Takte lang, "
                               "der vierte Takt eines Teils wird variiert. Der Bass spielt immer mit der Bassdrum der Drum-Spur."));
    setUpChoice(modeLabel, text("Stil"), mode, {}, -1);
    mode.addItem(text("Sphärisch – Synth-Flächen, Sub-Bass, Shimmer"), 1);
    mode.addItem(text("Rock – Gitarren über Verstärker-Modelle, Bass, Schlagzeug"), 2);
    mode.setSelectedId(1, juce::dontSendNotification);
    mode.onChange = [this] { showMode(); };
    modeLabel.setVisible(! editing);
    mode.setVisible(! editing);

    heading.setJustificationType(juce::Justification::centredLeft);
    addAndMakeVisible(heading);
    addAndMakeVisible(summary);
    ok.setButtonText(editing ? text("Übernehmen") : text("Erzeugen"));
    ok.setColour(juce::TextButton::buttonColourId, Theme::amber());
    ok.setColour(juce::TextButton::textColourOffId, Theme::onText());
    ok.onClick = [this] { apply(); };
    cancel.setButtonText(text("Abbrechen"));
    cancel.onClick = [this] { if (onDone) onDone(); };
    addAndMakeVisible(ok);
    addAndMakeVisible(cancel);
    setSize(560, editing ? 290 : 470);
    showMode();
}

void AccompanimentPanel::showMode()
{
    const auto rock = rockMode();
    for (auto* button : { &pad, &bass, &shimmer, &swell, &space })
        button->setVisible(! editing && ! rock);
    for (auto* button : { &guitars, &rockBass, &rockOrgan, &rockDrums })
        button->setVisible(! editing && rock);
    for (auto* component : std::initializer_list<juce::Component*> { &rangeLabel, &range, &colourLabel, &colour, &rhythmLabel, &rhythm })
        component->setVisible(! rock);
    for (auto* component : std::initializer_list<juce::Component*> { &guitarRhythmLabel, &guitarRhythm, &guitarRiffLabel, &guitarRiff, &rockHint })
        component->setVisible(rock);
    resized();
}

daw::AccompanimentStyle AccompanimentPanel::styleFor(Layer layer) const
{
    daw::AccompanimentStyle style;
    style.layer = layer;
    style.range = std::max(0, range.getSelectedItemIndex());
    style.colour = std::max(0, colour.getSelectedItemIndex());
    style.rhythm = std::max(0, rhythm.getSelectedItemIndex());
    return style;
}

void AccompanimentPanel::apply()
{
    if (const auto* edited = controller.state().findTrack(editTrack); edited != nullptr && edited->accompaniment)
    {
        if (edited->accompaniment->style.isRock())
        {
            auto style = edited->accompaniment->style; // keeps the take
            style.rhythm = std::max(0, guitarRhythm.getSelectedItemIndex());
            style.riff = std::max(0, guitarRiff.getSelectedItemIndex());
            controller.setAccompanimentStyle(editTrack, style);
        }
        else
            controller.setAccompanimentStyle(editTrack, styleFor(edited->accompaniment->style.layer));
    }
    else if (rockMode())
    {
        daw::ArrangementController::RockRequest request;
        request.guitars = guitars.getToggleState();
        request.bass = rockBass.getToggleState();
        request.drums = rockDrums.getToggleState();
        request.organ = rockOrgan.getToggleState();
        if (! request.guitars && ! request.bass && ! request.drums && ! request.organ)
            return;
        request.rhythm = std::max(0, guitarRhythm.getSelectedItemIndex());
        request.riff = std::max(0, guitarRiff.getSelectedItemIndex());
        if (request.guitars && guitarSound)
        {
            request.guitarLeft = guitarSound(0);
            request.guitarRight = guitarSound(1);
        }
        controller.createRockAccompaniment(request);
    }
    else
    {
        daw::ArrangementController::AccompanimentRequest request;
        if (pad.getToggleState()) request.layers.push_back(styleFor(Layer::pad));
        if (bass.getToggleState()) request.layers.push_back(styleFor(Layer::bass));
        if (shimmer.getToggleState()) request.layers.push_back(styleFor(Layer::shimmer));
        if (request.layers.empty())
            return;
        request.swell = swell.getToggleState();
        request.space = space.getToggleState();
        if (request.space && spaceEffect)
            request.spaceEffect = spaceEffect();
        controller.createAccompaniment(request);
    }
    if (onDone)
        onDone();
}

void AccompanimentPanel::paint(juce::Graphics& g)
{
    g.fillAll(Theme::surface());
}

void AccompanimentPanel::resized()
{
    auto area = getLocalBounds().reduced(18);
    heading.setBounds(area.removeFromTop(28));
    summary.setBounds(area.removeFromTop(52));
    area.removeFromTop(6);
    auto buttons = area.removeFromBottom(32);
    if (mode.isVisible())
    {
        auto row = area.removeFromTop(28);
        modeLabel.setBounds(row.removeFromLeft(90));
        mode.setBounds(row.reduced(0, 2));
        area.removeFromTop(10);
    }
    for (auto* button : { &pad, &bass, &shimmer, &swell, &space, &guitars, &rockBass, &rockOrgan, &rockDrums })
        if (button->isVisible())
            button->setBounds(area.removeFromTop(26));
    area.removeFromTop(10);
    for (auto [label, box] : { std::pair { &rangeLabel, &range }, std::pair { &colourLabel, &colour }, std::pair { &rhythmLabel, &rhythm },
                               std::pair { &guitarRhythmLabel, &guitarRhythm }, std::pair { &guitarRiffLabel, &guitarRiff } })
    {
        if (! box->isVisible())
            continue;
        auto row = area.removeFromTop(28);
        label->setBounds(row.removeFromLeft(90));
        box->setBounds(row.removeFromLeft(box == &guitarRhythm || box == &guitarRiff ? 400 : 220).reduced(0, 2));
        area.removeFromTop(4);
    }
    if (rockHint.isVisible())
        rockHint.setBounds(area.removeFromTop(40));
    ok.setBounds(buttons.removeFromRight(120));
    buttons.removeFromRight(8);
    cancel.setBounds(buttons.removeFromRight(110));
}
} // namespace nam::ui
