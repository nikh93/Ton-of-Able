#include "ChordTrackBar.h"

#include <algorithm>
#include <cmath>

#include "daw/DawText.h"
#include "daw/Harmony.h"
#include "ui/components/AmberTheme.h"

namespace nam::ui
{
using daw::text;
using Theme = AmberTheme;

/** The text field over a bar; Tab moves on instead of leaving the field. */
class ChordTrackBar::Editor final : public juce::TextEditor
{
public:
    std::function<void(bool moveOn)> onCommit;
    std::function<void()> onCancel;
    bool keyPressed(const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::tabKey || key == juce::KeyPress::returnKey)
        {
            if (onCommit) onCommit(key == juce::KeyPress::tabKey);
            return true;
        }
        if (key == juce::KeyPress::escapeKey)
        {
            if (onCancel) onCancel();
            return true;
        }
        return TextEditor::keyPressed(key);
    }
    void focusLost(FocusChangeType) override
    {
        if (onCommit) onCommit(false);
    }
};

ChordTrackBar::ChordTrackBar(daw::ArrangementController& c, const TimelineComponent& t, int width)
    : controller(c), timeline(t), labelWidth(width)
{
    setTooltip(text("Oben die Songteile: ziehen verschiebt einen Teil, die rechte Kante ändert seine Länge, ein Klick wählt seine Dynamik. "
                    "Darunter das Lead-Sheet: Takt anklicken und Akkord tippen (z. B. Am7, G/H). Zwei Akkorde wie „Am G“ teilen den Takt. "
                    "Enter übernimmt, Tab springt zum nächsten Takt, Umschalt+Klick wählt eine Takthälfte, Rechtsklick: ganzer/halber Takt, löschen, Akkordfolgen-Editor. "
                    "„Jam-Track …“ links erzeugt Akkordfolge, Schlagzeug und Band in einem Schritt."));
}

ChordTrackBar::~ChordTrackBar() = default;

juce::Rectangle<int> ChordTrackBar::jamZone() const
{
    return getLocalBounds().withTrimmedTop(stripHeight).removeFromLeft(labelWidth).withTrimmedLeft(78).withTrimmedRight(70);
}

double ChordTrackBar::samplesPerBar() const { return controller.grid().samplesPerBar(); }
float ChordTrackBar::barToX(double bar) const { return static_cast<float>(labelWidth) + timeline.sampleToX(bar * samplesPerBar()); }
double ChordTrackBar::xToBar(float x) const { return timeline.xToSampleExact(x - static_cast<float>(labelWidth)) / samplesPerBar(); }

std::pair<double, double> ChordTrackBar::slotAt(float x, bool forceHalf) const
{
    const auto position = std::max(0.0, xToBar(x));
    const auto bar = std::floor(position);
    const auto half = position - bar >= 0.5 ? 0.5 : 0.0;
    // A bar that is already split edits the clicked half.
    const auto* chord = daw::edit::chordAt(controller.state(), bar + half);
    const auto split = forceHalf || (chord != nullptr && chord->length < 0.99)
                    || (chord == nullptr && daw::edit::chordAt(controller.state(), bar + 0.5 - half) != nullptr
                        && daw::edit::chordAt(controller.state(), bar + 0.5 - half)->length < 0.99);
    return split ? std::make_pair(bar + half, 0.5) : std::make_pair(bar, 1.0);
}

size_t ChordTrackBar::chordsHash() const
{
    // Undo, redo and loading change chords without this bar knowing.
    size_t hash = controller.state().chords.size();
    for (const auto& chord : controller.state().chords)
        hash = hash * 31u + std::hash<double>()(chord.bar * 7.0 + chord.length) + static_cast<size_t>(chord.name.hashCode64());
    for (const auto& section : controller.state().chordSections)
        hash = hash * 31u + std::hash<double>()(section.firstBar * 3.0 + section.bars + section.level * 101.0 + section.levelEnd * 211.0)
               + static_cast<size_t>(section.name.hashCode64());
    return hash;
}

void ChordTrackBar::update()
{
    const auto now = std::make_tuple(timeline.viewStart(), timeline.samplesPerPixel(), chordsHash(), samplesPerBar());
    if (now != painted)
        repaint();
}

