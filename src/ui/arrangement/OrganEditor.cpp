#include "OrganEditor.h"

#include "daw/DawText.h"
#include "ui/components/AmberTheme.h"

namespace nam::ui
{
using daw::Organ;
using daw::text;
using Theme = AmberTheme;

namespace
{
constexpr float captionHeight = 18.0f, knobHeight = 26.0f;
const char* const footages[9] { "16'", "5\xe2\x85\x93'", "8'", "4'", "2\xe2\x85\x94'", "2'", "1\xe2\x85\x97'", "1\xe2\x85\x93'", "1'" };

/** Brown for the two sub drawbars, white for the octaves of the fundamental, black for fifths and thirds. */
juce::Colour knobColour(int bar)
{
    if (bar < 2)
        return juce::Colour { 0xff7a4a2a };
    return bar == 4 || bar == 6 || bar == 7 ? juce::Colour { 0xff161514 } : juce::Colour { 0xffece6da };
}

/** What a chord sounds like: C with the octave below. */
constexpr int auditionChord[] { 48, 60, 64, 67 };
constexpr int auditionVelocities[] { 48, 80, 112 };
} // namespace

DrawbarBank::DrawbarBank()
{
    setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
}

void DrawbarBank::setValues(const std::array<int, 9>& values)
{
    bars = values;
    repaint();
}

juce::Rectangle<float> DrawbarBank::column(int bar) const
{
    const auto width = static_cast<float>(getWidth()) / 9.0f;
    return { width * static_cast<float>(bar), captionHeight, width, static_cast<float>(getHeight()) - captionHeight };
}

float DrawbarBank::step() const
{
    return (static_cast<float>(getHeight()) - captionHeight - knobHeight - 2.0f) / 8.0f;
}

void DrawbarBank::set(int bar, int value)
{
    value = juce::jlimit(0, 8, value);
    if (bar < 0 || bar >= 9 || bars[static_cast<size_t>(bar)] == value)
        return;
    bars[static_cast<size_t>(bar)] = value;
    repaint();
    if (onChange)
        onChange();
}

void DrawbarBank::paint(juce::Graphics& g)
{
    g.setColour(Theme::well());
    AmberTheme::fillRounded(g, juce::Rectangle<float>(0.0f, captionHeight, static_cast<float>(getWidth()), static_cast<float>(getHeight()) - captionHeight), 6.0f);
    g.setColour(Theme::outline());
    AmberTheme::strokeRounded(g, juce::Rectangle<float>(0.5f, captionHeight + 0.5f, static_cast<float>(getWidth()) - 1.0f, static_cast<float>(getHeight()) - captionHeight - 1.0f), 6.0f, 1.0f);
    for (int bar = 0; bar < 9; ++bar)
    {
        const auto area = column(bar);
        const auto value = bars[static_cast<size_t>(bar)];
        g.setColour(Theme::subduedText());
        g.setFont(Theme::font(11.5f));
        g.drawText(juce::String::fromUTF8(footages[bar]), area.withY(0.0f).withHeight(captionHeight), juce::Justification::centred);

        const auto shaft = area.reduced(area.getWidth() * 0.24f, 0.0f).withTop(area.getY() + 1.0f).withHeight(static_cast<float>(value) * step());
        const auto knob = area.reduced(area.getWidth() * 0.12f, 0.0f).withTop(shaft.getBottom()).withHeight(knobHeight);
        if (value > 0)
        {
            g.setColour(juce::Colour { 0xffc9c1b3 });
            g.fillRect(shaft);
            g.setColour(juce::Colour { 0xff3a342d });
            g.setFont(Theme::font(10.5f, true));
            for (int number = 1; number <= value; ++number)
            {
                const auto centre = knob.getY() - (static_cast<float>(number) - 0.5f) * step();
                g.drawText(juce::String(number), shaft.withY(centre - 7.0f).withHeight(14.0f), juce::Justification::centred);
                if (number < value)
                    g.fillRect(shaft.withY(knob.getY() - static_cast<float>(number) * step()).withHeight(1.0f).reduced(3.0f, 0.0f));
            }
        }
        const auto colour = knobColour(bar);
        g.setColour(colour);
        AmberTheme::fillRounded(g, knob, 4.0f);
        g.setColour(dragged == bar ? Theme::amber() : juce::Colours::white.withAlpha(0.22f));
        AmberTheme::strokeRounded(g, knob.reduced(0.5f), 4.0f, dragged == bar ? 1.6f : 1.0f);
        g.setColour(colour.getPerceivedBrightness() > 0.5f ? juce::Colour { 0xff1d1409 } : juce::Colour { 0xfff2eadf });
        g.setFont(Theme::font(13.0f, true));
        g.drawText(juce::String(value), knob, juce::Justification::centred);
    }
}

void DrawbarBank::mouseDown(const juce::MouseEvent& event)
{
    dragged = juce::jlimit(0, 8, static_cast<int>(static_cast<float>(event.x) * 9.0f / static_cast<float>(std::max(1, getWidth()))));
    mouseDrag(event);
    repaint();
}

void DrawbarBank::mouseDrag(const juce::MouseEvent& event)
{
    // The knob follows the mouse: its middle is where the pointer is.
    set(dragged, static_cast<int>(std::lround((static_cast<float>(event.y) - captionHeight - knobHeight * 0.5f) / step())));
}

void DrawbarBank::mouseWheelMove(const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel)
{
    const auto bar = juce::jlimit(0, 8, static_cast<int>(static_cast<float>(event.x) * 9.0f / static_cast<float>(std::max(1, getWidth()))));
    if (wheel.deltaY != 0.0f)
        set(bar, bars[static_cast<size_t>(bar)] + (wheel.deltaY < 0.0f ? 1 : -1));
}

OrganEditor::OrganEditor(daw::ArrangementController& c, const juce::Uuid& id) : controller(c), track(id)
{
    const auto* edited = controller.state().findTrack(track);
    const auto isOrgan = edited != nullptr && edited->hasInstrument() && edited->instrument->settings.getProperty("type").toString() == "organ";

    heading.setText(text("Hammond-Orgel") + (edited != nullptr ? " – " + edited->name : juce::String()), juce::dontSendNotification);
    heading.setFont(juce::FontOptions(18.0f, juce::Font::bold));
    heading.setColour(juce::Label::textColourId, Theme::amberBright());
    addAndMakeVisible(heading);
    summary.setText(text("Orgeltasten kennen keine Anschlagstärke – der Anschlag einer Note ist die andere Hand des Organisten: "
                         "leise Noten (unter 64) ziehen das leise Register, laute das volle, und ab 96 dreht der Leslie auf schnell. "
                         "Die automatische Orgelstimme spielt so die Strophe leise und den Refrain voll."),
                    juce::dontSendNotification);
    summary.setColour(juce::Label::textColourId, Theme::subduedText());
    summary.setJustificationType(juce::Justification::topLeft);
    summary.setMinimumHorizontalScale(1.0f);
    addAndMakeVisible(summary);

    const auto caption = [this](juce::Label& label, const juce::String& name, bool strong = false)
    {
        label.setText(name, juce::dontSendNotification);
        label.setColour(juce::Label::textColourId, strong ? Theme::text() : Theme::subduedText());
        if (strong)
            label.setFont(juce::FontOptions(14.0f, juce::Font::bold));
        addAndMakeVisible(label);
    };
    const auto choice = [this](juce::ComboBox& box, const juce::StringArray& items, const juce::String& tip)
    {
        box.addItemList(items, 1);
        box.setTooltip(tip);
        box.onChange = [this] { changed(); };
        addAndMakeVisible(box);
    };
    caption(presetLabel, text("Registrierung"));
    for (const auto& entry : Organ::presets())
        preset.addItem(text(entry.name), preset.getNumItems() + 1);
    preset.setTooltip(text("Fertige Einstellungen: das leise Register für die Strophe, das volle für den Refrain, dazu Percussion, Chorus und Zerre."));
    preset.onChange = [this]
    {
        if (const auto index = preset.getSelectedItemIndex(); juce::isPositiveAndBelow(index, static_cast<int>(Organ::presets().size())))
        {
            show(Organ::presets()[static_cast<size_t>(index)].settings);
            changed();
        }
    };
    addAndMakeVisible(preset);

    caption(softCaption, text("Leise – Strophe"), true);
    caption(fullCaption, text("Voll – Refrain"), true);
    for (auto* digits : { &softDigits, &fullDigits })
    {
        digits->setColour(juce::Label::textColourId, Theme::amber());
        digits->setJustificationType(juce::Justification::centredRight);
        digits->setFont(juce::FontOptions(14.0f, juce::Font::bold));
        addAndMakeVisible(*digits);
    }
    soft.onChange = full.onChange = [this] { changed(); };
    addAndMakeVisible(soft);
    addAndMakeVisible(full);

    const auto holdButton = [this](juce::TextButton& button, const juce::String& name, const juce::String& tip, int index)
    {
        button.setButtonText(name);
        button.setTooltip(tip);
        button.setTriggeredOnMouseDown(true);
        button.onStateChange = [this, &button, index] { hold(index, button.isDown()); };
        addAndMakeVisible(button);
    };
    holdButton(playSoft, text("Anspielen (halten)"), text("Hält einen Akkord mit leisem Anschlag: das leise Register, Leslie langsam."), 0);
    holdButton(playFull, text("Anspielen (halten)"), text("Hält einen Akkord mit lautem Anschlag: das volle Register, Leslie langsam."), 1);
    holdButton(playFast, text("… mit schnellem Leslie"), text("Hält einen Akkord mit Anschlag ab 96: das volle Register, der Leslie dreht hoch."), 2);
    sameAsFull.setButtonText(text("Wie voll"));
    sameAsFull.setTooltip(text("Übernimmt die Zugriegel des vollen Registers: dann ändert der Anschlag nur noch Lautstärke und Leslie."));
    sameAsFull.onClick = [this]
    {
        soft.setValues(full.values());
        changed();
    };
    addAndMakeVisible(sameAsFull);

    caption(percussionLabel, text("Percussion"));
    choice(percussion, { text("Aus"), text("2. Harmonische – hart, rockig"), text("3. Harmonische – glockig, Jazz") },
           text("Ein kurzer Anschlagton auf der ersten Taste nach einer Pause. Die zweite Harmonische ist die Wahl der Rockorganisten."));
    for (auto* toggle : { &percussionSoft, &percussionFast })
    {
        toggle->setColour(juce::ToggleButton::textColourId, Theme::text());
        toggle->setColour(juce::ToggleButton::tickColourId, Theme::amber());
        toggle->onClick = [this] { changed(); };
        addAndMakeVisible(*toggle);
    }
    percussionSoft.setButtonText(text("leise"));
    percussionFast.setButtonText(text("kurz"));
    caption(vibratoLabel, text("Vibrato / Chorus"));
    choice(vibrato, { text("Aus"), "V1", "C1", "V2", "C2", "V3", text("C3 – der klassische Chorus") },
           text("Das Scanner-Vibrato der Orgel. C3 macht den Klang breiter und – mit schnellem Leslie – wütender; Rock oft ganz ohne."));
    caption(rotaryLabel, text("Leslie"));
    choice(rotary, { text("Nach Anschlag – ab 96 schnell"), text("Steht"), text("Langsam"), text("Schnell") },
           text("Der rotierende Lautsprecher. Horn und Trommel brauchen ihre Zeit zum Hoch- und Herunterdrehen."));
    caption(driveLabel, text("Zerre"));
    choice(drive, { text("Clean"), text("Röhrenzerre"), text("Heiß") },
           text("Die Röhrenstufe vor dem Leslie. Mehr Zugriegel und mehr Tasten treiben sie stärker – Akkorde werden dichter und rauer. "
                "Eine andere Stufe startet die Orgel neu (kurze Unterbrechung)."));

    hint.setText(text("Zugriegel ziehen = lauter. Von links: 16' und 5⅓' (Tiefe und „Power“), 8' (Grundton), 4' (Durchsetzung neben Gitarren), "
                      "dann die Obertöne bis 1' (Schärfe). Für noch mehr Rock ein Verstärker-Modell in die Spur-Effekte setzen."),
                 juce::dontSendNotification);
    hint.setColour(juce::Label::textColourId, Theme::subduedText());
    hint.setFont(juce::FontOptions(12.5f));
    hint.setJustificationType(juce::Justification::topLeft);
    hint.setMinimumHorizontalScale(1.0f);
    addAndMakeVisible(hint);

    show(isOrgan ? Organ::settingsFrom(edited->instrument->settings) : Organ::settingsFrom(Organ::settingsFor(Organ::rockPresetId())));
    if (! isOrgan)
        for (auto* child : getChildren())
            if (child != &heading && child != &summary)
                child->setEnabled(false);
    setSize(700, 640);
}

OrganEditor::~OrganEditor()
{
    hold(holding, false);
}

Organ::Settings OrganEditor::shown() const
{
    Organ::Settings settings;
    settings.soft = soft.values();
    settings.drawbars = full.values();
    settings.percussion = percussion.getSelectedItemIndex() == 1 ? 2 : percussion.getSelectedItemIndex() == 2 ? 3 : 0;
    settings.percussionSoft = percussionSoft.getToggleState();
    settings.percussionFast = percussionFast.getToggleState();
    settings.vibrato = juce::jlimit(0, 6, vibrato.getSelectedItemIndex());
    settings.rotary = static_cast<Organ::Rotary>(juce::jlimit(0, 3, rotary.getSelectedItemIndex()));
    settings.drive = juce::jlimit(0, 2, drive.getSelectedItemIndex());
    return settings;
}

void OrganEditor::show(const Organ::Settings& settings)
{
    soft.setValues(settings.soft);
    full.setValues(settings.drawbars);
    softDigits.setText(Organ::drawbarLabel(settings.soft), juce::dontSendNotification);
    fullDigits.setText(Organ::drawbarLabel(settings.drawbars), juce::dontSendNotification);
    percussion.setSelectedItemIndex(settings.percussion == 2 ? 1 : settings.percussion == 3 ? 2 : 0, juce::dontSendNotification);
    percussionSoft.setToggleState(settings.percussionSoft, juce::dontSendNotification);
    percussionFast.setToggleState(settings.percussionFast, juce::dontSendNotification);
    percussionSoft.setEnabled(settings.percussion != 0);
    percussionFast.setEnabled(settings.percussion != 0);
    vibrato.setSelectedItemIndex(settings.vibrato, juce::dontSendNotification);
    rotary.setSelectedItemIndex(static_cast<int>(settings.rotary), juce::dontSendNotification);
    drive.setSelectedItemIndex(settings.drive, juce::dontSendNotification);
    const auto id = Organ::presetIdOf(settings);
    preset.setSelectedId(0, juce::dontSendNotification);
    preset.setText(text("Eigene Einstellung"), juce::dontSendNotification);
    for (size_t index = 0; index < Organ::presets().size(); ++index)
        if (id == Organ::presets()[index].id)
            preset.setSelectedItemIndex(static_cast<int>(index), juce::dontSendNotification);
}

void OrganEditor::changed()
{
    const auto settings = shown();
    show(settings); // the digits, the name of the registration
    controller.setOrganSettings(track, settings);
}

void OrganEditor::hold(int button, bool down)
{
    if (down == (holding == button) || button < 0)
        return;
    if (holding >= 0)
        for (const auto note : auditionChord)
            controller.previewNote(track, note, 0);
    holding = down ? button : -1;
    if (down)
        for (const auto note : auditionChord)
            controller.previewNote(track, note, auditionVelocities[button]);
}

void OrganEditor::paint(juce::Graphics& g)
{
    g.fillAll(Theme::surface());
}

void OrganEditor::resized()
{
    auto area = getLocalBounds().reduced(22, 18);
    heading.setBounds(area.removeFromTop(28));
    summary.setBounds(area.removeFromTop(56));
    area.removeFromTop(6);
    auto row = area.removeFromTop(30);
    presetLabel.setBounds(row.removeFromLeft(120));
    preset.setBounds(row);
    area.removeFromTop(14);

    auto banks = area.removeFromTop(268);
    const auto gap = 24;
    auto left = banks.removeFromLeft((banks.getWidth() - gap) / 2);
    banks.removeFromLeft(gap);
    const auto bank = [](juce::Rectangle<int> space, juce::Label& name, juce::Label& digits, DrawbarBank& drawbars)
    {
        auto top = space.removeFromTop(24);
        digits.setBounds(top.removeFromRight(120));
        name.setBounds(top);
        space.removeFromTop(2);
        auto buttons = space.removeFromBottom(30);
        space.removeFromBottom(8);
        drawbars.setBounds(space);
        return buttons;
    };
    auto softButtons = bank(left, softCaption, softDigits, soft);
    playSoft.setBounds(softButtons.removeFromLeft(softButtons.getWidth() / 2 - 4));
    softButtons.removeFromLeft(8);
    sameAsFull.setBounds(softButtons);
    auto fullButtons = bank(banks, fullCaption, fullDigits, full);
    playFull.setBounds(fullButtons.removeFromLeft(fullButtons.getWidth() / 2 - 4));
    fullButtons.removeFromLeft(8);
    playFast.setBounds(fullButtons);
    area.removeFromTop(16);

    const auto line = [&area](juce::Label& label, juce::ComboBox& box)
    {
        auto space = area.removeFromTop(30);
        area.removeFromTop(8);
        label.setBounds(space.removeFromLeft(120));
        box.setBounds(space.removeFromLeft(300));
        return space;
    };
    auto extra = line(percussionLabel, percussion);
    extra.removeFromLeft(14);
    percussionSoft.setBounds(extra.removeFromLeft(80));
    percussionFast.setBounds(extra.removeFromLeft(80));
    line(vibratoLabel, vibrato);
    line(rotaryLabel, rotary);
    line(driveLabel, drive);
    area.removeFromTop(2);
    hint.setBounds(area);
}
} // namespace nam::ui
