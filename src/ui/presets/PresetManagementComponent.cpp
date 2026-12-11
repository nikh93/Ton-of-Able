#include "PresetManagementComponent.h"

#include "../components/AmberTheme.h"

namespace nam::ui
{
namespace
{
constexpr int firstPresetId = 1;
constexpr int firstFactoryId = 10000;
}

PresetManagementComponent::PresetManagementComponent()
{
    addAndMakeVisible(presetSelector);
    presetSelector.setTextWhenNothingSelected(juce::String(juce::CharPointer_UTF8("Sound ausw\xc3\xa4hlen")));
    saveAsButton.setButtonText(juce::String(juce::CharPointer_UTF8("Speichern unter \xe2\x80\xa6")));
    deleteButton.setButtonText(juce::String(juce::CharPointer_UTF8("L\xc3\xb6schen")));
    presetSelector.setTooltip(juce::String(juce::CharPointer_UTF8("Eigene Sounds und Werks-Sounds. Ausw\xc3\xa4hlen l\xc3\xa4" "dt sofort; der vorherige Sound liegt danach auf dem anderen A/B-Platz.")));
    saveButton.setTooltip(juce::String(juce::CharPointer_UTF8("Aktuellen Klang in den ausgew\xc3\xa4hlten Sound schreiben")));
    saveAsButton.setTooltip(juce::String(juce::CharPointer_UTF8("Aktuellen Klang als neuen eigenen Sound speichern")));
    infoButton.setTooltip(juce::String(juce::CharPointer_UTF8("Bestandteile des Werks-Sounds anzeigen")));
    infoButton.onClick = [this] { if (selectedFactory >= 0 && onFactoryInfo) onFactoryInfo(selectedFactory); };
    aButton.setTooltip(juce::String(juce::CharPointer_UTF8("Klang A \xe2\x80\x93 zum schnellen Vergleich mit B. Nach dem Laden eines Sounds liegt der vorherige auf dem anderen Platz.")));
    bButton.setTooltip(juce::String(juce::CharPointer_UTF8("Klang B \xe2\x80\x93 zum schnellen Vergleich mit A")));
    presetSelector.onChange = [this] { choosePreset(presetSelector.getSelectedId()); };

    for (auto* button : std::initializer_list<juce::Button*> { &saveButton, &infoButton, &moreButton, &aButton, &bButton })
        addAndMakeVisible(*button);
    moreButton.setTooltip(juce::String(juce::CharPointer_UTF8("Speichern unter \xe2\x80\xa6, umbenennen, l\xc3\xb6schen")));
    moreButton.onClick = [this] { showMoreMenu(); };

    // Without a selected preset "Speichern" asks for a name, so saving never is a dead end.
    saveButton.onClick = [this]
    {
        if (presetManager != nullptr && presetManager->find(selectedPreset) != nullptr)
        {
            if (onSave) onSave(selectedPreset);
        }
        else if (saveAsButton.onClick)
            saveAsButton.onClick();
    };
    saveAsButton.onClick = [this] {
        requestName(juce::String(juce::CharPointer_UTF8("Sound speichern unter")), "Neuer Sound", [this] (juce::String name) { if (onSaveAs) onSaveAs(std::move(name)); });
    };
    renameButton.onClick = [this] {
        if (const auto* preset = presetManager != nullptr ? presetManager->find(selectedPreset) : nullptr)
            requestName("Sound umbenennen", preset->name, [this] (juce::String name) { if (onRename) onRename(selectedPreset, std::move(name)); });
    };
    deleteButton.onClick = [this] { requestDeleteConfirmation(); };
    aButton.setConnectedEdges(juce::Button::ConnectedOnRight);
    bButton.setConnectedEdges(juce::Button::ConnectedOnLeft);
    aButton.onClick = [this] { setUsingA(true, juce::sendNotificationSync); };
    bButton.onClick = [this] { setUsingA(false, juce::sendNotificationSync); };
    updateControlState();
}

void PresetManagementComponent::setPresetManager(const PresetManager* manager)
{
    presetManager = manager;
    selectedPreset = {};
    refresh();
}

void PresetManagementComponent::refresh()
{
    presetSelector.clear(juce::dontSendNotification);
    if (presetManager != nullptr)
    {
        if (! presetManager->presets().isEmpty())
            presetSelector.addSectionHeading("Eigene Sounds");
        int id = firstPresetId;
        for (const auto& preset : presetManager->presets())
        {
            presetSelector.addItem(preset.name, id++);
            if (preset.id == selectedPreset)
                presetSelector.setSelectedId(id - 1, juce::dontSendNotification);
        }
    }
    if (! factoryNames.isEmpty())
    {
        presetSelector.addSeparator();
        presetSelector.addSectionHeading("Werks-Sounds");
        for (int index = 0; index < factoryNames.size(); ++index)
            presetSelector.addItem(factoryNames[index], firstFactoryId + index);
        if (selectedPreset.isNull() && juce::isPositiveAndBelow(selectedFactory, factoryNames.size()))
            presetSelector.setSelectedId(firstFactoryId + selectedFactory, juce::dontSendNotification);
    }
    updateControlState();
}

void PresetManagementComponent::setSelectedPreset(const juce::Uuid& id)
{
    selectedPreset = id;
    if (! id.isNull())
        selectedFactory = -1;
    refresh();
}

void PresetManagementComponent::setFactorySounds(const juce::StringArray& names, const juce::StringArray& tooltips)
{
    factoryNames = names;
    factoryTooltips = tooltips;
    refresh();
}

void PresetManagementComponent::setSelectedFactory(int index)
{
    selectedFactory = index;
    if (index >= 0)
        selectedPreset = {};
    refresh();
}

void PresetManagementComponent::setUsingA(bool shouldUseA, juce::NotificationType notification)
{
    const bool changed = usingA != shouldUseA;
    usingA = shouldUseA;
    aButton.setToggleState(usingA, juce::dontSendNotification);
    bButton.setToggleState(!usingA, juce::dontSendNotification);
    if (changed && notification != juce::dontSendNotification && onABSelectionChanged)
        onABSelectionChanged(usingA);
}

void PresetManagementComponent::choosePreset(int comboBoxId)
{
    if (comboBoxId >= firstFactoryId)
    {
        const auto index = comboBoxId - firstFactoryId;
        if (! juce::isPositiveAndBelow(index, factoryNames.size()))
            return;
        selectedPreset = {};
        selectedFactory = index;
        updateControlState();
        if (onLoadFactory) onLoadFactory(index);
        return;
    }
    if (presetManager == nullptr || comboBoxId < firstPresetId)
        return;
    const int index = comboBoxId - firstPresetId;
    if (! juce::isPositiveAndBelow(index, presetManager->presets().size()))
        return;
    selectedPreset = presetManager->presets().getReference(index).id;
    selectedFactory = -1;
    updateControlState();
    // Choosing is loading: no second click on a "Laden" button.
    if (onLoad) onLoad(selectedPreset);
}

void PresetManagementComponent::updateControlState()
{
    const bool validSelection = presetManager != nullptr && presetManager->find(selectedPreset) != nullptr;
    saveButton.setEnabled(validSelection ? static_cast<bool>(onSave) : static_cast<bool>(onSaveAs));
    saveButton.setTooltip(validSelection ? juce::String(juce::CharPointer_UTF8("Aktuellen Klang in den ausgew\xc3\xa4hlten Sound schreiben"))
                                         : juce::String(juce::CharPointer_UTF8("Aktuellen Klang als neuen eigenen Sound speichern")));
    infoButton.setEnabled(! validSelection && selectedFactory >= 0 && static_cast<bool>(onFactoryInfo));
    infoButton.setVisible(! factoryNames.isEmpty());
    renameButton.setEnabled(validSelection && static_cast<bool>(onRename));
    deleteButton.setEnabled(validSelection && static_cast<bool>(onDelete));
    saveAsButton.setEnabled(static_cast<bool>(onSaveAs));
    setUsingA(usingA);
}

void PresetManagementComponent::requestName(const juce::String& title, const juce::String& initial,
                                             std::function<void(juce::String)> completion)
{
    auto* dialog = new juce::AlertWindow(title, "Name des Sounds:", juce::MessageBoxIconType::QuestionIcon);
    dialog->addTextEditor("name", initial, "Name");
    dialog->addButton("OK", 1, juce::KeyPress(juce::KeyPress::returnKey));
    dialog->addButton("Abbrechen", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    dialog->enterModalState(true,
        juce::ModalCallbackFunction::create(
            [dialog, completion = std::move(completion)] (int result)
            {
                const auto name = dialog->getTextEditorContents("name").trim();
                delete dialog;
                if (result == 1 && completion)
                    completion(name);
            }),
        false);
}

void PresetManagementComponent::requestDeleteConfirmation()
{
    if (selectedPreset.isNull() || ! onDelete) return;
    const auto id = selectedPreset;
    const juce::Component::SafePointer<PresetManagementComponent> self(this);
    juce::AlertWindow::showAsync(juce::MessageBoxOptions().withIconType(juce::MessageBoxIconType::WarningIcon)
        .withTitle(juce::String(juce::CharPointer_UTF8("Sound l\xc3\xb6schen"))).withMessage(juce::String(juce::CharPointer_UTF8("Den ausgew\xc3\xa4hlten Sound l\xc3\xb6schen?"))).withButton(juce::String(juce::CharPointer_UTF8("L\xc3\xb6schen"))).withButton("Abbrechen"),
        [self, id] (int result) { if (self != nullptr && result == 1 && self->onDelete) self->onDelete(id); });
}

void PresetManagementComponent::showMoreMenu()
{
    const auto validSelection = presetManager != nullptr && presetManager->find(selectedPreset) != nullptr;
    juce::PopupMenu menu;
    menu.addItem(juce::String(juce::CharPointer_UTF8("Speichern unter \xe2\x80\xa6")), saveAsButton.isEnabled(), false, [this] { if (saveAsButton.onClick) saveAsButton.onClick(); });
    menu.addSeparator();
    menu.addItem(juce::String(juce::CharPointer_UTF8("Umbenennen \xe2\x80\xa6")), validSelection && static_cast<bool>(onRename), false, [this] { if (renameButton.onClick) renameButton.onClick(); });
    menu.addItem(juce::String(juce::CharPointer_UTF8("L\xc3\xb6schen \xe2\x80\xa6")), validSelection && static_cast<bool>(onDelete), false, [this] { if (deleteButton.onClick) deleteButton.onClick(); });
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&moreButton));
}

void PresetManagementComponent::paint(juce::Graphics& g)
{
    // One row on the owner's surface: caption, selector, actions, A/B.
    AmberTheme::drawCaption(g, "SOUND", getLocalBounds().removeFromLeft(captionWidth));
}

void PresetManagementComponent::resized()
{
    auto area = getLocalBounds();
    area.removeFromLeft(captionWidth);
    bButton.setBounds(area.removeFromRight(32));
    aButton.setBounds(area.removeFromRight(32));
    area.removeFromRight(10);
    moreButton.setBounds(area.removeFromRight(34));
    area.removeFromRight(6);
    saveButton.setBounds(area.removeFromRight(92));
    area.removeFromRight(6);
    if (infoButton.isVisible())
    {
        infoButton.setBounds(area.removeFromRight(32));
        area.removeFromRight(8);
    }
    presetSelector.setBounds(area);
}
} // namespace nam::ui