juce::String ChordTrackBar::dynamicsName(const daw::ChordSection& section)
{
    if (! section.hasLevel())
        return {};
    if (section.endLevel() > section.level + 0.05f) return text("Steigerung");
    if (section.endLevel() < section.level - 0.05f) return text("Abfall");
    return text(section.level < 0.32f ? "sehr leise" : section.level < 0.52f ? "leise" : section.level < 0.72f ? "mittel"
              : section.level < 0.92f ? "laut" : "volle Kraft");
}

int ChordTrackBar::sectionAt(float x) const
{
    const auto bar = xToBar(x);
    const auto& sections = controller.state().chordSections;
    for (size_t index = sections.size(); index-- > 0;)
        if (bar >= sections[index].firstBar && bar < sections[index].firstBar + sections[index].bars)
            return static_cast<int>(index);
    return -1;
}

void ChordTrackBar::paint(juce::Graphics& g)
{
    const auto& state = controller.state();
    painted = std::make_tuple(timeline.viewStart(), timeline.samplesPerPixel(), chordsHash(), samplesPerBar());
    g.fillAll(Theme::panel());
    auto label = getLocalBounds().removeFromLeft(labelWidth).reduced(10, 0);
    g.setColour(Theme::subduedText());
    g.setFont(juce::FontOptions(11.0f, juce::Font::bold));
    g.drawText(text("SONGTEILE"), label.removeFromTop(stripHeight), juce::Justification::centredLeft);
    g.setFont(juce::FontOptions(12.0f, juce::Font::bold));
    g.drawText(text("AKKORDE"), label, juce::Justification::centredLeft);
    g.setFont(juce::FontOptions(12.0f));
    g.drawText(text("Editor …"), label, juce::Justification::centredRight);
    // The way into "Jam-Track erstellen", where it is seen.
    g.setColour(Theme::amberBright());
    g.drawText(text("Jam-Track …"), jamZone(), juce::Justification::centred);

    juce::Graphics::ScopedSaveState save(g);
    g.reduceClipRegion(getLocalBounds().withTrimmedLeft(labelWidth));
    const auto first = std::max(0.0, std::floor(xToBar(static_cast<float>(labelWidth))));
    const auto last = xToBar(static_cast<float>(getWidth())) + 1.0;
    const auto top = static_cast<float>(stripHeight);
    const auto height = static_cast<float>(getHeight()) - top;

    // The song's parts: a box each, filled as high as the part is loud.
    g.setColour(juce::Colours::black.withAlpha(0.18f));
    g.fillRect(juce::Rectangle<float>(static_cast<float>(labelWidth), 0.0f, static_cast<float>(getWidth() - labelWidth), top));
    if (state.chordSections.empty())
    {
        g.setColour(Theme::subduedText().withAlpha(0.6f));
        g.setFont(juce::FontOptions(11.5f));
        g.drawText(text("Noch keine Songteile – „Jam-Track …“ erzeugt sie, ein Klick hier legt einen an."),
                   getLocalBounds().withTrimmedLeft(labelWidth + 8).removeFromTop(stripHeight), juce::Justification::centredLeft, true);
    }
    for (const auto& section : state.chordSections)
    {
        if (section.bars <= 0 || section.firstBar + section.bars < first || section.firstBar > last)
            continue;
        const auto box = juce::Rectangle<float>(barToX(section.firstBar), 2.0f, barToX(section.firstBar + section.bars) - barToX(section.firstBar), top - 3.0f).reduced(1.0f, 0.0f);
        g.setColour(Theme::positive().withAlpha(0.10f));
        AmberTheme::fillRounded(g, box, 3.0f);
        if (section.hasLevel())
        {
            const auto yOf = [&box](float level) { return box.getBottom() - juce::jlimit(0.0f, 1.0f, level) * box.getHeight(); };
            juce::Path area;
            area.startNewSubPath(box.getX(), box.getBottom());
            area.lineTo(box.getX(), yOf(section.level));
            area.lineTo(box.getRight(), yOf(section.endLevel()));
            area.lineTo(box.getRight(), box.getBottom());
            area.closeSubPath();
            g.setColour(Theme::positive().withAlpha(0.28f));
            g.fillPath(area);
        }
        g.setColour(Theme::positive().withAlpha(0.6f));
        AmberTheme::strokeRounded(g, box, 3.0f, 1.0f);
        auto inner = box.reduced(6.0f, 0.0f).toNearestInt();
        const auto dynamics = dynamicsName(section);
        g.setFont(juce::FontOptions(11.0f));
        if (dynamics.isNotEmpty() && inner.getWidth() > 150)
        {
            g.setColour(Theme::subduedText());
            g.drawText(dynamics, inner.removeFromRight(72), juce::Justification::centredRight, true);
        }
        g.setColour(Theme::text());
        g.setFont(juce::FontOptions(11.5f, juce::Font::bold));
        g.drawText(section.name, inner, juce::Justification::centredLeft, true);
    }

    // Empty bars as faint cells, so it is clear where to click.
    g.setColour(juce::Colours::white.withAlpha(0.05f));
    for (auto bar = first; bar < last; bar += 1.0)
        g.drawRect(juce::Rectangle<float>(barToX(bar), top + 3.0f, barToX(bar + 1.0) - barToX(bar), height - 6.0f), 1.0f);
    for (const auto& chord : state.chords)
    {
        if (chord.end() < first || chord.bar > last)
            continue;
        const auto cell = juce::Rectangle<float>(barToX(chord.bar), top + 3.0f, barToX(chord.end()) - barToX(chord.bar), height - 6.0f).reduced(1.0f, 0.0f);
        const auto valid = daw::edit::isChordName(chord.name);
        g.setColour(valid ? Theme::amber().withAlpha(0.22f) : Theme::danger().withAlpha(0.25f));
        AmberTheme::fillRounded(g, cell, 3.0f);
        g.setColour(valid ? Theme::amberBright() : Theme::danger());
        g.setFont(juce::FontOptions(14.0f, juce::Font::bold));
        g.drawText(chord.name, cell.reduced(6.0f, 0.0f).toNearestInt(), juce::Justification::centredLeft, true);
    }
}

