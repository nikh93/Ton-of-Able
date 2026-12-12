#include "JamTrackPanel.h"

#include "daw/Accompaniment.h"
#include "daw/DawText.h"
#include "daw/DrumStyles.h"
#include "daw/Organ.h"
#include "ui/components/AmberTheme.h"

namespace nam::ui
{
using daw::text;
using Theme = AmberTheme;
using Layer = daw::AccompanimentStyle::Layer;

namespace
{
constexpr int panelWidth = 640, margin = 22, rowHeight = 46, optionHeight = 30, optionGap = 8, labelWidth = 120;

/** "Rock – 88 8000 000 …" -> "Rock". */
juce::String shortName(const juce::String& name)
{
    return name.upToFirstOccurrenceOf(juce::String::fromUTF8(" \xe2\x80\x93 "), false, false);
}

juce::String dot()
{
    return juce::String::fromUTF8(" \xc2\xb7 ");
}
} // namespace

/** The rolled song at a glance: its dynamics as a curve over the parts, below it the chords of each part. */
class JamTrackPanel::Preview final : public juce::Component, public juce::SettableTooltipClient
{
public:
    void setSong(const std::vector<daw::ChordSection>& parts)
    {
        sections = parts;
        juce::String words;
        for (const auto& section : sections)
            words << (words.isNotEmpty() ? "\n" : "") << section.name << ": " << section.text;
        setDescription(words);
        repaint();
    }

