#include "LibraryBrowser.h"
#include "ui/components/AmberTheme.h"

namespace nam::ui
{
namespace
{
constexpr auto buttonHeight = 30;
}

LibraryBrowser::LibraryBrowser(LibraryManager& library, juce::String title)
    : manager(library), heading(title.isNotEmpty() ? std::move(title)
                                                   : manager.itemType().toUpperCase() + " Library")
{
    addAndMakeVisible(list);
    list.setColour(juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    list.setColour(juce::ListBox::outlineColourId, juce::Colours::transparentBlack);
    list.setRowHeight(46);

    search.setTextToShowWhenEmpty(juce::String(juce::CharPointer_UTF8("Suchen \xe2\x80\x93 Name, Tag oder Datei")), AmberTheme::faintText());
    search.setFont(AmberTheme::font(14.0f));
    search.setIndents(10, 6);
    search.onTextChange = [this] { refresh(); };
    search.onEscapeKey = [this] { search.clear(); refresh(); };
    addAndMakeVisible(search);

    auto addButton = [this](juce::TextButton& button, auto action)
    {
        addAndMakeVisible(button);
        button.onClick = action;
    };
    missingButton.setButtonText(juce::String(juce::CharPointer_UTF8("Neu verkn\xc3\xbcpfen")));
    importButton.setTooltip(juce::String(juce::CharPointer_UTF8("Dateien oder Ordner importieren \xe2\x80\x93 sie werden in den Modellordner kopiert")));
    missingButton.setTooltip(juce::String(juce::CharPointer_UTF8("Fehlende Datei neu verkn\xc3\xbcpfen")));
    tagsButton.setTooltip(juce::String(juce::CharPointer_UTF8("Schlagw\xc3\xb6rter zum Suchen, durch Komma getrennt")));
    deleteButton.setTooltip(juce::String(juce::CharPointer_UTF8("Eintrag aus der Bibliothek entfernen \xe2\x80\x93 die Datei bleibt erhalten")));
    addButton(importButton, [this] { importFile(); });
    addButton(renameButton, [this] { renameSelected(); });
    addButton(tagsButton, [this] { editTags(); });
    addButton(missingButton, [this] { relinkFile(); });
    addButton(deleteButton, [this] { eraseSelected(); });
    importButton.setColour(juce::TextButton::buttonColourId, AmberTheme::amber());
    importButton.setColour(juce::TextButton::textColourOffId, AmberTheme::onText());
    deleteButton.setColour(juce::TextButton::textColourOffId, AmberTheme::danger());
    list.addMouseListener(this, true);
    search.addMouseListener(this, false);
    refresh();
}

LibraryBrowser::~LibraryBrowser() = default;

void LibraryBrowser::setActionsVisible(bool shouldShow)
{
    actionsVisible = shouldShow;
    for (auto* button : { &importButton, &renameButton, &tagsButton, &missingButton, &deleteButton })
        button->setVisible(shouldShow);
    resized();
}

void LibraryBrowser::setActive(bool shouldBeActive)
{
    if (active != shouldBeActive)
    {
        active = shouldBeActive;
        repaint();
    }
}

void LibraryBrowser::mouseDown(const juce::MouseEvent&)
{
    if (onActivity)
        onActivity();
}

juce::String LibraryBrowser::getTooltipForRow(int row)
{
    const auto* item = itemAtRow(row);
    return item != nullptr ? item->linkedFile.getFullPathName() : juce::String();
}

void LibraryBrowser::setCallbacks(Callbacks newCallbacks) { callbacks = std::move(newCallbacks); }

void LibraryBrowser::applyFilter()
{
    rows.clearQuick();
    const auto needles = juce::StringArray::fromTokens(search.getText().trim(), " ", {});
    for (int index = 0; index < manager.items().size(); ++index)
    {
        const auto& item = manager.items().getReference(index);
        const auto haystack = item.displayName + " " + item.tags.joinIntoString(" ") + " " + item.linkedFile.getFileName();
        auto matches = true;
        for (const auto& needle : needles)
            matches = matches && haystack.containsIgnoreCase(needle);
        if (matches)
            rows.add(index);
    }
}

const LibraryItem* LibraryBrowser::itemAtRow(int row) const
{
    if (! juce::isPositiveAndBelow(row, rows.size()) || ! juce::isPositiveAndBelow(rows[row], manager.items().size()))
        return nullptr;
    return &manager.items().getReference(rows[row]);
}

void LibraryBrowser::syncSelection()
{
    juce::SparseSet<int> selection;
    for (int row = 0; row < rows.size(); ++row)
        if (const auto* item = itemAtRow(row); item != nullptr && item->id == selectedId)
            selection.addRange({ row, row + 1 });
    // An item the search hides is no longer selected: the buttons act on what is visible.
    if (selection.isEmpty())
        selectedId = {};
    list.setSelectedRows(selection, juce::dontSendNotification);
}

void LibraryBrowser::updateButtons()
{
    const auto hasSelection = selectedItem() != nullptr;
    if (onSelectionStateChanged) onSelectionStateChanged();
    renameButton.setEnabled(hasSelection);
    tagsButton.setEnabled(hasSelection);
    deleteButton.setEnabled(hasSelection);
    missingButton.setEnabled(hasSelection && selectedItem()->isMissing());
}

void LibraryBrowser::refresh()
{
    if (manager.find(selectedId) == nullptr)
        selectedId = {};
    applyFilter();
    // updateContent() deselects a row index beyond the new row count, which
    // would forget an item that still matches the search further up.
    const auto keep = selectedId;
    list.updateContent();
    selectedId = keep;
    syncSelection();
    list.repaint();
    repaint(); // the count in the heading
    updateButtons();
}

void LibraryBrowser::setSelectedItem(const juce::Uuid& id)
{
    for (int row = 0; row < rows.size(); ++row)
        if (const auto* item = itemAtRow(row); item != nullptr && item->id == id)
        {
            list.selectRow(row, true);
            return;
        }
    list.deselectAllRows();
}

void LibraryBrowser::resized()
{
    auto bounds = getLocalBounds().reduced(16, 0);
    auto header = bounds.removeFromTop(52);
    const auto searchWidth = juce::jmin(300, header.getWidth() / 2);
    search.setBounds(header.removeFromRight(searchWidth).withSizeKeepingCentre(searchWidth, 30));
    bounds.removeFromBottom(14);
    if (! actionsVisible)
    {
        list.setBounds(bounds.reduced(4));
        return;
    }
    auto controls = bounds.removeFromBottom(buttonHeight);
    importButton.setBounds(controls.removeFromLeft(118));
    deleteButton.setBounds(controls.removeFromRight(96));
    controls.removeFromRight(14);
    missingButton.setBounds(controls.removeFromRight(128));
    controls.removeFromRight(6);
    tagsButton.setBounds(controls.removeFromRight(72));
    controls.removeFromRight(6);
    renameButton.setBounds(controls.removeFromRight(108));
    bounds.removeFromBottom(12);
    list.setBounds(bounds.reduced(4));
}

void LibraryBrowser::paint(juce::Graphics& g)
{
    AmberTheme::drawCard(g, getLocalBounds().toFloat(), AmberTheme::cardRadius, false);
    auto header = getLocalBounds().reduced(18, 0).removeFromTop(52);
    AmberTheme::drawCaption(g, heading, header);
    if (active && ! actionsVisible)
    {
        // The list the shared buttons act on.
        g.setColour(AmberTheme::amber());
        AmberTheme::fillRounded(g, juce::Rectangle<float>(static_cast<float>(header.getX()) - 8.0f, static_cast<float>(header.getCentreY()) - 7.0f, 3.0f, 14.0f), 1.5f);
    }
    const auto headingWidth = juce::roundToInt(juce::GlyphArrangement::getStringWidth(AmberTheme::captionFont(), heading)) + 12;
    g.setColour(AmberTheme::faintText());
    g.setFont(AmberTheme::font(12.5f));
    const auto total = manager.items().size();
    g.drawText(rows.size() == total ? juce::String(total) + juce::String(juce::CharPointer_UTF8(" Eintr\xc3\xa4ge"))
                                    : juce::String(rows.size()) + " von " + juce::String(total),
               header.withTrimmedLeft(headingWidth), juce::Justification::centredLeft, true);
    AmberTheme::drawWell(g, list.getBounds().expanded(4).toFloat(), 9.0f);
    if (rows.isEmpty())
    {
        g.setColour(AmberTheme::subduedText());
        g.setFont(AmberTheme::font(13.5f));
        g.drawFittedText(total == 0 ? juce::String(juce::CharPointer_UTF8("Noch nichts importiert. \xe2\x80\x9eImportieren\xe2\x80\x9c f\xc3\xbcgt Dateien oder ganze Ordner hinzu \xe2\x80\x93 auch per Drag & Drop."))
                                    : juce::String("Keine Treffer."),
                         list.getBounds().reduced(24), juce::Justification::centred, 3);
    }
}

int LibraryBrowser::getNumRows() { return rows.size(); }

void LibraryBrowser::paintListBoxItem(int row, juce::Graphics& g, int width, int height, bool selected)
{
    const auto* found = itemAtRow(row);
    if (found == nullptr) return;
    const auto& item = *found;
    const auto box = juce::Rectangle<float>(0.0f, 1.0f, static_cast<float>(width), static_cast<float>(height - 2)).reduced(2.0f, 0.0f);
    if (selected)
    {
        g.setColour(AmberTheme::amber().withAlpha(0.16f));
        AmberTheme::fillRounded(g, box, 7.0f);
        g.setColour(AmberTheme::amber());
        AmberTheme::fillRounded(g, juce::Rectangle<float>(box.getX() + 1.0f, box.getY() + 9.0f, 3.0f, box.getHeight() - 18.0f), 1.5f);
    }
    else if (row % 2 == 1)
    {
        g.setColour(juce::Colours::white.withAlpha(0.018f));
        AmberTheme::fillRounded(g, box, 7.0f);
    }
    auto textArea = juce::Rectangle<int>(14, 5, width - 26, height - 10);
    g.setColour(item.isMissing() ? AmberTheme::danger() : selected ? AmberTheme::amberBright() : AmberTheme::text());
    g.setFont(AmberTheme::font(14.5f));
    g.drawText(item.displayName, textArea.removeFromTop(20), juce::Justification::centredLeft, true);
    g.setColour(AmberTheme::faintText().brighter(0.2f));
    g.setFont(AmberTheme::font(12.0f));
    // The path is the row's tooltip; the line shows what one searches by.
    auto subtext = item.isMissing() ? juce::String(juce::CharPointer_UTF8("Datei fehlt \xe2\x80\x93 bitte neu verkn\xc3\xbcpfen")) : juce::String();
    if (!item.tags.isEmpty()) subtext = item.tags.joinIntoString(", ") + (subtext.isEmpty() ? juce::String() : juce::String(juce::CharPointer_UTF8("  \xc2\xb7  ")) + subtext);
    if (subtext.isEmpty()) subtext = item.linkedFile.getFileName();
    g.drawText(subtext, textArea, juce::Justification::centredLeft, true);
}

void LibraryBrowser::selectedRowsChanged(int row)
{
    const auto* item = itemAtRow(row);
    selectedId = item != nullptr ? item->id : juce::Uuid{};
    updateButtons();
    if (onActivity) onActivity();
    if (const auto* chosen = selectedItem(); chosen != nullptr && callbacks.onSelect) callbacks.onSelect(*chosen);
}

void LibraryBrowser::listBoxItemDoubleClicked(int row, const juce::MouseEvent&)
{
    if (const auto* item = itemAtRow(row); item != nullptr && item->isMissing()) relinkFile();
}

const LibraryItem* LibraryBrowser::selectedItem() const noexcept { return manager.find(selectedId); }

juce::String LibraryBrowser::extensionWildcard() const
{
    return manager.itemType() == "nam" ? "*.nam" : "*.wav";
}

void LibraryBrowser::importFile() { showImportMenu(importButton); }

void LibraryBrowser::showImportMenu(juce::Component& target)
{
    if (! callbacks.onImportFiles)
    {
        chooseImport(false);
        return;
    }
    juce::PopupMenu menu;
    menu.addItem(juce::String(juce::CharPointer_UTF8("Dateien importieren \xe2\x80\xa6 (Mehrfachauswahl)")), [this] { chooseImport(false); });
    menu.addItem(juce::String(juce::CharPointer_UTF8("Ordner importieren \xe2\x80\xa6 (inkl. Unterordner)")), [this] { chooseImport(true); });
    if (callbacks.extendImportMenu)
    {
        menu.addSeparator();
        callbacks.extendImportMenu(menu);
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&target));
}

void LibraryBrowser::chooseImport(bool folders)
{
    chooser = std::make_unique<juce::FileChooser>(manager.itemType().toUpperCase() + " importieren", juce::File{}, folders ? juce::String("*") : extensionWildcard());
    const auto flags = juce::FileBrowserComponent::openMode
                     | (folders ? juce::FileBrowserComponent::canSelectDirectories : juce::FileBrowserComponent::canSelectFiles)
                     | juce::FileBrowserComponent::canSelectMultipleItems;
    chooser->launchAsync(flags, [this](const juce::FileChooser& fc)
    {
        const auto files = fc.getResults();
        if (files.isEmpty() || files.getFirst() == juce::File{})
            return;
        if (callbacks.onImportFiles)
        {
            callbacks.onImportFiles(files);
            refresh();
            return;
        }
        juce::String error;
        std::optional<juce::Uuid> lastId;
        for (const auto& file : files)
        {
            if (const auto id = manager.importLink(file, {}, "{}", &error))
            {
                lastId = id;
                if (callbacks.onImport) callbacks.onImport(file);
            }
            else
                reportError(error);
        }
        refresh();
        if (lastId)
            setSelectedItem(*lastId);
    });
}

void LibraryBrowser::relinkFile()
{
    const auto* item = selectedItem();
    if (item == nullptr) return;
    const auto id = item->id;
    if (callbacks.onMissingAction) callbacks.onMissingAction(*item);
    chooser = std::make_unique<juce::FileChooser>(item->displayName + juce::String(juce::CharPointer_UTF8(" neu verkn\xc3\xbcpfen")), item->linkedFile, extensionWildcard());
    chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                         [this, id](const juce::FileChooser& fc)
    {
        const auto file = fc.getResult();
        if (file == juce::File{}) return;
        const auto* existing = manager.find(id);
        if (existing == nullptr) return;
        juce::String error;
        if (!manager.relink(id, file, &error)) { reportError(error); return; }
        if (callbacks.onRelink) callbacks.onRelink(*existing, file);
        refresh();
    });
}