void ChordTrackBar::resized()
{
    if (editor != nullptr)
        editor->setBounds(juce::Rectangle<float>(barToX(editBar), static_cast<float>(stripHeight) + 2.0f, std::max(70.0f, barToX(editBar + editLength) - barToX(editBar)),
                                                 static_cast<float>(getHeight() - stripHeight) - 4.0f).toNearestInt());
}

void ChordTrackBar::mouseMove(const juce::MouseEvent& event)
{
    auto cursor = juce::MouseCursor::NormalCursor;
    if (event.position.x >= static_cast<float>(labelWidth) && event.y < stripHeight)
        if (const auto part = sectionAt(event.position.x); part >= 0)
        {
            const auto& section = controller.state().chordSections[static_cast<size_t>(part)];
            cursor = event.position.x > barToX(section.firstBar + section.bars) - 7.0f ? juce::MouseCursor::LeftRightResizeCursor
                                                                                       : juce::MouseCursor::DraggingHandCursor;
        }
    setMouseCursor(cursor);
}

void ChordTrackBar::mouseDrag(const juce::MouseEvent& event)
{
    if (dragPart < 0)
        return;
    const auto delta = static_cast<int>(std::round(xToBar(event.position.x) - dragStartBar));
    if (delta == 0 && ! dragMoved)
        return;
    if (! dragMoved)
    {
        controller.beginGesture();
        dragMoved = true;
    }
    const auto part = dragPart;
    const auto firstBar = dragResizes ? dragFirstBar : juce::jlimit(dragLow, std::max(dragLow, dragHigh - dragBars), dragFirstBar + delta);
    const auto bars = dragResizes ? juce::jlimit(1, std::max(1, dragHigh - dragFirstBar), dragBars + delta) : dragBars;
    controller.updateGesture([part, firstBar, bars](daw::ArrangementState& state)
    {
        auto sections = state.chordSections;
        if (! juce::isPositiveAndBelow(part, static_cast<int>(sections.size())))
            return;
        sections[static_cast<size_t>(part)].firstBar = firstBar;
        sections[static_cast<size_t>(part)].bars = bars;
        daw::harmony::setSections(state, std::move(sections));
    });
    repaint();
}

