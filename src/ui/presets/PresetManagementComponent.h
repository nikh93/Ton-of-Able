#pragma once

#include <functional>

#include <juce_gui_basics/juce_gui_basics.h>

#include "../../presets/PresetManager.h"
#include "../components/Icons.h"

namespace nam::ui
{
/**
    Reusable message-thread UI for a non-owning PresetManager: one row with the
    selector, load, save, a menu for the rarer actions and A/B. The component
    never alters sound state itself: its callbacks let the application prepare
    and publish changes safely outside the audio callback.
*/
class PresetManagementComponent final : public juce::Component
{
public:
    PresetManagementComponent();

    void setPresetManager(const PresetManager* manager);
    [[nodiscard]] const PresetManager* getPresetManager() const noexcept { return presetManager; }
    void refresh();

    void setSelectedPreset(const juce::Uuid& id);
    /** Factory sounds (complete rigs) listed below the own sounds in the same selector. */
    void setFactorySounds(const juce::StringArray& names, const juce::StringArray& tooltips = {});
    /** Shows a factory sound as the loaded one, without loading it again. */
    void setSelectedFactory(int index);
    [[nodiscard]] int getSelectedFactory() const noexcept { return selectedFactory; }
    void showSelectorPopup() { presetSelector.showPopup(); }
    [[nodiscard]] juce::Uuid getSelectedPreset() const noexcept { return selectedPreset; }

    void setUsingA(bool shouldUseA, juce::NotificationType notification = juce::dontSendNotification);
    [[nodiscard]] bool isUsingA() const noexcept { return usingA; }

    std::function<void(const juce::Uuid&)> onSave;
    std::function<void(juce::String)> onSaveAs;
    /** Choosing a sound in the selector loads it right away. */
    std::function<void(const juce::Uuid&)> onLoad;
    std::function<void(int index)> onLoadFactory;
    std::function<void(int index)> onFactoryInfo;
    std::function<void(const juce::Uuid&, juce::String)> onRename;
    std::function<void(const juce::Uuid&)> onDelete;
    std::function<void(bool useA)> onABSelectionChanged;

    void resized() override;
    void paint(juce::Graphics&) override;

private:
    void updateControlState();
    void choosePreset(int comboBoxId);
    void requestName(const juce::String& title, const juce::String& initial,
                     std::function<void(juce::String)> completion);
    void requestDeleteConfirmation();
    void showMoreMenu();
    static constexpr int captionWidth = 62;

    const PresetManager* presetManager = nullptr;
    juce::Uuid selectedPreset;
    int selectedFactory = -1;
    juce::StringArray factoryNames, factoryTooltips;
    bool usingA = true;

    juce::ComboBox presetSelector;
    juce::TextButton saveButton { "Speichern" };
    IconButton infoButton { Icon::info };
    // Save as, rename and delete live in the "more" menu; the buttons only carry their actions.
    juce::TextButton saveAsButton, renameButton { "Umbenennen" }, deleteButton;
    IconButton moreButton { Icon::more };
    juce::TextButton aButton { "A" }, bButton { "B" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PresetManagementComponent)
};
} // namespace nam::ui