void LibraryBrowser::showTextEditor(const juce::String& prompt, const juce::String& value,
                                    std::function<void(const juce::String&)> accepted)
{
    auto dialog = std::make_unique<juce::AlertWindow>(prompt, juce::String{}, juce::MessageBoxIconType::NoIcon);
    dialog->addTextEditor("value", value);
    dialog->addButton("Abbrechen", 0);
    dialog->addButton("OK", 1);
    auto* raw = dialog.release();
    raw->enterModalState(true, juce::ModalCallbackFunction::create([raw, accepted = std::move(accepted)](int result)
    {
        if (result == 1) accepted(raw->getTextEditorContents("value"));
        delete raw;
    }), true);
}

void LibraryBrowser::renameSelected()
{
    const auto* item = selectedItem(); if (item == nullptr) return;
    const auto id = item->id;
    showTextEditor("Anzeigename", item->displayName, [this, id](const juce::String& name)
    {
        const auto* original = manager.find(id); if (original == nullptr || name.trim().isEmpty()) return;
        if (manager.rename(id, name.trim())) { if (callbacks.onRename) callbacks.onRename(*original, name.trim()); refresh(); }
    });
}

void LibraryBrowser::editTags()
{
    const auto* item = selectedItem(); if (item == nullptr) return;
    const auto id = item->id;
    showTextEditor("Tags (durch Komma getrennt)", item->tags.joinIntoString(", "), [this, id](const juce::String& value)
    {
        const auto* original = manager.find(id); if (original == nullptr) return;
        auto tags = juce::StringArray::fromTokens(value, ",", ""); tags.trim(); tags.removeEmptyStrings();
        if (manager.setTags(id, tags)) { if (callbacks.onTagsEdited) callbacks.onTagsEdited(*original, tags); refresh(); }
    });
}

void LibraryBrowser::eraseSelected()
{
    const auto* item = selectedItem(); if (item == nullptr) return;
    const auto copy = *item;
    if (manager.erase(copy.id)) { selectedId = {}; if (callbacks.onDelete) callbacks.onDelete(copy); refresh(); }
}

void LibraryBrowser::reportError(const juce::String& message)
{
    if (callbacks.onError) callbacks.onError(message);
    else juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, heading, message);
}
} // namespace nam::ui