void ChordTrackBar::mouseUp(const juce::MouseEvent& event)
{
    if (dragPart < 0)
        return;
    const auto part = std::exchange(dragPart, -1);
    if (dragMoved)
        controller.endGesture(text(dragResizes ? "Länge des Songteils" : "Songteil verschieben"));
    else if (! event.mods.isPopupMenu())
        showSectionMenu(part, static_cast<int>(std::floor(xToBar(event.position.x))));
    dragMoved = false;
    repaint();
}

void ChordTrackBar::mouseDown(const juce::MouseEvent& event)
{
    if (event.position.x < static_cast<float>(labelWidth))
    {
        if (jamZone().contains(event.getPosition()))
        {
            if (onAccompaniment)
                onAccompaniment();
            return;
        }
        // The rest of the label opens the progression editor.
        if (onOpenEditor)
            onOpenEditor(std::max(0, static_cast<int>(std::floor(xToBar(static_cast<float>(labelWidth))))));
        return;
    }
    if (event.y < stripHeight)
    {
        // The strip: a part is dragged or, on a plain click, shows its menu.
        const auto part = sectionAt(event.position.x);
        const auto bar = std::max(0, static_cast<int>(std::floor(xToBar(event.position.x))));
        if (part < 0 || event.mods.isPopupMenu())
            return showSectionMenu(part, bar);
        const auto& sections = controller.state().chordSections;
        const auto& section = sections[static_cast<size_t>(part)];
        dragPart = part;
        dragMoved = false;
        dragFirstBar = section.firstBar;
        dragBars = section.bars;
        dragStartBar = xToBar(event.position.x);
        dragResizes = event.position.x > barToX(section.firstBar + section.bars) - 7.0f;
        // A part stays between its neighbours.
        dragLow = 0;
        dragHigh = section.firstBar + section.bars + 4096;
        for (size_t index = 0; index < sections.size(); ++index)
        {
            if (static_cast<int>(index) == part)
                continue;
            const auto& other = sections[index];
            if (other.firstBar + other.bars <= section.firstBar)
                dragLow = std::max(dragLow, other.firstBar + other.bars);
            else if (other.firstBar >= section.firstBar + section.bars)
                dragHigh = std::min(dragHigh, other.firstBar);
        }
        return;
    }
    const auto [bar, length] = slotAt(event.position.x, event.mods.isShiftDown());
    if (event.mods.isPopupMenu())
        showMenu(std::floor(bar));
    else
        startEditing(bar, length);
}

void ChordTrackBar::startEditing(double bar, double length)
{
    editBar = bar;
    editLength = length;
    editor = std::make_unique<Editor>();
    editor->setFont(juce::FontOptions(14.0f, juce::Font::bold));
    editor->setColour(juce::TextEditor::backgroundColourId, Theme::well());
    editor->setColour(juce::TextEditor::textColourId, Theme::amberBright());
    editor->setColour(juce::TextEditor::outlineColourId, Theme::amber());
    editor->setColour(juce::TextEditor::focusedOutlineColourId, Theme::amber());
    // A whole bar shows both halves of a split bar ("Am G").
    juce::StringArray names;
    for (const auto& chord : controller.state().chords)
        if (chord.bar >= bar - 1.0e-9 && chord.end() <= bar + length + 1.0e-9)
            names.add(chord.name);
    editor->setText(names.joinIntoString(" "), false);
    editor->setSelectAllWhenFocused(true); // typing replaces the chord
    editor->selectAll();
    editor->onCommit = [this](bool moveOn) { commit(moveOn); };
    editor->onCancel = [this] { cancel(); };
    addAndMakeVisible(*editor);
    resized();
    editor->grabKeyboardFocus();
}