    void paint(juce::Graphics& g) override
    {
        g.setColour(Theme::well());
        AmberTheme::fillRounded(g, getLocalBounds().toFloat(), 5.0f);
        if (sections.empty())
            return;
        auto area = getLocalBounds().reduced(10, 7);
        auto curve = area.removeFromTop(58).toFloat();
        const auto names = curve.removeFromBottom(14.0f);
        const auto first = sections.front().firstBar;
        auto end = first;
        for (const auto& section : sections)
            end = std::max(end, section.firstBar + section.bars);
        const auto xOf = [&](int bar) { return curve.getX() + curve.getWidth() * static_cast<float>(bar - first) / static_cast<float>(std::max(1, end - first)); };
        const auto yOf = [&](float level) { return curve.getBottom() - 2.0f - level * (curve.getHeight() - 4.0f); };
        const auto dynamic = std::any_of(sections.begin(), sections.end(), [](const daw::ChordSection& s) { return s.hasLevel(); });
        juce::Path line, fill;
        for (size_t index = 0; index < sections.size(); ++index)
        {
            const auto& section = sections[index];
            const auto left = xOf(section.firstBar), right = xOf(section.firstBar + section.bars);
            const auto from = section.hasLevel() ? section.level : 0.6f, to = section.hasLevel() ? section.endLevel() : 0.6f;
            if (index == 0)
            {
                line.startNewSubPath(left, yOf(from));
                fill.startNewSubPath(left, curve.getBottom());
                fill.lineTo(left, yOf(from));
            }
            else
            {
                line.lineTo(left, yOf(from));
                fill.lineTo(left, yOf(from));
            }
            line.lineTo(right, yOf(to));
            fill.lineTo(right, yOf(to));
            if (index > 0)
            {
                g.setColour(Theme::outline());
                g.drawVerticalLine(juce::roundToInt(left), curve.getY(), names.getBottom());
            }
            g.setColour(Theme::subduedText());
            g.setFont(juce::FontOptions(10.5f));
            g.drawText(section.name, juce::Rectangle<float>(left + 3.0f, names.getY(), right - left - 4.0f, names.getHeight()), juce::Justification::centredLeft, true);
        }
        fill.lineTo(xOf(end), curve.getBottom());
        fill.closeSubPath();
        g.setColour((dynamic ? Theme::amber() : Theme::subduedText()).withAlpha(0.2f));
        g.fillPath(fill);
        g.setColour(dynamic ? Theme::amberBright() : Theme::faintText());
        g.strokePath(line, juce::PathStrokeType(1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        area.removeFromTop(6);
        // The chords, part by part; long songs in two columns.
        const auto columns = sections.size() > 6 ? 2 : 1;
        const auto perColumn = (static_cast<int>(sections.size()) + columns - 1) / columns;
        const auto columnWidth = area.getWidth() / columns;
        g.setFont(juce::FontOptions(12.0f));
        for (size_t index = 0; index < sections.size(); ++index)
        {
            const auto column = static_cast<int>(index) / perColumn, row = static_cast<int>(index) % perColumn;
            auto cell = juce::Rectangle<int>(area.getX() + column * columnWidth, area.getY() + row * 16, columnWidth - 8, 16);
            g.setColour(Theme::subduedText());
            g.drawText(sections[index].name, cell.removeFromLeft(82), juce::Justification::centredLeft, true);
            g.setColour(Theme::text());
            g.drawFittedText(sections[index].text, cell, juce::Justification::centredLeft, 1, 0.6f);
        }
    }

private:
    std::vector<daw::ChordSection> sections;
};

/** "Anpassen" with a chevron: opens and closes the options of a block. */
class JamTrackPanel::Disclosure final : public juce::Button
{
public:
    Disclosure() : Button({})
    {
        setClickingTogglesState(true);
        setHasFocusOutline(true);
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
    }

    void paintButton(juce::Graphics& g, bool over, bool) override
    {
        const auto area = getLocalBounds().toFloat();
        g.setColour(getToggleState() ? Theme::amberBright() : over || hasKeyboardFocus(true) ? Theme::text() : Theme::subduedText());
        g.setFont(Theme::font(13.0f));
        g.drawText(getButtonText(), area.withTrimmedRight(20.0f), juce::Justification::centredRight);
        const auto centre = juce::Point<float>(area.getRight() - 9.0f, area.getCentreY());
        const auto tip = getToggleState() ? -2.5f : 2.5f;
        juce::Path chevron;
        chevron.startNewSubPath(centre.x - 4.5f, centre.y - tip);
        chevron.lineTo(centre.x, centre.y + tip);
        chevron.lineTo(centre.x + 4.5f, centre.y - tip);
        g.strokePath(chevron, juce::PathStrokeType(1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
};

/** One building block: switch and name, what will be made, and its options, closed at first. */
class JamTrackPanel::Row final : public juce::Component
{
public:
    Row(const juce::String& name, const juce::String& tip)
    {
        toggle.setButtonText(name);
        toggle.setTooltip(tip);
        toggle.setTitle(name);
        toggle.setDescription(tip);
        toggle.setHasFocusOutline(true);
        toggle.setColour(juce::ToggleButton::textColourId, Theme::text());
        toggle.setColour(juce::ToggleButton::tickColourId, Theme::amber());
        addAndMakeVisible(toggle);
        summary.setFont(juce::FontOptions(13.0f));
        summary.setMinimumHorizontalScale(0.85f);
        summary.setInterceptsMouseClicks(false, false);
        addAndMakeVisible(summary);
        more.setButtonText(text("Anpassen"));
        more.setTitle(name + text(" anpassen"));
        more.setTooltip(text("Zeigt die Einstellungen dieses Bausteins."));
        addChildComponent(more);
    }

    /** An option of the block: a name and its control; without a name the control takes the whole line. */
    void addOption(const juce::String& name, juce::Component& control, int height = optionHeight)
    {
        auto label = std::make_unique<juce::Label>();
        label->setText(name, juce::dontSendNotification);
        label->setColour(juce::Label::textColourId, Theme::subduedText());
        label->setFont(juce::FontOptions(13.0f));
        addChildComponent(*label);
        addChildComponent(control);
        control.setTitle(toggle.getButtonText() + ": " + (name.isNotEmpty() ? name : control.getName()));
        control.setHasFocusOutline(true);
        options.push_back({ std::move(label), &control, height });
        more.setVisible(true);
    }

    [[nodiscard]] int wantedHeight() const
    {
        auto height = rowHeight;
        if (opened)
        {
            for (const auto& option : options)
                height += option.height + optionGap;
            height += 6;
        }
        return height;
    }

    void setOpened(bool shouldBeOpen)
    {
        opened = shouldBeOpen && ! options.empty();
        more.setToggleState(opened, juce::dontSendNotification);
        for (auto& option : options)
        {
            option.label->setVisible(opened);
            option.control->setVisible(opened);
        }
        resized();
        repaint();
    }

    void setSummary(const juce::String& words, bool active)
    {
        summary.setText(words, juce::dontSendNotification);
        summary.setColour(juce::Label::textColourId, active ? Theme::subduedText() : Theme::faintText());
        // The options of a block that is switched off cannot be used, but stay readable.
        for (auto& option : options)
            option.control->setEnabled(active);
    }

    void paint(juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat().reduced(0.5f);
        g.setColour(opened ? Theme::surfaceRaised() : Theme::surfaceRaised().withAlpha(0.55f));
        AmberTheme::fillRounded(g, area, 7.0f);
        g.setColour(opened ? Theme::amber().withAlpha(0.45f) : Theme::outline());
        AmberTheme::strokeRounded(g, area, 7.0f, 1.0f);
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced(12, 0);
        auto top = area.removeFromTop(rowHeight);
        if (more.isVisible())
            more.setBounds(top.removeFromRight(104).reduced(0, 8));
        toggle.setBounds(top.removeFromLeft(196).reduced(0, 8));
        summary.setBounds(top.reduced(4, 0));
        area.removeFromLeft(34);
        for (auto& option : options)
        {
            auto line = area.removeFromTop(option.height);
            area.removeFromTop(optionGap);
            if (option.label->getText().isNotEmpty())
                option.label->setBounds(line.removeFromLeft(labelWidth));
            option.control->setBounds(line);
        }
    }

    juce::ToggleButton toggle;
    juce::Label summary;
    Disclosure more;

private:
    struct Option
    {
        std::unique_ptr<juce::Label> label;
        juce::Component* control;
        int height;
    };
    std::vector<Option> options;
    bool opened = false;
};

JamTrackPanel::JamTrackPanel(daw::ArrangementController& c, std::function<juce::ValueTree()> effect, std::function<juce::ValueTree(int)> guitar)
    : controller(c), spaceEffect(std::move(effect)), guitarSound(std::move(guitar))
{
    // What is there already: it is kept, and not made a second time unless asked for.
    const auto& state = controller.state();
    hadChords = ! state.chords.empty();
    for (const auto& track : state.tracks)
    {
        emptyProject = emptyProject && track.clips.empty();
        if (track.drums && ! track.clips.empty() && ! hadDrums)
        {
            hadDrums = true;
            drumTrack = track.id;
            if (track.drumFollow)
                drumVariant = track.drumFollow->variant;
        }
        if (track.accompaniment)
            switch (track.accompaniment->style.layer)
            {
                case Layer::rockBass: exists[rockBass] = true; break;
                case Layer::guitar: exists[guitars] = true; break;
                case Layer::organ: exists[organ] = true; break;
                case Layer::pad: exists[pad] = true; break;
                case Layer::bass: exists[subBass] = true; break;
                case Layer::shimmer: exists[shimmer] = true; break;
            }
    }
    exists[drums] = hadDrums;

    heading.setText(text("Jam-Track erstellen"), juce::dontSendNotification);
    heading.setFont(juce::FontOptions(19.0f, juce::Font::bold));
    heading.setColour(juce::Label::textColourId, Theme::amberBright());
    addAndMakeVisible(heading);
    intro.setText(text("Wähle, wie viel entstehen soll. Alles Weitere ist sinnvoll voreingestellt und lässt sich später ändern."), juce::dontSendNotification);
    intro.setColour(juce::Label::textColourId, Theme::subduedText());
    intro.setFont(juce::FontOptions(13.5f));
    addAndMakeVisible(intro);

    const auto caption = [this](juce::Label& label, const juce::String& name)
    {
        label.setText(name, juce::dontSendNotification);
        label.setColour(juce::Label::textColourId, Theme::subduedText());
        label.setFont(juce::FontOptions(13.5f));
        addAndMakeVisible(label);
    };
    const auto choice = [this](juce::ComboBox& box, const juce::StringArray& items, int selected, const juce::String& name, const juce::String& tip)
    {
        box.addItemList(items, 1);
        box.setSelectedItemIndex(selected, juce::dontSendNotification);
        box.setName(name);
        box.setTooltip(tip);
        box.onChange = [this] { refresh(); };
    };

    caption(styleLabel, text("Stil"));
    choice(style, { text("Rock-Band – Gitarren über Verstärker-Modelle, Bass, Schlagzeug, Orgel"), text("Sphärisch – Synth-Flächen, Sub-Bass, Shimmer") }, 0,
           text("Stil"), text("Der Stil bestimmt, welche Instrumente die Akkorde spielen."));
    style.setTitle(text("Stil"));
    style.setHasFocusOutline(true);
    style.onChange = [this] { styleChanged(); };
    addAndMakeVisible(style);
    caption(tempoLabel, text("Tempo"));
    tempo.setRange(40.0, 240.0, 1.0);
    tempo.setTextValueSuffix(" BPM");
    tempo.setTitle(text("Tempo"));
    tempo.setTooltip(text("Das Tempo des Projekts. In einem leeren Projekt schlägt der Stil eines vor."));
    tempo.setValue(emptyProject ? 120.0 : std::round(state.bpm), juce::dontSendNotification);
    tempo.onValueChange = [this]
    {
        tempoTouched = true;
        refresh();
    };
    addAndMakeVisible(tempo);

    caption(scopeLabel, text("Umfang"));
    for (int index = 0; index < 3; ++index)
    {
        auto& button = scopes[index];
        button.setClickingTogglesState(true);
        button.setRadioGroupId(71);
        button.setHasFocusOutline(true);
        button.setConnectedEdges((index > 0 ? juce::Button::ConnectedOnLeft : 0) | (index < 2 ? juce::Button::ConnectedOnRight : 0));
        button.setColour(juce::TextButton::buttonOnColourId, Theme::amber());
        button.setColour(juce::TextButton::textColourOnId, Theme::onText());
        button.onClick = [this, index] { if (scopes[index].getToggleState()) applyScope(index); };
        addAndMakeVisible(button);
    }
    scopes[0].setButtonText(text("Nur Akkorde"));
    scopes[0].setTooltip(text("Würfelt nur eine Akkordfolge in die Akkordleiste – zum Üben oder als Grundlage für eigene Spuren."));
    scopes[1].setButtonText(text("Akkorde + Schlagzeug"));
    scopes[1].setTooltip(text("Akkordfolge und eine Drum-Spur, die ihren Songteilen folgt."));

    const auto row = [this](Block block, const juce::String& name, const juce::String& tip)
    {
        rows[block] = std::make_unique<Row>(name, tip);
        rows[block]->toggle.onClick = [this] { refresh(); };
        rows[block]->more.onClick = [this, block] { open(rows[block]->more.getToggleState() ? block : -1); };
        addChildComponent(*rows[block]);
    };
    row(chords, text("Akkordfolge würfeln"), text("Schreibt eine neue Akkordfolge mit Songteilen (A, A', B …) in die Akkordleiste. Aus: die Akkordleiste bleibt, wie sie ist."));
    row(drums, text("Schlagzeug"), text("Eine Drum-Spur, die den Songteilen folgt: Grooves für Strophe und Refrain, Fills und Crashs an den Übergängen, menschlich gespielt."));
    row(rockBass, text("E-Bass"), text("Plektrum-Bass, der mit der Bassdrum der Drum-Spur spielt."));
    row(guitars, text("Rhythmusgitarren"), text("Powerchords, zweimal verschieden eingespielt und hart links/rechts verteilt; jede Spur läuft durch ihr eigenes Verstärker-Modell mit Box."));
    row(organ, text("Hammond-Orgel"), text("Tonrad-Orgel mit Leslie: leise liegend, lauter mit rhythmischen Stabs, Refrain voll mit Glissando und schnellem Leslie."));
    row(pad, text("Pad"), text("Liegende Flächen: volle Akkorde in offener Lage, gemeinsame Töne klingen weiter."));
    row(subBass, text("Sub-Bass"), text("Grundton oder Slash-Bass tief, weicher Sub-Klang."));
    row(shimmer, text("Shimmer"), text("Glitzer-Arpeggio zwei Oktaven höher, jede Note klingt nach."));
    row(space, text("Raum"), text("Schickt die Flächen in eine Return-Spur „Atmo-Hall“."));

    // Chords: key, scale, length, and the progression itself to look at and roll again.
    juce::StringArray tonics { text("Zufall") }, modes { text("Zufall") };
    for (int pitch = 0; pitch < 12; ++pitch)
        tonics.add(daw::harmony::noteName(pitch, { pitch, daw::harmony::Mode::ionian }));
    for (int index = 0; index < daw::harmony::numModes; ++index)
        modes.add(daw::harmony::modeName(static_cast<daw::harmony::Mode>(index)));
    choice(tonic, tonics, 0, text("Grundton"), text("Der Grundton der Tonart, oder dem Zufall überlassen."));
    choice(mode, modes, 0, text("Tonleiter"), text("Dur, Moll oder eine der Kirchentonarten, oder dem Zufall überlassen."));
    choice(length, { text("8 Takte – Strophe, Refrain"), text("16 Takte – Strophe, Refrain"), text("24 Takte – mit Pre-Chorus und Outro"),
                     text("32 Takte – Intro, Strophe, Pre-Chorus, Refrain, Bridge, Refrain"), text("48 Takte – ganzer Song mit zwei Strophen"),
                     text("64 Takte – langer Song mit Bridge") }, 3,
           text("Länge"), text("Wie viele Takte der Song füllt, ab Takt 1. Je länger, desto mehr Teile: Intro, Pre-Chorus, Bridge, zweite Strophe, Outro."));
    for (auto* box : { &tonic, &mode, &length })
        box->onChange = [this] { rollChords(); };
    choice(dynamics, { text("Song-Bogen – Strophe leiser, Steigerung, Refrain voll"), text("Steigerung – baut sich bis zum Schluss auf"),
                       text("Laut/leise – ruhige Strophen, volle Refrains"), text("Ohne – jeder Teil gleichbleibend") }, 0,
           text("Dynamik"), text("Der Verlauf von leise nach laut über den Song. Alle erzeugten Spuren folgen ihm: Das Schlagzeug baut auf, "
                                 "Gitarren und Bass setzen ein, halten sich zurück oder spielen aus, die Orgel zieht Register. "
                                 "Später in der Akkordleiste per Rechtsklick änderbar."));
    dynamics.onChange = [this]
    {
        static const daw::harmony::Dynamics shapes[] { daw::harmony::Dynamics::arc, daw::harmony::Dynamics::build, daw::harmony::Dynamics::wave, daw::harmony::Dynamics::none };
        daw::harmony::setDynamics(rolled.sections, shapes[juce::jlimit(0, 3, dynamics.getSelectedItemIndex())]);
        refresh();
    };
    roll.setButtonText(text("Neu würfeln"));
    roll.setName(text("Neu würfeln"));
    roll.setTooltip(text("Eine andere Akkordfolge mit denselben Vorgaben."));
    roll.onClick = [this] { rollChords(); };
    progression = std::make_unique<Preview>();
    progression->setName(text("Songteile, Dynamik und Akkorde"));
    progression->setTooltip(text("Oben der Dynamikverlauf über die Songteile, darunter die Akkorde jedes Teils."));
    rows[chords]->addOption(text("Grundton"), tonic);
    rows[chords]->addOption(text("Tonleiter"), mode);
    rows[chords]->addOption(text("Länge"), length);
    rows[chords]->addOption(text("Dynamik"), dynamics);
    rows[chords]->addOption({}, *progression, 178);
    rows[chords]->addOption({}, roll);

    choice(genre, daw::grooves::genres(), 0, text("Groove"), text("Der Stil der Schlagzeug-Grooves. Rock passt zu den Gitarren: geschlossene HiHat zur Strophe, Ride zum Refrain."));
    rows[drums]->addOption(text("Groove"), genre);
    drumRoll.setButtonText(text("Andere Variante würfeln"));
    drumRoll.setName(text("Andere Variante würfeln"));
    drumRoll.setTooltip(text("Andere Grooves und Fills desselben Stils. Die gewählte Variante bleibt, wenn das Schlagzeug später den Songteilen folgt. "
                             "Im Stil Rock bestimmen die Songteile den Groove; dort ändern sich vor allem die Fills."));
    drumRoll.onClick = [this] { ++drumVariant; refresh(); };
    rows[drums]->addOption({}, drumRoll);

    choice(guitarRhythm, { text("Durchgehend gedämpft (Palm Mutes)"), text("Nach Songteil: Strophe gedämpft, Refrain offen"), text("Durchgehend offen") }, 1,
           text("Spielweise"), text("Ob die Gitarren die Saiten abdämpfen oder offen anschlagen."));
    choice(riff, daw::accompaniment::riffNames(), daw::ArrangementController::RockRequest {}.riff, text("Riff"),
           text("Der Rhythmus der Strophe; Refrain und weitere Teile bekommen ein dazu passendes Muster."));
    rows[guitars]->addOption(text("Spielweise"), guitarRhythm);
    rows[guitars]->addOption(text("Riff"), riff);

    juce::StringArray registrations;
    for (const auto& preset : daw::Organ::presets())
        registrations.add(text(preset.name));
    choice(registration, registrations, 0, text("Registrierung"), text("Zugriegel, Percussion, Chorus und Zerre der Orgel. Später am Instrument-Knopf der Spur änderbar."));
    rows[organ]->addOption(text("Registrierung"), registration);

    choice(padRange, { text("Tief"), text("Mittel"), text("Hoch") }, 1, text("Lage"), text("Wie hoch die Flächen liegen."));
    choice(padColour, { text("Wie notiert"), text("Dezent (add9)"), text("Reich (7, 9, 11, 13)") }, 1, text("Farben"), text("Zusätzliche Töne in den Akkorden."));
    swell.setButtonText(text("Swell – schwillt bei jedem Akkord langsam an"));
    swell.setName(text("Swell"));
    swell.setColour(juce::ToggleButton::textColourId, Theme::text());
    swell.setColour(juce::ToggleButton::tickColourId, Theme::amber());
    swell.onClick = [this] { refresh(); };
    rows[pad]->addOption(text("Lage"), padRange);
    rows[pad]->addOption(text("Farben"), padColour);
    rows[pad]->addOption({}, swell);
    choice(shimmerRhythm, { text("Viertel"), text("Achtel"), text("Sechzehntel") }, 1, text("Rhythmus"), text("Wie schnell das Arpeggio läuft."));
    rows[shimmer]->addOption(text("Rhythmus"), shimmerRhythm);

    result.setColour(juce::Label::textColourId, Theme::subduedText());
    result.setFont(juce::FontOptions(13.0f));
    result.setJustificationType(juce::Justification::centredLeft);
    result.setMinimumHorizontalScale(0.85f);
    addAndMakeVisible(result);
    ok.setButtonText(text("Erzeugen"));
    ok.setColour(juce::TextButton::buttonColourId, Theme::amber());
    ok.setColour(juce::TextButton::textColourOffId, Theme::onText());
    ok.addShortcut(juce::KeyPress(juce::KeyPress::returnKey));
    ok.onClick = [this] { create(); };
    cancel.setButtonText(text("Abbrechen"));
    cancel.addShortcut(juce::KeyPress(juce::KeyPress::escapeKey));
    cancel.onClick = [this] { if (onDone) onDone(); };
    for (auto* button : { &ok, &cancel })
    {
        button->setHasFocusOutline(true);
        addAndMakeVisible(*button);
    }

    setTitle(text("Jam-Track erstellen"));
    setFocusContainerType(FocusContainerType::keyboardFocusContainer);
    rollChords();
    show(0, 2, -1);
}

JamTrackPanel::~JamTrackPanel() = default;

int JamTrackPanel::chordBars() const
{
    static const int bars[] { 8, 16, 24, 32, 48, 64 };
    return bars[juce::jlimit(0, 5, length.getSelectedItemIndex())];
}

bool JamTrackPanel::visible(Block block) const
{
    if (! edited.isNull())
        return block == editedBlock;
    if (block == chords || block == drums)
        return true;
    return rock() ? block == rockBass || block == guitars || block == organ : block == pad || block == subBass || block == shimmer || block == space;
}

bool JamTrackPanel::on(Block block) const
{
    return visible(block) && rows[block]->toggle.getToggleState();
}

std::array<bool, JamTrackPanel::numBlocks> JamTrackPanel::scopeBlocks(int scope) const
{
    std::array<bool, numBlocks> wanted {};
    // Chords that stand in the lead sheet are kept, unless only chords are asked for.
    wanted[chords] = scope == 0 || ! hadChords;
    if (scope == 1)
        wanted[drums] = true;
    if (scope == 2)
    {
        // What is there already is not made a second time; the organ is an extra.
        wanted[drums] = rock() && ! exists[drums];
        wanted[rockBass] = rock() && ! exists[rockBass];
        wanted[guitars] = rock() && ! exists[guitars];
        wanted[pad] = ! rock() && ! exists[pad];
        wanted[subBass] = ! rock() && ! exists[subBass];
        wanted[shimmer] = ! rock() && ! exists[shimmer];
        wanted[space] = ! rock();
    }
    return wanted;
}

void JamTrackPanel::applyScope(int scope)
{
    const auto wanted = scopeBlocks(scope);
    for (int block = 0; block < numBlocks; ++block)
        rows[static_cast<size_t>(block)]->toggle.setToggleState(wanted[static_cast<size_t>(block)], juce::dontSendNotification);
    refresh();
}

void JamTrackPanel::show(int styleIndex, int scope, int openBlock)
{
    style.setSelectedItemIndex(styleIndex, juce::dontSendNotification);
    scopes[2].setButtonText(rock() ? text("Ganze Band") : text("Alle Flächen"));
    scopes[2].setTooltip(rock() ? text("Akkordfolge, Schlagzeug, E-Bass und gedoppelte Rhythmusgitarren; die Orgel lässt sich dazuschalten.")
                                : text("Akkordfolge, Pad, Sub-Bass und Shimmer im gemeinsamen Hall; Schlagzeug lässt sich dazuschalten."));
    genre.setSelectedItemIndex(rock() ? 0 : std::max(0, daw::grooves::genres().indexOf("Ballade")), juce::dontSendNotification);
    opened = openBlock;
    applyScope(scope);
}

void JamTrackPanel::showOnly(Block block)
{
    for (int index = 0; index < numBlocks; ++index)
        rows[static_cast<size_t>(index)]->toggle.setToggleState(index == block, juce::dontSendNotification);
    opened = block;
    refresh();
}

void JamTrackPanel::editTrack(const juce::Uuid& trackId)
{
    const auto* track = controller.state().findTrack(trackId);
    if (track == nullptr || ! (track->drums || track->accompaniment))
        return;
    auto rockStyle = true;
    if (track->drums)
    {
        editedBlock = drums;
        drumTrack = trackId;
        exists[drums] = true;
        if (track->drumFollow)
        {
            genre.setSelectedItemIndex(std::max(0, daw::grooves::genres().indexOf(track->drumFollow->genre)), juce::dontSendNotification);
            drumVariant = track->drumFollow->variant;
        }
    }
    else
    {
        const auto& look = track->accompaniment->style;
        switch (look.layer)
        {
            case Layer::rockBass: editedBlock = rockBass; break;
            case Layer::guitar: editedBlock = guitars; break;
            case Layer::organ: editedBlock = organ; break;
            case Layer::pad: editedBlock = pad; rockStyle = false; break;
            case Layer::bass: editedBlock = subBass; rockStyle = false; break;
            case Layer::shimmer: editedBlock = shimmer; rockStyle = false; break;
        }
        guitarRhythm.setSelectedItemIndex(juce::jlimit(0, 2, look.rhythm), juce::dontSendNotification);
        riff.setSelectedItemIndex(juce::jlimit(0, riff.getNumItems() - 1, look.riff), juce::dontSendNotification);
        padRange.setSelectedItemIndex(juce::jlimit(0, 2, look.range), juce::dontSendNotification);
        padColour.setSelectedItemIndex(juce::jlimit(0, 2, look.colour), juce::dontSendNotification);
        shimmerRhythm.setSelectedItemIndex(juce::jlimit(0, 2, look.rhythm), juce::dontSendNotification);
    }
    edited = trackId;
    style.setSelectedItemIndex(rockStyle ? 0 : 1, juce::dontSendNotification);
    heading.setText(text("Stil ändern: ") + track->name, juce::dontSendNotification);
    intro.setText(track->drums ? text("Das Schlagzeug folgt den Songteilen und ihrer Dynamik. „Übernehmen“ spielt die Spur neu ein.")
                               : text("Die Spur folgt den Akkorden. „Übernehmen“ erzeugt sie mit diesen Einstellungen neu."), juce::dontSendNotification);
    for (auto* component : std::initializer_list<juce::Component*> { &styleLabel, &style, &tempoLabel, &tempo, &scopeLabel, &scopes[0], &scopes[1], &scopes[2] })
        component->setVisible(false);
    // What the track is cannot be switched off here; the pad's swell is a choice of its instrument.
    rows[static_cast<size_t>(editedBlock)]->toggle.setInterceptsMouseClicks(false, false);
    ok.setButtonText(text("Übernehmen"));
    setTitle(text("Stil ändern"));
    showOnly(editedBlock);
}

void JamTrackPanel::styleChanged()
{
    // The same amount in the other style.
    auto scope = 2;
    for (int index = 0; index < 3; ++index)
        if (scopes[index].getToggleState())
            scope = index;
    show(style.getSelectedItemIndex(), scope, -1);
}

void JamTrackPanel::rollChords()
{
    const auto tonicChoice = tonic.getSelectedItemIndex(), modeChoice = mode.getSelectedItemIndex();
    static const daw::harmony::Dynamics shapes[] { daw::harmony::Dynamics::arc, daw::harmony::Dynamics::build, daw::harmony::Dynamics::wave, daw::harmony::Dynamics::none };
    daw::harmony::AutoOptions options;
    if (tonicChoice >= 1)
        options.tonic = tonicChoice - 1;
    if (modeChoice >= 1)
        options.mode = static_cast<daw::harmony::Mode>(modeChoice - 1);
    options.dynamics = shapes[juce::jlimit(0, 3, dynamics.getSelectedItemIndex())];
    rolled = daw::harmony::autoFill(0, chordBars(), random, options);
    if (rows[chords] != nullptr)
        refresh();
}

void JamTrackPanel::open(int block)
{
    opened = block;
    refresh();
}

daw::ArrangementController::JamRequest JamTrackPanel::request() const
{
    daw::ArrangementController::JamRequest wanted;
    if (on(chords))
        wanted.chordSections = rolled.sections;
    if (std::abs(tempo.getValue() - controller.state().bpm) > 0.01)
        wanted.bpm = tempo.getValue();
    auto& band = wanted.rock;
    band.drums = on(drums);
    band.drumGenre = genre.getText();
    if (band.drums && exists[drums])
        band.drumTrack = drumTrack; // not a second drum track
    band.drumVariant = drumVariant;
    band.bass = on(rockBass);
    band.guitars = on(guitars);
    band.organ = on(organ);
    band.rhythm = std::max(0, guitarRhythm.getSelectedItemIndex());
    band.riff = std::max(0, riff.getSelectedItemIndex());
    if (const auto index = registration.getSelectedItemIndex(); juce::isPositiveAndBelow(index, static_cast<int>(daw::Organ::presets().size())))
        band.organPreset = daw::Organ::presets()[static_cast<size_t>(index)].id;
    wanted.band = band.drums || band.bass || band.guitars || band.organ;
    const auto layer = [&](Layer kind)
    {
        daw::AccompanimentStyle look;
        look.layer = kind;
        look.range = std::max(0, padRange.getSelectedItemIndex());
        look.colour = std::max(0, padColour.getSelectedItemIndex());
        look.rhythm = std::max(0, shimmerRhythm.getSelectedItemIndex());
        wanted.layers.layers.push_back(look);
    };
    if (on(pad)) layer(Layer::pad);
    if (on(subBass)) layer(Layer::bass);
    if (on(shimmer)) layer(Layer::shimmer);
    wanted.layers.swell = swell.getToggleState();
    wanted.layers.space = on(space);
    return wanted;
}

void JamTrackPanel::refresh()
{
    // Which step of "how much" the switches are, if any.
    for (int index = 0; index < 3; ++index)
    {
        const auto wanted = scopeBlocks(index);
        auto same = true;
        for (int block = 0; block < numBlocks; ++block)
            same = same && (! visible(static_cast<Block>(block)) || wanted[static_cast<size_t>(block)] == rows[static_cast<size_t>(block)]->toggle.getToggleState());
        scopes[index].setToggleState(same, juce::dontSendNotification);
    }

    const auto again = [this](Block block, const juce::String& words) { return exists[block] && ! on(block) ? text("Schon vorhanden – bleibt, wie es ist") : words; };
    const auto chordCount = static_cast<int>(controller.state().chords.size());
    const auto bars = chordBars();
    rows[chords]->setSummary(on(chords) ? daw::harmony::keyName(rolled.key) + dot() + juce::String(bars) + text(" Takte") + dot() + shortName(dynamics.getText())
                                              + (hadChords ? text(" – ersetzt die vorhandenen Akkorde") : juce::String())
                                        : hadChords ? text("Die ") + juce::String(chordCount) + text(" Akkorde der Akkordleiste bleiben")
                                                    : text("Keine Akkorde – Spuren füllen sich erst, wenn welche dastehen"),
                             on(chords));
    progression->setSong(rolled.sections);
    const auto variantWords = drumVariant > 0 ? dot() + text("Variante ") + juce::String(drumVariant + 1) : juce::String();
    rows[drums]->setSummary(exists[drums] && on(drums) ? text("spielt die vorhandene Drum-Spur neu ein") + dot() + genre.getText() + text("-Grooves nach Songteilen und Dynamik") + variantWords
                                                       : again(drums, genre.getText() + text("-Grooves, folgen Songteilen und Dynamik") + variantWords), on(drums));
    rows[rockBass]->setSummary(again(rockBass, on(drums) || hadDrums ? text("spielt mit der Bassdrum") : text("spielt ein Rock-Muster, bis es eine Drum-Spur gibt")), on(rockBass));
    rows[guitars]->setSummary(again(guitars, text("gedoppelt links/rechts") + dot() + text("Riff: ") + shortName(riff.getText())), on(guitars));
    rows[organ]->setSummary(again(organ, text("Akkorde und Stabs") + dot() + shortName(registration.getText())), on(organ));
    rows[pad]->setSummary(again(pad, text("Flächen, Lage ") + padRange.getText().toLowerCase() + (swell.getToggleState() ? text(", anschwellend") : juce::String())), on(pad));
    rows[subBass]->setSummary(again(subBass, text("Grundton tief")), on(subBass));
    rows[shimmer]->setSummary(again(shimmer, text("Arpeggio in ") + (shimmerRhythm.getSelectedItemIndex() == 0 ? text("Vierteln") : shimmerRhythm.getSelectedItemIndex() == 1 ? text("Achteln") : text("Sechzehnteln"))),
                              on(shimmer));
    rows[space]->setSummary(text("gemeinsamer Hall auf einer Return-Spur"), on(space));

    // A tempo that suits the style, as long as nothing in the project depends on the tempo.
    if (emptyProject && ! tempoTouched)
    {
        const auto [low, high] = daw::grooves::tempoRange(genre.getText());
        tempo.setValue(on(drums) ? (low + high) / 2 : std::round(controller.state().bpm), juce::dontSendNotification);
    }

    // In plain words what the button will do.
    const auto wanted = request();
    juce::StringArray parts;
    if (! wanted.chordSections.empty())
        parts.add(juce::String(bars) + text(" Takte Akkorde"));
    auto tracks = static_cast<int>(wanted.layers.layers.size());
    if (wanted.band)
        tracks += (wanted.rock.drums && wanted.rock.drumTrack.isNull() ? 1 : 0) + (wanted.rock.bass ? 1 : 0) + (wanted.rock.guitars ? 2 : 0) + (wanted.rock.organ ? 1 : 0);
    const auto redoDrums = wanted.band && wanted.rock.drums && ! wanted.rock.drumTrack.isNull();
    if (redoDrums)
        parts.add(text("Drum-Spur neu"));
    if (tracks > 0)
        parts.add(juce::String(tracks) + (tracks == 1 ? text(" neue Spur") : text(" neue Spuren")));
    if (wanted.layers.space && ! wanted.layers.layers.empty())
        parts.add(text("Hall-Return"));
    if (wanted.bpm > 0.0)
        parts.add(text("Tempo ") + juce::String(static_cast<int>(wanted.bpm)) + " BPM");
    const auto nothing = wanted.chordSections.empty() && tracks == 0 && ! redoDrums;
    if (! edited.isNull())
    {
        const auto hasOptions = editedBlock == drums || editedBlock == guitars || editedBlock == pad || editedBlock == shimmer;
        ok.setEnabled(true);
        swell.setEnabled(false); // a choice of the pad's instrument, made when the track was created
        result.setText(hasOptions ? text("Erzeugt die Spur neu. Strg+Z nimmt es zurück.")
                                  : editedBlock == organ ? text("Die Registrierung wählst du am Instrument-Knopf der Spur.")
                                                         : text("Diese Spur hat keine eigenen Stil-Einstellungen."),
                       juce::dontSendNotification);
        layout();
        return;
    }
    ok.setEnabled(! nothing);
    result.setText(nothing ? text("Nichts ausgewählt – schalte mindestens einen Baustein ein.")
                           : text("Erzeugt: ") + parts.joinIntoString(", ") + text(". Strg+Z nimmt alles zurück."),
                   juce::dontSendNotification);
    layout();
}

void JamTrackPanel::layout()
{
    auto height = margin + 28 + 24 + 12 + (edited.isNull() ? 30 + 10 + 30 + 14 : 0);
    for (int block = 0; block < numBlocks; ++block)
    {
        auto& row = *rows[static_cast<size_t>(block)];
        row.setVisible(visible(static_cast<Block>(block)));
        row.setOpened(opened == block && row.isVisible());
        if (row.isVisible())
            height += row.wantedHeight() + 6;
    }
    height += 8 + 34 + margin;
    if (height != getHeight() || getWidth() != panelWidth)
        setSize(panelWidth, height);
    else
        resized();
}

void JamTrackPanel::create()
{
    if (const auto* track = controller.state().findTrack(edited); track != nullptr)
    {
        if (track->drums)
        {
            daw::ArrangementController::JamRequest wanted;
            wanted.band = true;
            wanted.rock.guitars = wanted.rock.bass = wanted.rock.organ = false;
            wanted.rock.drums = true;
            wanted.rock.drumGenre = genre.getText();
            wanted.rock.drumTrack = edited;
            wanted.rock.drumVariant = drumVariant;
            controller.createJamTrack(wanted, text("Schlagzeug neu einspielen"));
        }
        else if (track->accompaniment)
        {
            auto look = track->accompaniment->style; // keeps the layer and the take
            if (look.isRock())
            {
                look.rhythm = std::max(0, guitarRhythm.getSelectedItemIndex());
                look.riff = std::max(0, riff.getSelectedItemIndex());
            }
            else
            {
                look.range = std::max(0, padRange.getSelectedItemIndex());
                look.colour = std::max(0, padColour.getSelectedItemIndex());
                look.rhythm = std::max(0, shimmerRhythm.getSelectedItemIndex());
            }
            controller.setAccompanimentStyle(edited, look);
        }
        if (onDone)
            onDone();
        return;
    }
    auto wanted = request();
    if (wanted.band && wanted.rock.guitars && guitarSound)
    {
        wanted.rock.guitarLeft = guitarSound(0);
        wanted.rock.guitarRight = guitarSound(1);
    }
    if (wanted.layers.space && ! wanted.layers.layers.empty() && spaceEffect)
        wanted.layers.spaceEffect = spaceEffect();
    controller.createJamTrack(wanted);
    if (onDone)
        onDone();
}

void JamTrackPanel::paint(juce::Graphics& g)
{
    g.fillAll(Theme::surface());
}

void JamTrackPanel::resized()
{
    auto area = getLocalBounds().reduced(margin);
    heading.setBounds(area.removeFromTop(28));
    intro.setBounds(area.removeFromTop(24));
    area.removeFromTop(12);
    if (edited.isNull())
    {
        auto top = area.removeFromTop(30);
        styleLabel.setBounds(top.removeFromLeft(70));
        tempo.setBounds(top.removeFromRight(132));
        tempoLabel.setBounds(top.removeFromRight(62).withTrimmedLeft(10));
        style.setBounds(top);
        area.removeFromTop(10);
        auto steps = area.removeFromTop(30);
        scopeLabel.setBounds(steps.removeFromLeft(70));
        const auto width = steps.getWidth() / 3;
        for (int index = 0; index < 3; ++index)
            scopes[index].setBounds(index < 2 ? steps.removeFromLeft(width) : steps);
        area.removeFromTop(14);
    }
    for (auto& row : rows)
        if (row->isVisible())
        {
            row->setBounds(area.removeFromTop(row->wantedHeight()));
            area.removeFromTop(6);
        }
    auto bottom = area.removeFromBottom(34);
    ok.setBounds(bottom.removeFromRight(120).reduced(0, 1));
    bottom.removeFromRight(8);
    cancel.setBounds(bottom.removeFromRight(110).reduced(0, 1));
    bottom.removeFromRight(12);
    result.setBounds(bottom);
}
} // namespace nam::ui
