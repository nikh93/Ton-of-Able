#pragma once

#include "update/Updater.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace nam::ui
{
/** The settings page "Updates": the installed and the newest version, the changes in between,
    and a button that downloads, installs and restarts. Looks for updates when first shown. */
class UpdatePage final : public juce::Component, private juce::ChangeListener
{
public:
    UpdatePage(update::Updater& updater, std::function<void()> quitApp);
    ~UpdatePage() override;

    void paint(juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;

private:
    void changeListenerCallback(juce::ChangeBroadcaster*) override;
    void refresh();

    update::Updater& updater;
    std::function<void()> quitApp;
    bool checkedOnce = false;
    double progress = 0.0;
    juce::Rectangle<int> versionCard, changesCard;
    juce::Label versions, status, help;
    juce::TextButton checkButton, installButton, pageButton;
    juce::ProgressBar progressBar { progress };
    juce::TextEditor changes;
    juce::String changesCaption, shownLog;
};
} // namespace nam::ui