void ChordTrackBar::commit(bool moveOn)
{
    if (editor == nullptr)
        return;
    const auto typed = juce::StringArray::fromTokens(editor->getText(), " \t", {});
    auto names = typed;
    names.removeEmptyStrings();
    const auto bar = editBar, length = editLength;
    juce::MessageManager::callAsync([safe = juce::Component::SafePointer<ChordTrackBar>(this)] { if (safe != nullptr) safe->editor.reset(); });
    editor->onCommit = nullptr; // focus loss while closing must not commit twice
    controller.perform(text("Akkord"), [&](daw::ArrangementState& state)
    {
        if (names.size() >= 2 && length > 0.75)
        {
            // "Am G": two half bars.
            daw::edit::setChord(state, bar, 0.5, names[0]);
            daw::edit::setChord(state, bar + 0.5, 0.5, names[1]);
        }
        else
            daw::edit::setChord(state, bar, length, names.joinIntoString(""));
    });
    repaint();
    if (moveOn)
    {
        const auto next = bar + length;
        juce::MessageManager::callAsync([safe = juce::Component::SafePointer<ChordTrackBar>(this), next]
        {
            if (safe != nullptr)
            {
                const auto x = safe->barToX(next) + 2.0f;
                const auto [b, l] = safe->slotAt(x, false);
                safe->startEditing(b, l);
            }
        });
    }
}

void ChordTrackBar::cancel()
{
    if (editor == nullptr)
        return;
    editor->onCommit = nullptr;
    juce::MessageManager::callAsync([safe = juce::Component::SafePointer<ChordTrackBar>(this)] { if (safe != nullptr) safe->editor.reset(); });
}

void ChordTrackBar::showMenu(double bar)
{
    const auto* first = daw::edit::chordAt(controller.state(), bar);
    const auto* second = daw::edit::chordAt(controller.state(), bar + 0.5);
    const auto split = (first != nullptr && first->length < 0.99) || (second != nullptr && second->length < 0.99);
    juce::PopupMenu menu;
    menu.addItem(text("Akkord eingeben …"), [this, bar] { startEditing(bar, 1.0); });
    menu.addItem(text("Ganzer Takt (ein Akkord)"), true, ! split, [this, bar, first]
    {
        const auto name = first != nullptr ? first->name : juce::String();
        controller.perform(text("Akkord: ganzer Takt"), [&](daw::ArrangementState& state) { daw::edit::setChord(state, bar, 1.0, name); });
    });
    menu.addItem(text("Halbe Takte (zwei Akkorde)"), true, split, [this, bar, first]
    {
        const auto name = first != nullptr ? first->name : juce::String();
        controller.perform(text("Akkord: halbe Takte"), [&](daw::ArrangementState& state)
        {
            daw::edit::setChord(state, bar, 0.5, name);
            daw::edit::setChord(state, bar + 0.5, 0.5, name);
        });
        startEditing(bar + 0.5, 0.5);
    });
    menu.addSeparator();
    menu.addItem(text("Akkordfolgen-Editor & Bibliothek …"), onOpenEditor != nullptr, false, [this, bar] { if (onOpenEditor) onOpenEditor(static_cast<int>(bar)); });
    menu.addItem(text("Jam-Track erstellen … (Akkorde, Schlagzeug, Band)"), onAccompaniment != nullptr, false, [this] { if (onAccompaniment) onAccompaniment(); });
    menu.addSeparator();
    menu.addItem(text("Akkord löschen"), first != nullptr || second != nullptr, false, [this, bar]
    {
        controller.perform(text("Akkord löschen"), [&](daw::ArrangementState& state) { daw::edit::setChord(state, bar, 1.0, {}); });
    });
    menu.addItem(text("Alle Akkorde löschen"), ! controller.state().chords.empty(), false, [this]
    {
        controller.perform(text("Alle Akkorde löschen"), [](daw::ArrangementState& state) { state.chords.clear(); });
    });
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this).withMousePosition(),
                       [safe = juce::Component::SafePointer<ChordTrackBar>(this)](int) { if (safe != nullptr) safe->repaint(); });
}
void ChordTrackBar::showSectionMenu(int part, int bar)
{
    const auto& sections = controller.state().chordSections;
    juce::PopupMenu menu;
    const auto setPart = [this, part](float from, float to)
    {
        controller.perform(text("Dynamik des Songteils"), [&](daw::ArrangementState& state)
        {
            if (juce::isPositiveAndBelow(part, static_cast<int>(state.chordSections.size())))
            {
                state.chordSections[static_cast<size_t>(part)].level = from;
                state.chordSections[static_cast<size_t>(part)].levelEnd = to;
            }
        });
    };
    if (juce::isPositiveAndBelow(part, static_cast<int>(sections.size())))
    {
        const auto& section = sections[static_cast<size_t>(part)];
        const auto now = section.hasLevel() ? section.level : 0.5f;
        menu.addSectionHeader(text("Dynamik von „") + section.name + text("“ – wirkt auf alle erzeugten Spuren"));
        const std::pair<const char*, float> steps[] { { "Sehr leise – kaum etwas spielt", 0.22f }, { "Leise", 0.42f }, { "Mittel", 0.6f }, { "Laut", 0.85f }, { "Volle Kraft", 1.0f } };
        for (const auto& [name, level] : steps)
            menu.addItem(text(name), true, section.hasLevel() && std::abs(section.level - level) < 0.02f && std::abs(section.endLevel() - level) < 0.02f,
                         [setPart, level] { setPart(level, level); });
        menu.addItem(text("Steigerung – wird über den Teil lauter"), true, section.hasLevel() && section.endLevel() > section.level + 0.05f,
                     [setPart, now] { setPart(juce::jmin(now, 0.7f), juce::jmin(1.0f, juce::jmin(now, 0.7f) + 0.3f)); });
        menu.addItem(text("Abfall – wird über den Teil leiser"), true, section.hasLevel() && section.endLevel() < section.level - 0.05f,
                     [setPart, now] { setPart(juce::jmax(now, 0.5f), juce::jmax(0.15f, juce::jmax(now, 0.5f) - 0.35f)); });
        menu.addItem(text("Ohne Vorgabe"), true, ! section.hasLevel(), [setPart] { setPart(-1.0f, -1.0f); });
        menu.addSeparator();
        menu.addItem(text("Akkordfolge des Teils bearbeiten …"), onOpenEditor != nullptr, false, [this, first = section.firstBar] { if (onOpenEditor) onOpenEditor(first); });
        menu.addItem(text("Songteil löschen"), [this, part]
        {
            controller.perform(text("Songteil löschen"), [part](daw::ArrangementState& state)
            {
                auto next = state.chordSections;
                if (juce::isPositiveAndBelow(part, static_cast<int>(next.size())))
                    next.erase(next.begin() + part);
                daw::harmony::setSections(state, std::move(next));
            });
        });
    }
    else
    {
        menu.addItem(text("Neuer Songteil ab Takt ") + juce::String(bar + 1), [this, bar]
        {
            controller.perform(text("Neuer Songteil"), [bar](daw::ArrangementState& state)
            {
                daw::ChordSection section;
                section.name = text("Teil ") + juce::String(static_cast<int>(state.chordSections.size()) + 1);
                section.firstBar = bar;
                section.bars = 4;
                for (const auto& other : state.chordSections) // up to the next part
                    if (other.firstBar > bar)
                        section.bars = std::min(section.bars, other.firstBar - bar);
                state.chordSections.push_back(section);
                std::stable_sort(state.chordSections.begin(), state.chordSections.end(),
                                 [](const daw::ChordSection& a, const daw::ChordSection& b) { return a.firstBar < b.firstBar; });
            });
        });
        menu.addItem(text("Akkordfolgen-Editor & Bibliothek …"), onOpenEditor != nullptr, false, [this, bar] { if (onOpenEditor) onOpenEditor(bar); });
    }
    menu.addSeparator();
    juce::PopupMenu song;
    const std::pair<const char*, daw::harmony::Dynamics> shapes[] {
        { "Song-Bogen – Strophe leiser, Steigerung, Refrain voll", daw::harmony::Dynamics::arc },
        { "Steigerung – baut sich bis zum Schluss auf", daw::harmony::Dynamics::build },
        { "Laut/leise – ruhige Strophen, volle Refrains", daw::harmony::Dynamics::wave },
        { "Ohne Dynamik", daw::harmony::Dynamics::none } };
    for (const auto& [name, shape] : shapes)
        song.addItem(text(name), [this, shape]
        {
            controller.perform(text("Dynamik des Songs"), [&](daw::ArrangementState& state) { daw::harmony::setDynamics(state.chordSections, shape); });
        });
    menu.addSubMenu(text("Dynamik des ganzen Songs"), song, ! sections.empty());
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this).withMousePosition(),
                       [safe = juce::Component::SafePointer<ChordTrackBar>(this)](int) { if (safe != nullptr) safe->repaint(); });
}
} // namespace nam::ui
