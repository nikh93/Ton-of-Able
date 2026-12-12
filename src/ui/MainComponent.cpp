#include "MainComponent.h"
#include "daw/Accompaniment.h"
#include "daw/GuitarSampler.h"
#include "daw/Organ.h"
#include "ui/arrangement/OrganEditor.h"
#include "daw/SampleKit.h"
#include "ui/rig/ChainBlocks.h"
#include "ui/components/BrandLogo.h"
#include "audio/setup/SimulatedDevices.h"
#include "ui/settings/UpdatePage.h"

namespace
{
using Theme = nam::ui::AmberTheme;

// MSVC can interpret plain narrow literals using the active Windows code page.
// Make every German UI string unambiguously UTF-8 before handing it to JUCE.
juce::String uiText(const char* utf8Text)
{
    return juce::String(juce::CharPointer_UTF8(utf8Text));
}
}

namespace
{
/** What the settings page "Ordner & Programme" shows and does. */
struct SettingsActions
{
    std::function<juce::File()> modelFolder, ffmpeg;
    std::function<void()> openModelFolder, chooseModelFolder, rescanModelFolder, adoptModels, chooseFfmpeg;
    std::function<double()> latencyOffset;
    std::function<void(double)> setLatencyOffset;
    std::function<bool()> autoFreeze;
    std::function<void(bool)> setAutoFreeze;
    // Amp pictures. tone3000State: 0 signing in is not available, 1 signed out, 2 signed in, 3 waiting for the browser.
    std::function<juce::String()> ampImageSummary;
    std::function<bool()> ampImagesAuto;
    std::function<void(bool)> setAmpImagesAuto;
    std::function<void()> retryAmpImages, openAmpImageFolder, toggleTone3000;
    std::function<int()> tone3000State;
};

/** Model folder, FFmpeg, the recording offset and the amp pictures: the settings that used to sit in three menus. */
class GeneralSettingsPage final : public juce::Component, private juce::Timer
{
public:
    explicit GeneralSettingsPage(SettingsActions a) : actions(std::move(a))
    {
        const auto button = [this](juce::TextButton& b, const char* label, std::function<void()>& action)
        {
            b.setButtonText(uiText(label));
            b.onClick = [this, &action] { if (action) action(); refresh(); };
            addAndMakeVisible(b);
        };
        button(openFolder, "Öffnen", actions.openModelFolder);
        button(changeFolder, "Ändern …", actions.chooseModelFolder);
        button(rescanFolder, "Neu einlesen", actions.rescanModelFolder);
        button(adopt, "Verknüpfte Modelle hierher kopieren", actions.adoptModels);
        button(pickFfmpeg, "Auswählen …", actions.chooseFfmpeg);
        adopt.setTooltip(uiText("Kopiert Modelle und IRs, die außerhalb liegen, in den Modellordner. Mitgelieferte Dateien bleiben, wo sie sind."));
        button(retryImages, "Nicht gefundene erneut suchen", actions.retryAmpImages);
        button(openImages, "Ordner öffnen", actions.openAmpImageFolder);
        button(account, "", actions.toggleTone3000);
        retryImages.setTooltip(uiText("Vergisst, für welche Amps kein Bild gefunden wurde, und sucht für alle Amps ohne Bild noch einmal."));
        autoImages.setButtonText(uiText("Bilder der Amps beim Start automatisch von TONE3000 laden"));
        autoImages.onClick = [this]
        {
            if (actions.setAmpImagesAuto)
                actions.setAmpImagesAuto(autoImages.getToggleState());
            refresh();
        };
        addAndMakeVisible(autoImages);
        autoFreezeToggle.setButtonText(uiText("Audiospuren mit eigener Effektkette automatisch einfrieren"));
        autoFreezeToggle.onClick = [this]
        {
            if (actions.setAutoFreeze)
                actions.setAutoFreeze(autoFreezeToggle.getToggleState());
            refresh();
        };
        addAndMakeVisible(autoFreezeToggle);
        freezeHelp.setText(uiText("Aufnahmen spielen dann als fertige Datei statt dauernd durch Amp und Effekte; importiertes Audio rechnet JamFoundry vor, wenn die Wiedergabe ruht. "
                                  "Das trockene Original und die Kette bleiben erhalten. Klick auf ❄ taut auf, die Spur bleibt dann live."), juce::dontSendNotification);
        for (auto* label : { &folderPath, &ffmpegPath, &imagesSummary })
        {
            label->setFont(Theme::font(13.5f));
            label->setColour(juce::Label::textColourId, Theme::text());
            label->setMinimumHorizontalScale(0.7f);
            addAndMakeVisible(*label);
        }
        for (auto* label : { &folderHelp, &ffmpegHelp, &latencyHelp, &freezeHelp, &imagesHelp })
        {
            label->setFont(Theme::font(12.5f));
            label->setColour(juce::Label::textColourId, Theme::subduedText());
            label->setJustificationType(juce::Justification::topLeft);
            addAndMakeVisible(*label);
        }
        folderHelp.setText(uiText("Importierte NAM-Modelle und Cabinet-IRs werden hierher kopiert. Importiert wird in der Bibliothek oder über die Auswahllisten im Rig."), juce::dontSendNotification);
        ffmpegHelp.setText(uiText("Nur nötig für AAC, Opus, MP3-Export und den Ton aus Videos. Liegt ffmpeg neben dem Programm oder im PATH, wird es von selbst gefunden."), juce::dontSendNotification);
        latencyHelp.setText(uiText("Die Treiberlatenz wird automatisch ausgeglichen. Liegen Aufnahmen trotzdem zu spät (+) oder zu früh (–), hier korrigieren. Der Wert wird mit dem Projekt gespeichert."), juce::dontSendNotification);
        latency.setSliderStyle(juce::Slider::IncDecButtons);
        latency.setRange(-500.0, 500.0, 0.1);
        latency.setTextValueSuffix(" ms");
        latency.setTextBoxStyle(juce::Slider::TextBoxLeft, false, 90, 26);
        latency.onValueChange = [this] { if (actions.setLatencyOffset) actions.setLatencyOffset(latency.getValue()); };
        addAndMakeVisible(latency);
        refresh();
        startTimer(700);
    }

    void refresh()
    {
        if (actions.modelFolder) folderPath.setText(actions.modelFolder().getFullPathName(), juce::dontSendNotification);
        if (actions.ffmpeg)
        {
            const auto file = actions.ffmpeg();
            ffmpegPath.setText(file.existsAsFile() ? file.getFullPathName() : uiText("nicht gefunden"), juce::dontSendNotification);
        }
        if (actions.latencyOffset && ! latency.isMouseOverOrDragging(true) && ! latency.hasKeyboardFocus(true))
            latency.setValue(actions.latencyOffset(), juce::dontSendNotification);
        if (actions.ampImagesAuto) autoImages.setToggleState(actions.ampImagesAuto(), juce::dontSendNotification);
        if (actions.autoFreeze) autoFreezeToggle.setToggleState(actions.autoFreeze(), juce::dontSendNotification);
        if (actions.ampImageSummary) imagesSummary.setText(actions.ampImageSummary(), juce::dontSendNotification);
        const auto accountState = actions.tone3000State ? actions.tone3000State() : 0;
        account.setVisible(accountState != 0);
        account.setButtonText(uiText(accountState == 2 ? "TONE3000 trennen" : accountState == 3 ? "Anmeldung abbrechen" : "Mit TONE3000 verbinden …"));
        imagesHelp.setText(uiText("Die Bilder kommen von den TONE3000-Seiten der Amps, werden einmal geladen und auf diesem Rechner gespeichert. "
                                  "Findet sich keins, merkt sich JamFoundry das und sucht nicht erneut. Im Rig klappt ein Klick auf das kleine Bild neben „AMP“ es auf; "
                                  "ein Rechtsklick darauf wählt ein eigenes Bild.")
                           + uiText(accountState == 0 ? "" : accountState == 2 ? " Eigene Modelle werden über die TONE3000-Suche gefunden."
                                                                                : " Für eigene Modelle sucht JamFoundry bei TONE3000 – das geht nur angemeldet."),
                           juce::dontSendNotification);
    }

    /** Everything fits into this height; in a smaller window the page scrolls. */
    static constexpr int idealHeight = 14 + 168 + 12 + 132 + 12 + 132 + 12 + 124 + 12 + 204 + 14;

    void paint(juce::Graphics& g) override
    {
        for (const auto& [area, caption] : { std::pair { folderCard, "MODELLORDNER" }, std::pair { ffmpegCard, "FFMPEG" },
                                             std::pair { latencyCard, "AUFNAHME-LATENZ" }, std::pair { freezeCard, "SPUREN EINFRIEREN" },
                                             std::pair { imagesCard, "AMP-BILDER" } })
        {
            Theme::drawCard(g, area.toFloat());
            Theme::drawCaption(g, caption, area.reduced(16, 0).removeFromTop(36));
        }
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced(14);
        folderCard = area.removeFromTop(168);
        area.removeFromTop(12);
        ffmpegCard = area.removeFromTop(132);
        area.removeFromTop(12);
        latencyCard = area.removeFromTop(132);
        area.removeFromTop(12);
        freezeCard = area.removeFromTop(124);
        area.removeFromTop(12);
        imagesCard = area.removeFromTop(204);
        {
            auto card = freezeCard.reduced(16, 0).withTrimmedTop(36);
            autoFreezeToggle.setBounds(card.removeFromTop(26));
            card.removeFromTop(4);
            freezeHelp.setBounds(card.removeFromTop(48));
        }
        {
            auto card = imagesCard.reduced(16, 0).withTrimmedTop(36);
            autoImages.setBounds(card.removeFromTop(26));
            card.removeFromTop(2);
            imagesSummary.setBounds(card.removeFromTop(24));
            card.removeFromTop(2);
            imagesHelp.setBounds(card.removeFromTop(58));
            card.removeFromTop(6);
            auto row = card.removeFromTop(30);
            retryImages.setBounds(row.removeFromLeft(230)); row.removeFromLeft(6);
            openImages.setBounds(row.removeFromLeft(120));
            account.setBounds(row.removeFromRight(juce::jmin(220, row.getWidth())));
        }
        {
            auto card = folderCard.reduced(16, 0).withTrimmedTop(36);
            folderPath.setBounds(card.removeFromTop(26));
            folderHelp.setBounds(card.removeFromTop(40));
            card.removeFromTop(6);
            auto row = card.removeFromTop(30);
            openFolder.setBounds(row.removeFromLeft(90)); row.removeFromLeft(6);
            changeFolder.setBounds(row.removeFromLeft(100)); row.removeFromLeft(6);
            rescanFolder.setBounds(row.removeFromLeft(120)); row.removeFromLeft(6);
            adopt.setBounds(row.removeFromLeft(juce::jmin(280, row.getWidth())));
        }
        {
            auto card = ffmpegCard.reduced(16, 0).withTrimmedTop(36);
            auto row = card.removeFromTop(30);
            pickFfmpeg.setBounds(row.removeFromRight(120));
            row.removeFromRight(8);
            ffmpegPath.setBounds(row);
            card.removeFromTop(6);
            ffmpegHelp.setBounds(card.removeFromTop(44));
        }
        {
            auto card = latencyCard.reduced(16, 0).withTrimmedTop(36);
            latency.setBounds(card.removeFromTop(30).removeFromLeft(200));
            card.removeFromTop(6);
            latencyHelp.setBounds(card.removeFromTop(44));
        }
    }

private:
    void timerCallback() override { if (isShowing()) refresh(); }

    SettingsActions actions;
    juce::Rectangle<int> folderCard, ffmpegCard, latencyCard, freezeCard, imagesCard;
    juce::Label folderPath, ffmpegPath, folderHelp, ffmpegHelp, latencyHelp, freezeHelp, imagesSummary, imagesHelp;
    juce::TextButton openFolder, changeFolder, rescanFolder, adopt, pickFfmpeg, retryImages, openImages, account;
    juce::ToggleButton autoImages, autoFreezeToggle;
    juce::Slider latency;
};

/** Lets a settings page scroll when the window is lower than the page. */
struct ScrollingSettingsPage final : juce::Viewport
{
    explicit ScrollingSettingsPage(juce::Component& content, int idealHeight) : page(content), height(idealHeight)
    {
        setViewedComponent(&page, false);
        setScrollBarsShown(true, false);
    }
    void resized() override
    {
        juce::Viewport::resized();
        page.setSize(getMaximumVisibleWidth(), juce::jmax(height, getHeight()));
    }
    juce::Component& page;
    int height;
};

// One settings window for everything global: audio device, folders and programs, plugins.
// A plain DocumentWindow like the app's other windows: juce::DialogWindow
// brings its own desktop scale handling, and with Windows display scaling
// its clicks landed vertically offset from the drawn controls.
class SettingsDialog final : public juce::DocumentWindow
{
public:
    enum Page { audioPage = 0, generalPage = 1, pluginPage = 2, updatePage = 3 };

    SettingsDialog(juce::AudioDeviceManager& manager, const juce::File& logFile, SettingsActions actions, juce::Component& plugins, std::function<void()> closed,
                   std::function<void()> runAssistant, update::Updater& updater, std::function<void()> quitApp)
        : juce::DocumentWindow("Einstellungen", Theme::surface(), closeButton), onClosed(std::move(closed))
    {
        setUsingNativeTitleBar(true);
        audio = std::make_unique<AudioContent>(manager, logFile, std::move(runAssistant));
        general = std::make_unique<GeneralSettingsPage>(std::move(actions));
        generalScroll = std::make_unique<ScrollingSettingsPage>(*general, GeneralSettingsPage::idealHeight);
        updates = std::make_unique<nam::ui::UpdatePage>(updater, std::move(quitApp));
        tabs.setTabBarDepth(36);
        tabs.setOutline(0);
        tabs.addTab("Audio", Theme::surface(), audio.get(), false);
        tabs.addTab(uiText("Ordner & Programme"), Theme::surface(), generalScroll.get(), false);
        tabs.addTab("Plugins", Theme::surface(), &plugins, false);
        tabs.addTab("Updates", Theme::surface(), updates.get(), false);
        // The window keeps its own size; the device panel grows inside a scroll area
        // instead of resizing the window from within whenever devices change.
        setContentNonOwned(&tabs, false);
        setResizable(true, false);
        setResizeLimits(680, 460, 1600, 1200);
    }

    void showPage(Page page) { tabs.setCurrentTabIndex(page); }
    [[nodiscard]] juce::Component& audioContent() { return *audio; }
    [[nodiscard]] juce::Component& generalContent() { return *general; }
    [[nodiscard]] juce::Component& updateContent() { return *updates; }

    void parentHierarchyChanged() override { DocumentWindow::parentHierarchyChanged(); nam::ui::useDarkTitleBar(*this); }
    void closeButtonPressed() override
    {
        if (onClosed) onClosed();
    }

    bool keyPressed(const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::escapeKey)
        {
            closeButtonPressed();
            return true;
        }
        return DocumentWindow::keyPressed(key);
    }

private:
    struct AudioContent final : juce::Component
    {
        AudioContent(juce::AudioDeviceManager& manager, const juce::File& logFile, std::function<void()> runAssistant)
            : selector(manager, 1, 16, 2, 2, false, false, false, false)
        {
            assistant.setButtonText(uiText("Einrichtungsassistent …"));
            assistant.setTooltip(uiText("Interface wählen, schnellsten Treiber finden, Latenz messen und Gitarre einpegeln"));
            assistant.onClick = std::move(runAssistant);
            addAndMakeVisible(assistant);
            viewport.setViewedComponent(&selector, false);
            viewport.setScrollBarsShown(true, false);
            addAndMakeVisible(viewport);
            openLog.setButtonText(uiText("Protokoll-Ordner öffnen"));
            openLog.setTooltip(logFile.getFullPathName());
            openLog.onClick = [logFile] { logFile.revealToUser(); };
            addAndMakeVisible(openLog);
        }
        void resized() override
        {
            auto bounds = getLocalBounds();
            auto row = bounds.removeFromBottom(36).reduced(8, 5);
            openLog.setBounds(row.removeFromRight(200));
            assistant.setBounds(row.removeFromLeft(210));
            viewport.setBounds(bounds);
            selector.setSize(viewport.getMaximumVisibleWidth(), std::max(selector.getHeight(), bounds.getHeight()));
        }
        juce::AudioDeviceSelectorComponent selector;
        juce::Viewport viewport;
        juce::TextButton openLog, assistant;
    };
    juce::TabbedComponent tabs { juce::TabbedButtonBar::TabsAtTop };
    std::unique_ptr<AudioContent> audio;
    std::unique_ptr<GeneralSettingsPage> general;
    std::unique_ptr<ScrollingSettingsPage> generalScroll;
    std::unique_ptr<nam::ui::UpdatePage> updates;
    std::function<void()> onClosed;
};
// A track's own chain remembers which assets it has loaded, so knob edits
// never reload NAM models, IRs or VST3 plugins.
struct TrackRig final : RigChain
{
    juce::String namId, irId;
};

// Shows a drum track's VST3 instrument GUI. Keeps the instrument alive until
// the editor is gone, because plugins must outlive their editors.
class InstrumentEditorWindow final : public juce::DocumentWindow
{
public:
    InstrumentEditorWindow(std::shared_ptr<PluginInstrument> owner, juce::AudioProcessorEditor* editor)
        : DocumentWindow(owner->name(), Theme::surface(), closeButton), instrument(std::move(owner))
    {
        setUsingNativeTitleBar(true);
        setContentOwned(editor, true);
        setResizable(editor->isResizable(), false);
        centreWithSize(getWidth(), getHeight());
    }
    ~InstrumentEditorWindow() override { clearContentComponent(); }
    void parentHierarchyChanged() override { DocumentWindow::parentHierarchyChanged(); nam::ui::useDarkTitleBar(*this); }
    void closeButtonPressed() override { setVisible(false); }

private:
    std::shared_ptr<PluginInstrument> instrument;
};

// The drawbars and switches of a track's built-in tonewheel organ.
class OrganEditorWindow final : public juce::DocumentWindow
{
public:
    OrganEditorWindow(daw::ArrangementController& controller, const juce::Uuid& trackId)
        : DocumentWindow(uiText("Hammond-Orgel"), Theme::surface(), closeButton)
    {
        setUsingNativeTitleBar(true);
        setContentOwned(new nam::ui::OrganEditor(controller, trackId), true);
        setResizable(false, false);
        centreWithSize(getWidth(), getHeight());
    }
    void parentHierarchyChanged() override { DocumentWindow::parentHierarchyChanged(); nam::ui::useDarkTitleBar(*this); }
    void closeButtonPressed() override { setVisible(false); }
};

class ShortcutWindow final : public juce::DocumentWindow
{
public:
    explicit ShortcutWindow(juce::KeyPressMappingSet& mappings)
        : DocumentWindow(uiText("Tastenkürzel"), Theme::surface(), closeButton)
    {
        setUsingNativeTitleBar(true);
        setContentOwned(new nam::ui::ShortcutEditor(mappings), true);
        setResizable(true, false);
        setResizeLimits(520, 480, 1200, 1400);
        centreWithSize(getWidth(), getHeight());
    }
    void parentHierarchyChanged() override { DocumentWindow::parentHierarchyChanged(); nam::ui::useDarkTitleBar(*this); }
    void closeButtonPressed() override { setVisible(false); }
};

class PedalWindow final : public juce::DocumentWindow
{
public:
    explicit PedalWindow(NamPedalPanel& panel) : DocumentWindow("NAM-Pedal", Theme::surface(), closeButton)
    {
        setUsingNativeTitleBar(true); setContentNonOwned(&panel,true);
        setResizable(true,false); setResizeLimits(560,300,1200,700); centreWithSize(640,340);
    }
    void parentHierarchyChanged() override { DocumentWindow::parentHierarchyChanged(); nam::ui::useDarkTitleBar(*this); }
    void closeButtonPressed() override { setVisible(false); }
};

}

MainComponent::MainComponent()
{
    Theme::applyTo(lookAndFeel); setLookAndFeel(&lookAndFeel);
    // Separate windows (track effects, plugin rack, call-outs) share the theme.
    juce::LookAndFeel::setDefaultLookAndFeel(&lookAndFeel);
    settingsButton.setTooltip(uiText("Einstellungen: Audio, Modellordner, FFmpeg, Aufnahme-Latenz, Plugins und Updates"));
    shortcutsButton.setTooltip(uiText("Tastenkürzel ansehen und frei belegen (F1)"));
    audioChip.onClick = [this] { showAudioSettings(); };
    audioChip.setTooltip(uiText("Aktuelles Audiogerät – Klick öffnet die Einstellungen"));
    liveHint.setJustificationType(juce::Justification::centredLeft);
    liveHint.setFont(Theme::font(13.5f));
    liveHint.setMinimumHorizontalScale(0.85f);
    addChildComponent(liveHint);
    diagnosticsToggle.setTooltip(uiText("Latenz, Auslastung, Aussetzer und Protokoll"));
    namEnabled.setTooltip(uiText("NAM-Amp an/aus"));
    irEnabled.setTooltip(uiText("Cabinet-IR an/aus (bei Full-Rig-Modellen automatisch aus)"));
    juce::String stateError;
    namLibrary.loadValueTree(audioEngine.appSettings().loadNamLibrary(), &stateError);
    irLibrary.loadValueTree(audioEngine.appSettings().loadIrLibrary(), &stateError);
    presetManager.loadValueTree(audioEngine.appSettings().loadPresetLibrary(), &stateError);
    curatedAmpLibrary.load(defaultAssetsDirectory().getChildFile("curated_catalog.json"), &stateError);
    const auto personalCatalog=defaultAssetsDirectory().getSiblingFile("lead-models").getChildFile("catalog.json");
    if (personalCatalog.existsAsFile()) curatedAmpLibrary.load(personalCatalog,&stateError,true);
    registerBundledDefaults();
    modelFolderRoot = juce::File(audioEngine.appSettings().loadUiState().getProperty("modelFolder").toString());
    if (! juce::File::isAbsolutePath(modelFolderRoot.getFullPathName()) || modelFolderRoot == juce::File())
        modelFolderRoot = ModelFolder::defaultLocation();
    syncModelFolder();
    pedalPanel.addBundledModels(defaultAssetsDirectory().getSiblingFile("pedal-models"));
    pedalPanel.setSize(640, 340);
    configureRigs();
    status.setText(uiText("Bereit"), juce::dontSendNotification); status.setColour(juce::Label::textColourId, Theme::subduedText()); status.setFont(Theme::font(13.5f)); status.setMinimumHorizontalScale(0.9f); addAndMakeVisible(status);
    latency.setColour(juce::Label::textColourId, Theme::subduedText()); latency.setFont(Theme::font(13.5f)); latency.setJustificationType(juce::Justification::centredRight); addAndMakeVisible(latency);
    addAndMakeVisible(audioChip);
    for (juce::TextButton* b : std::initializer_list<juce::TextButton*> { &settingsButton, &shortcutsButton })
    {
        b->setWantsKeyboardFocus(false); // keys belong to the shortcuts (Space, Tab, W ...)
        addAndMakeVisible(*b);
    }
    ampSelector.setTextWhenNothingSelected("AMP");
    ampSelector.setTextWhenNoChoicesAvailable("AMP");
    configurationSelector.setTextWhenNothingSelected("KONFIGURATION");
    configurationSelector.setTextWhenNoChoicesAvailable("KONFIGURATION");
    irSelector.setTextWhenNothingSelected("BOX / IR");
    irSelector.setTextWhenNoChoicesAvailable("BOX / IR");
    irSelector.setTooltip(uiText("Cabinet-IR wählen – der letzte Eintrag importiert eigene Dateien"));
    ampSelector.setTooltip(uiText("Amp wählen: mitgelieferte Amps, darunter eigene Modelle – der letzte Eintrag importiert NAM-Dateien"));
    addAndMakeVisible(ampSelector); addAndMakeVisible(configurationSelector); addAndMakeVisible(irSelector);
    addAndMakeVisible(presetBrowser);
    addAndMakeVisible(effectParameters);
    // The panel on the right edits the block selected in the signal chain; the block's LED switches it.
    effectParameters.setSingleMode(true);
    pitchEditor.setPowerVisible(false);
    pitchEditor.getProperties().set("editorHeight", 236);
    pitchEditor.onChange = [this](const nam::ui::PitchShiftComponent::Settings& settings)
    {
        auto& sound = currentSound;
        sound.pitchSemitones = settings.semitones;
        sound.pitchMix = settings.mix;
        sound.pitchFormantPreserved = settings.formantPreserved;
        sound.pitchHighQuality = settings.highQuality;
        sound.pitchAnalogOctave = settings.analogOctave;
        audioEngine.setPitch(sound.pitchBypassed, settings.semitones, settings.mix, settings.formantPreserved, settings.highQuality, settings.analogOctave);
    };
    pitchEditor.latencyMs = [this]
    {
        auto* device = audioEngine.deviceManager().getCurrentAudioDevice();
        return device != nullptr && device->getCurrentSampleRate() > 0.0
            ? audioEngine.pitchLatencySamples() * 1000.0 / device->getCurrentSampleRate() : 0.0;
    };
    graphicEqEditor.setPowerVisible(false);
    graphicEqEditor.getProperties().set("editorHeight", 340);
    graphicEqEditor.onChange = [this](bool, const std::array<float, 10>& bands) { applyGraphicEq(currentSound.graphicEqBypassed, bands); };
    addAndMakeVisible(namBrowser); addAndMakeVisible(irBrowser);
    namBrowser.setVisible(false); irBrowser.setVisible(false);
    addAndMakeVisible(namEnabled); addAndMakeVisible(irEnabled); configureMainControls();
    for (auto* toggle : { &wahEnabled, &chorusEnabled, &delayEnabled, &reverbEnabled }) addAndMakeVisible(*toggle);
    effectParameters.onStateChanged = [this](const SoundState& state)
    {
        const auto ampState = captureSoundState(false);
        // The panel moves only the compressor (pedal or studio position); the
        // rest of the chain stays as edited in the signal chain.
        auto layout = currentSound.layout;
        currentSound = state;
        currentSound.retainAmpFrom(ampState);
        if (state.layout.compressorBeforeAmp() != layout.compressorBeforeAmp())
            layout.setCompressorBeforeAmp(state.layout.compressorBeforeAmp());
        currentSound.layout = layout;
        audioEngine.rigChain().setLayout(layout);
        wahEnabled.setToggleState(!state.autoWahBypassed, juce::dontSendNotification);
        chorusEnabled.setToggleState(!state.chorusBypassed, juce::dontSendNotification);
        delayEnabled.setToggleState(!state.delayBypassed, juce::dontSendNotification);
        reverbEnabled.setToggleState(!state.reverbBypassed, juce::dontSendNotification);
        audioEngine.applyEffectState(currentSound);
        updateChainStrip();
    };
    diagnosticsToggle.setClickingTogglesState(true);
    diagnosticsToggle.setWantsKeyboardFocus(false);
    addAndMakeVisible(diagnosticsToggle);
    addAndMakeVisible(diagnosticsPanel);
    diagnosticsPanel.setVisible(false);
    diagnosticsPanel.setReporter(&problemReporter);
    addChildComponent(captureOverlay);
    for (auto* c : { &inputGain, &bass, &mid, &treble, &outputGain }) addAndMakeVisible(*c);
    inputMeter.setLabel("IN"); outputMeter.setLabel("OUT"); addAndMakeVisible(inputMeter); addAndMakeVisible(outputMeter);
    levelHistory.setLabels("Eingang", "Ausgang");
    addChildComponent(levelHistory);
    // The amp's picture: above the amp card's controls, which it passes while it unfolds.
    ampImagePanel.onToggle = [this] { setAmpImageShown(! ampImageShown); };
    ampImagePanel.onMenu = [this] { showAmpImageMenu(); };
    ampImagePanel.onOpenPage = [this]
    {
        if (const auto* record = ampImages.find(currentAmpIdentity().key); record != nullptr && record->pageUrl.startsWith("https://www.tone3000.com/"))
            juce::URL(record->pageUrl).launchInDefaultBrowser();
    };
    addAndMakeVisible(ampImagePanel);
    settingsButton.onClick = [this] { showSettings(1); };
    shortcutsButton.onClick = [this] { showShortcuts(); };
    namEnabled.setToggleState(true, juce::dontSendNotification); irEnabled.setToggleState(true, juce::dontSendNotification);
    namEnabled.onClick = [this] { currentSound.namBypassed = !namEnabled.getToggleState(); audioEngine.setNamBypassed(currentSound.namBypassed); };
    irEnabled.onClick = [this] { currentSound.irBypassed = !irEnabled.getToggleState(); audioEngine.setIrBypassed(currentSound.irBypassed); };
    wahEnabled.onClick = [this] { audioEngine.setAutoWahBypassed(!wahEnabled.getToggleState()); currentSound.autoWahBypassed = !wahEnabled.getToggleState(); };
    chorusEnabled.onClick = [this] { audioEngine.setChorusBypassed(!chorusEnabled.getToggleState()); currentSound.chorusBypassed = !chorusEnabled.getToggleState(); };
    delayEnabled.onClick = [this] { audioEngine.setDelayBypassed(!delayEnabled.getToggleState()); currentSound.delayBypassed = !delayEnabled.getToggleState(); };
    reverbEnabled.onClick = [this] { audioEngine.setReverbBypassed(!reverbEnabled.getToggleState()); currentSound.reverbBypassed = !reverbEnabled.getToggleState(); };
    diagnosticsToggle.onClick = [this]
    {
        diagnosticsPanel.setVisible(diagnosticsToggle.getToggleState());
        if (diagnosticsPanel.isVisible())
            diagnosticsPanel.toFront(false);
        resized();
    };
    auto configureLibraryBrowser = [this](nam::ui::LibraryBrowser& browser, LibraryManager& library, bool nam)
    {
        nam::ui::LibraryBrowser::Callbacks callbacks;
        callbacks.onSelect = [this, &library, nam](const LibraryItem& item)
        {
            if (nam) { currentSound.namId = item.id.toString(); currentSound.ampId = "user-models"; currentSound.configurationId = item.displayName; audioEngine.loadNamAsync(item.linkedFile); }
            else { currentSound.irId = item.id.toString(); audioEngine.loadIr(item.linkedFile); }
            showLibrarySelection(currentSound);
        };
        callbacks.onImport = [this, &library, nam](const juce::File& file)
        {
            for (const auto& item : library.items())
                if (item.linkedFile == file)
                {
                    if (nam) { currentSound.namId = item.id.toString(); currentSound.ampId = "user-models"; currentSound.configurationId = item.displayName; audioEngine.loadNamAsync(file); }
                    else { currentSound.irId = item.id.toString(); audioEngine.loadIr(file); }
                    break;
                }
            auto& settings = audioEngine.appSettings();
            if (nam) settings.saveNamLibrary(namLibrary.toValueTree()); else settings.saveIrLibrary(irLibrary.toValueTree());
            settings.flush();
        };
        callbacks.onRelink = [this, nam](const LibraryItem& item, const juce::File& file)
        {
            if (nam && currentSound.namId == item.id.toString()) audioEngine.loadNamAsync(file);
            if (!nam && currentSound.irId == item.id.toString()) audioEngine.loadIr(file);
        };
        callbacks.onRename = [this, nam](const LibraryItem&, const juce::String&)
        { if (nam) audioEngine.appSettings().saveNamLibrary(namLibrary.toValueTree()); else audioEngine.appSettings().saveIrLibrary(irLibrary.toValueTree()); refreshModelSelectors(); };
        callbacks.onTagsEdited = [this, nam](const LibraryItem&, const juce::StringArray&)
        {
            if (nam) audioEngine.appSettings().saveNamLibrary(namLibrary.toValueTree());
            else audioEngine.appSettings().saveIrLibrary(irLibrary.toValueTree());
        };
        callbacks.onDelete = [this, nam](const LibraryItem&)
        {
            if (nam) audioEngine.appSettings().saveNamLibrary(namLibrary.toValueTree());
            else audioEngine.appSettings().saveIrLibrary(irLibrary.toValueTree());
            refreshModelSelectors();
        };
        callbacks.onError = [this](const juce::String& error) { status.setText(error, juce::dontSendNotification); };
        callbacks.onImportFiles = [this, nam](const juce::Array<juce::File>& files) { importModels(files, nam); };
        browser.setCallbacks(std::move(callbacks));
        browser.refresh();
    };
    configureLibraryBrowser(namBrowser, namLibrary, true);
    configureLibraryBrowser(irBrowser, irLibrary, false);
    for (auto* browser : { &namBrowser, &irBrowser })
    {
        browser->setActionsVisible(false);
        browser->onActivity = [this, browser] { activeLibrary = browser; updateLibraryActions(); };
        browser->onSelectionStateChanged = [this] { updateLibraryActions(); };
    }
    libraryRelink.setButtonText(uiText("Neu verknüpfen"));
    libraryImport.setTooltip(uiText("Dateien oder Ordner in die markierte Liste importieren – sie werden in den Modellordner kopiert"));
    libraryRelink.setTooltip(uiText("Fehlende Datei neu verknüpfen"));
    libraryTags.setTooltip(uiText("Schlagwörter zum Suchen, durch Komma getrennt"));
    libraryDelete.setTooltip(uiText("Eintrag aus der Bibliothek entfernen – die Datei bleibt erhalten"));
    libraryImport.setColour(juce::TextButton::buttonColourId, Theme::amber());
    libraryImport.setColour(juce::TextButton::textColourOffId, Theme::onText());
    libraryDelete.setColour(juce::TextButton::textColourOffId, Theme::danger());
    libraryImport.onClick = [this] { activeLibrary->showImportMenu(libraryImport); };
    libraryRename.onClick = [this] { activeLibrary->renameSelected(); };
    libraryTags.onClick = [this] { activeLibrary->editTags(); };
    libraryRelink.onClick = [this] { activeLibrary->relinkFile(); };
    libraryDelete.onClick = [this] { activeLibrary->eraseSelected(); };
    for (auto* button : { &libraryImport, &libraryRename, &libraryTags, &libraryRelink, &libraryDelete })
        addChildComponent(*button);
    updateLibraryActions();
    configurePresetBrowser();
    configureCuratedSelectors();
    const auto savedRack = audioEngine.appSettings().loadUiState().getChildWithName("vst3Rack");
    if (const auto lastPreset = audioEngine.appSettings().loadLastPreset())
        if (const auto* preset = presetManager.find(*lastPreset))
        {
            setLoadedPreset(*lastPreset);
            presetBrowser.setSelectedPreset(*lastPreset);
            applySoundState(preset->sound);
        }
        else
            audioEngine.appSettings().clearLastPreset();
    pluginCatalog = PluginCatalog::fromUiState(audioEngine.appSettings().loadUiState());
    if (savedRack.isValid())
    {
        // Settings from before the editable chain: the pedal, the known plugins
        // and the two VST3 slots, which become blocks of the chain.
        if (const auto pedal = savedRack.getChildWithName("namPedal"); pedal.isValid())
            pedalPanel.restoreSaved(pedal);
        for (const auto& entry : savedRack.getChildWithName("knownVst3"))
            if (const auto xml = entry.createXml())
            {
                juce::PluginDescription description;
                if (description.loadFromXml(*xml))
                    pluginCatalog.plugins.add(description);
            }
        auto layout = currentSound.layout;
        const auto addSlot = [&layout](const juce::ValueTree& state, int position)
        {
            if (! state.hasProperty("descriptionXml"))
                return;
            chain::Node node;
            node.kind = "vst3";
            node.plugin = state.createCopy();
            node.bypassed = state.getProperty("bypassed", false);
            if (const auto xml = juce::parseXML(state.getProperty("descriptionXml").toString()))
                node.name = xml->getStringAttribute("name");
            layout.add(node, position);
        };
        addSlot(savedRack.getChildWithName("pre").getChild(0), layout.serialIndex("pedal"));
        addSlot(savedRack.getChildWithName("post").getChild(0), static_cast<int>(layout.serial.size()));
        applyLayout(layout);
    }
    if (!audioEngine.appSettings().loadLastPreset())
        if (const auto saved=audioEngine.appSettings().loadUiState().getChildWithName("lastRigSound").getChild(0); saved.isValid())
            if (auto sound=SoundState::fromValueTree(saved); sound && (sound->rigId.isEmpty() || rigLibrary.find(sound->rigId)))
                applySoundState(*sound);
    configureArrangement();
    // Recordings are shifted by the interface's measured latency once the assistant has measured it.
    arrangementController.setMeasuredDeviceLatency([this] { return audioEngine.measuredRoundTripSamples(); });
    setUpCommands();
    wahMouseTimer.startTimerHz(60);
    startTimerHz(4);
    updateAudioChip();
    {
        const auto uiState = audioEngine.appSettings().loadUiState();
        ampImagesAuto = uiState.getProperty("ampImagesAuto", true);
        arrangementController.setAutoFreeze(uiState.getProperty("autoFreeze", true));
        ampImageShown = uiState.getProperty("ampImageShown", false);
        ampImageReveal = ampImageShown ? 1.0f : 0.0f;
        ampImages.load();
        tone3000Session = tone3000::Session::fromJson(juce::JSON::parse(tone3000SessionFile().loadFileAsString()));
        ampImageFetcher.setAccount(tone3000::clientId(), tone3000Session);
        ampImageFetcher.onResult = [this](const AmpImageFetcher::Result& result) { handleAmpImageResult(result); };
        ampImageFetcher.onSessionChanged = [this](const tone3000::Session& session) { setTone3000Session(session); };
        tone3000SignIn.onChange = [this] { tone3000SignInChanged(); };
        refreshAmpImage();
        // Missing pictures are fetched once the app is up; nothing waits for them.
        juce::Timer::callAfterDelay(1500, [self = juce::Component::SafePointer<MainComponent>(this)]
        {
            if (self != nullptr)
                self->startAmpImageLookup();
        });
    }
    setSize(1280, 800);
    if (pluginCatalog.plugins.isEmpty())
        scanPlugins({}, {});

    updater = std::make_unique<update::Updater>(JAMFOUNDRY_VERSION);
    // After an update the new version (or the old one, if it failed) says how it went.
    if (const auto outcome = update::Updater::finishedUpdate(JAMFOUNDRY_VERSION); outcome.happened)
    {
        audioEngine.diagnosticLog().log(outcome.succeeded ? Logger::Level::info : Logger::Level::warning, "[Update] " + outcome.message);
        status.setText(outcome.message, juce::dontSendNotification);
        if (! outcome.succeeded)
            juce::AlertWindow::showAsync(juce::MessageBoxOptions()
                                             .withIconType(juce::MessageBoxIconType::WarningIcon)
                                             .withTitle("Update")
                                             .withMessage(outcome.message + uiText("\n\nDie bisherige Version läuft weiter. Unter Einstellungen > Updates kannst du es noch einmal versuchen."))
                                             .withButton("OK"),
                                         nullptr);
    }
}

namespace
{
/** A sound's tree as text, without the long opaque values (plugin states). */
juce::String readableTree(const juce::ValueTree& tree)
{
    if (! tree.isValid())
        return "(keiner)";
    auto copy = tree.createCopy();
    const std::function<void(juce::ValueTree&)> shorten = [&shorten](juce::ValueTree& node)
    {
        for (int index = 0; index < node.getNumProperties(); ++index)
        {
            const auto name = node.getPropertyName(index);
            if (const auto value = node[name].toString(); value.length() > 300)
                node.setProperty(name, "(" + juce::String(value.length()) + " Zeichen)", nullptr);
        }
        for (auto child : node)
            shorten(child);
    };
    shorten(copy);
    return copy.toXmlString(juce::XmlElement::TextFormat().withoutHeader()).trim();
}
}

juce::String MainComponent::problemReportState()
{
    juce::StringArray lines;
    lines.add("JamFoundry " + juce::String(JAMFOUNDRY_VERSION) + ", Build " + juce::String(__DATE__) + " " + juce::String(__TIME__));
    lines.add("System: " + juce::SystemStats::getOperatingSystemName() + (juce::SystemStats::isOperatingSystem64Bit() ? " (64 Bit)" : " (32 Bit)")
              + ", " + juce::SystemStats::getCpuModel() + ", " + juce::String(juce::SystemStats::getNumPhysicalCpus()) + " Kerne / "
              + juce::String(juce::SystemStats::getNumCpus()) + " Threads, " + juce::String(juce::SystemStats::getMemorySizeInMegabytes()) + " MB RAM");
    lines.add("Audio: " + audioEngine.describeAudioSetup());
    lines.add(uiText("Latenz (geschätzt): ") + juce::String(audioEngine.estimatedLatencyMilliseconds(), 1) + " ms, davon Rig "
              + juce::String(audioEngine.rigLatencySamples()) + " Samples");
    const auto load = audioEngine.performanceSnapshot();
    lines.add("Audiothread seit dem Start: Auslastung " + juce::String(load.realtimeLoad * 100.0, 1) + " %, Block im Mittel "
              + juce::String(load.averageMilliseconds, 2) + " ms, Spitze " + juce::String(load.peakMilliseconds, 2) + " ms, "
              + juce::String(load.processedBlocks) + uiText(" Blöcke, ") + juce::String(load.xruns) + " Aussetzer");
    if (const auto error = audioEngine.lastError(); error.isNotEmpty())
        lines.add("Letzter Fehler: " + error);

    lines.add({});
    lines.add("LIVE-RIG");
    lines.add("Amp-Modell: " + audioEngine.activeNamName() + ", Box/IR: " + audioEngine.activeIrName()
              + (audioEngine.activeNamPedalName().isNotEmpty() ? ", Pedal-Modell: " + audioEngine.activeNamPedalName() : juce::String()));
    lines.add(readableTree(captureSoundState(false).toValueTree()));

    const auto& state = arrangementController.state();
    lines.add({});
    lines.add("PROJEKT");
    const auto project = arrangementController.projectFile();
    lines.add("Datei: " + (project == juce::File() ? juce::String("(ungespeichert)") : project.getFullPathName()));
    lines.add(juce::String(state.sampleRate, 0) + " Hz, " + juce::String(state.bpm, 2) + " BPM, " + juce::String(state.beatsPerBar) + "/" + juce::String(state.beatUnit)
              + (state.loopEnabled ? ", Schleife an" : "") + (audioEngine.arrangement().isPlaying() ? uiText(", läuft") : ", steht")
              + (audioEngine.arrangement().isRecording() ? ", nimmt auf" : ""));
    int number = 0;
    for (const auto& track : state.tracks)
    {
        ++number;
        const auto kind = track.isReturn() ? juce::String("Return") : track.drums ? juce::String("Drums") : track.midi ? juce::String("MIDI")
                        : track.inputChannel >= 0 ? "Audio, Eingang " + juce::String(track.inputChannel + 1) : juce::String("Audio, Rig");
        const auto chainOn = track.fx->processor != nullptr && track.fx->enabled.load();
        const auto condition = track.isFrozen(state) ? juce::String("eingefroren (gerendert)")
                             : track.restsOnPrints() ? juce::String("eingefroren (spielt die Aufnahmen mit Sound)")
                             : track.playsOriginals() ? juce::String("aufgetaut (trockene Originale durch die Kette)")
                             : juce::String("live");
        lines.add({});
        lines.add("Spur " + juce::String(number) + uiText(" „") + track.name + uiText("“: ") + kind + ", " + juce::String(static_cast<int>(track.clips.size())) + " Clips, "
                  + condition + ", Kette " + (chainOn ? "an" : "aus") + (track.accompaniment.has_value() ? ", Begleitung (generiert)" : "")
                  + (track.armed ? ", scharf" : "") + (track.mixer->muted.load() ? ", stumm" : "") + (track.mixer->soloed.load() ? ", solo" : "")
                  + ", " + juce::String(track.mixer->volumeDb.load(), 1) + " dB");
        if (track.hasInstrument())
            lines.add("  Instrument: " + readableTree(track.instrument->settings));
        if (track.fx->settings.isValid())
            lines.add("  Kette: " + readableTree(track.fx->settings));
    }
    return lines.joinIntoString("\n") + "\n";
}

MainComponent::~MainComponent()
{
    intro.reset();
    setupWizard.reset();
    tone3000Prompt.reset();
    tone3000SignIn.cancel();
    stopTimer();
    wahMouseTimer.stopTimer();
    shortcutWindow.reset();
    commandManager.getKeyMappings()->removeChangeListener(this);
    removeKeyListener(commandManager.getKeyMappings());
    instrumentEditors.clear();
    pluginScanPool.removeAllJobs(true, 5000);
    pedalWindow.reset();
    auto& settings = audioEngine.appSettings();
    auto uiState = settings.loadUiState();
    if (!uiState.isValid()) uiState=juce::ValueTree("uiState");
    uiState.removeChild(uiState.getChildWithName("vst3Rack"),nullptr); // migrated into the chain
    arrangementView.autosave();
    uiState.setProperty("modelFolder", modelFolderRoot.getFullPathName(), nullptr);
    uiState.setProperty("ampImagesAuto", ampImagesAuto, nullptr);
    uiState.setProperty("autoFreeze", arrangementController.isAutoFreezeEnabled(), nullptr);
    uiState.setProperty("ampImageShown", ampImageShown, nullptr);
    saveKeyMappings(uiState);
    uiState.removeChild(uiState.getChildWithName("arrangementView"),nullptr);
    auto arrangementState = arrangementView.saveState();
    arrangementState.setProperty("visible", arrangementVisible, nullptr);
    uiState.addChild(arrangementState,-1,nullptr);
    uiState.removeChild(uiState.getChildWithName("lastRigSound"),nullptr);
    {
        // The live sound, chain and plugins included, comes back on the next start.
        juce::ValueTree lastRig("lastRigSound");
        lastRig.addChild(captureSoundState().toValueTree(),-1,nullptr);
        uiState.addChild(lastRig,-1,nullptr);
    }
    pluginEditors.clear(); // plugin windows close before the plugins go away with the engine
    settings.saveUiState(uiState);
    settings.saveNamLibrary(namLibrary.toValueTree());
    settings.saveIrLibrary(irLibrary.toValueTree());
    settings.savePresetLibrary(presetManager.toValueTree());
    settings.flush();
    setLookAndFeel(nullptr);
    juce::LookAndFeel::setDefaultLookAndFeel(nullptr);
}

void MainComponent::configurePresetBrowser()
{
    presetBrowser.setPresetManager(&presetManager);
    presetBrowser.onSave = [this] (const juce::Uuid& id)
    {
        if (! presetManager.replace(id, captureSoundState()))
            return;
        setLoadedPreset(id);
        persistPresetState();
        presetBrowser.refresh();
        status.setText("Sound aktualisiert", juce::dontSendNotification);
    };
    presetBrowser.onSaveAs = [this] (juce::String name)
    {
        if (const auto id = presetManager.create(std::move(name), captureSoundState()))
        {
            setLoadedPreset(*id);
            persistPresetState();
            presetBrowser.setSelectedPreset(*id);
            if (const auto* preset = presetManager.find(*id))
                status.setText("Sound gespeichert: " + preset->name, juce::dontSendNotification);
        }
    };
    presetBrowser.onLoad = [this] (const juce::Uuid& id)
    {
        if (const auto* preset = presetManager.find(id))
        {
            stashSoundForAB();
            setLoadedPreset(id);
            applySoundState(preset->sound);
            persistPresetState();
            status.setText("Sound geladen: " + preset->name, juce::dontSendNotification);
        }
    };
    presetBrowser.onRename = [this] (const juce::Uuid& id, juce::String name)
    {
        if (presetManager.rename(id, std::move(name)))
        {
            persistPresetState();
            presetBrowser.refresh();
            status.setText("Sound umbenannt", juce::dontSendNotification);
        }
    };
    presetBrowser.onDelete = [this] (const juce::Uuid& id)
    {
        const bool wasLoaded = loadedPreset == id;
        if (! presetManager.erase(id))
            return;
        if (wasLoaded)
        {
            loadedPreset = {};
            audioEngine.appSettings().clearLastPreset();
        }
        persistPresetState();
        presetBrowser.setSelectedPreset({});
        status.setText(uiText("Sound gelöscht"), juce::dontSendNotification);
    };
    presetBrowser.onABSelectionChanged = [this] (bool useA) { switchAB(useA); };
    presetBrowser.refresh();
}

void MainComponent::persistPresetState()
{
    auto& settings = audioEngine.appSettings();
    settings.savePresetLibrary(presetManager.toValueTree());
    settings.flush();
}

void MainComponent::setLoadedPreset(const juce::Uuid& id)
{
    loadedPreset = id;
    if (id.isNull())
        audioEngine.appSettings().clearLastPreset();
    else
        audioEngine.appSettings().saveLastPreset(id);
}

void MainComponent::switchAB(bool useA)
{
    if (! abInitialised)
    {
        abState.a = captureSoundState();
        abState.b = abState.a;
        abState.usingA = true;
        abInitialised = true;
    }

    if (useA == abState.usingA)
        return;

    if (abState.usingA)
    {
        abState.a = captureSoundState();
        applySoundState(abState.b);
    }
    else
    {
        abState.b = captureSoundState();
        applySoundState(abState.a);
    }

    abState.usingA = useA;
    presetBrowser.setUsingA(useA);
}

void MainComponent::timerCallback()
{
    const auto latencyMs = audioEngine.estimatedLatencyMilliseconds();
    const auto performance = audioEngine.performanceSnapshot();
    const auto gap = uiText("   ·   ");
    latency.setText(latencyMs >= 0.0
        ? uiText("Latenz ") + juce::String(latencyMs, 1) + " ms" + gap + "Last " + juce::String(juce::roundToInt(performance.realtimeLoad * 100.0)) + " %" + gap + "Aussetzer " + juce::String(performance.xruns)
        : uiText("Kein Audiogerät aktiv"), juce::dontSendNotification);
    if (auto* device = audioEngine.deviceManager().getCurrentAudioDevice(); device != nullptr && device->getCurrentSampleRate() > 0.0)
        latency.setTooltip(uiText("Gesamtlatenz vom Eingang bis zum Ausgang: Ein- und Ausgangspuffer des Treibers plus Effekte mit eigener Latenz. Ein Puffer allein: ")
                           + juce::String(1000.0 * device->getCurrentBufferSizeSamples() / device->getCurrentSampleRate(), 1) + " ms.");
    latency.setColour(juce::Label::textColourId, latencyMs < 0.0 || performance.realtimeLoad > 0.85 ? Theme::amber() : Theme::subduedText());
    updateChainStrip();
    updateAudioChip();
    refreshAmpImage();
    // The hint names the rig's input, which re-amping replaces during playback.
    const auto* reamp = arrangementController.state().reampTrack();
    liveHint.setText(reamp != nullptr
        ? uiText("Re-Amp „") + reamp->name + uiText("“ spielt bei der Wiedergabe statt der Gitarre. Aus: RE-AMP im Spurkopf.")
        : uiText("Die Gitarre spielt live durch das Rig."),
        juce::dontSendNotification);
    liveHint.setTooltip(reamp != nullptr
        ? uiText("Bei der Wiedergabe spielt diese Spur statt der Gitarre durch das Rig; eine scharfgeschaltete Rig-Spur nimmt das Ergebnis auf. Ausschalten: Rechtsklick auf die Spur oder RE-AMP im Spurkopf.")
        : juce::String());
    liveHint.setColour(juce::Label::textColourId, reamp != nullptr ? Theme::amber() : Theme::subduedText());
}

juce::String MainComponent::audioSummary() const
{
    auto* device = audioEngine.deviceManager().getCurrentAudioDevice();
    if (device == nullptr || ! device->isOpen())
        return uiText("Kein Audiogerät – einrichten");
    const auto rate = device->getCurrentSampleRate();
    const auto buffer = device->getCurrentBufferSizeSamples();
    const auto dot = uiText(" · ");
    auto name = device->getName();
    if (! name.containsIgnoreCase(device->getTypeName()))
        name = device->getTypeName() + dot + name;
    const auto kilohertz = rate / 1000.0;
    return name + dot + juce::String(kilohertz, std::abs(kilohertz - std::round(kilohertz)) < 0.01 ? 0 : 1) + " kHz" + dot
         + juce::String(buffer) + " Samples"; // the latency stands once, in the status bar
}

void MainComponent::updateAudioChip()
{
    const auto before = audioChip.idealWidth();
    audioChip.setText(audioSummary());
    // A driver that failed to open (e.g. ASIO "can't create buffers") still has a device object.
    auto* device = audioEngine.deviceManager().getCurrentAudioDevice();
    audioChip.setState(device != nullptr && device->isOpen() ? nam::ui::StatusChip::State::ok
                                                              : nam::ui::StatusChip::State::attention);
    if (audioChip.idealWidth() != before)
        resized();
}

void MainComponent::showAudioSettings() { showSettings(0); }

void MainComponent::adoptLinkedModels()
{
    // Bundled defaults stay where the installer put them.
    const auto bundled = defaultAssetsDirectory().getParentDirectory();
    const auto models = modelFolder().adoptExternal(namLibrary, bundled);
    const auto irs = modelFolder().adoptExternal(irLibrary, bundled);
    audioEngine.appSettings().saveNamLibrary(namLibrary.toValueTree());
    audioEngine.appSettings().saveIrLibrary(irLibrary.toValueTree());
    audioEngine.appSettings().flush();
    namBrowser.refresh();
    irBrowser.refresh();
    status.setText(juce::String(models) + uiText(" NAM-Modelle und ") + juce::String(irs) + uiText(" IRs in den Modellordner kopiert."), juce::dontSendNotification);
}

void MainComponent::chooseFfmpeg()
{
   #if JUCE_WINDOWS
    const juce::String pattern = "ffmpeg.exe";
   #else
    const juce::String pattern = "ffmpeg*";
   #endif
    modelChooser = std::make_shared<juce::FileChooser>(uiText("FFmpeg-Programm auswählen"), juce::File(), pattern);
    const juce::Component::SafePointer<MainComponent> self(this);
    modelChooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [self](const juce::FileChooser& chooser)
        {
            if (self == nullptr)
                return;
            const auto file = chooser.getResult();
            self->modelChooser.reset();
            if (! file.existsAsFile())
                return;
            daw::codecs::setFfmpegOverride(file);
            self->status.setText("FFmpeg: " + file.getFullPathName(), juce::dontSendNotification);
        });
}

void MainComponent::showSettings(int page)
{
    if (settingsWindow == nullptr)
    {
        audioEngine.diagnosticLog().log(Logger::Level::info, "[UI] settings opened");
        ensurePluginManager();
        SettingsActions actions;
        actions.modelFolder = [this] { return modelFolderRoot; };
        actions.ffmpeg = [] { return daw::codecs::findFfmpeg(); };
        actions.openModelFolder = [this] { modelFolderRoot.createDirectory(); modelFolderRoot.startAsProcess(); };
        actions.chooseModelFolder = [this] { chooseModelFolder(); };
        actions.rescanModelFolder = [this] { syncModelFolder(); };
        actions.adoptModels = [this] { adoptLinkedModels(); };
        actions.chooseFfmpeg = [this] { chooseFfmpeg(); };
        actions.latencyOffset = [this] { return arrangementController.manualLatencyMs(); };
        actions.setLatencyOffset = [this](double ms)
        {
            arrangementController.setManualLatencyMs(juce::jlimit(-500.0, 500.0, ms));
            arrangementController.markDirty();
        };
        actions.autoFreeze = [this] { return arrangementController.isAutoFreezeEnabled(); };
        actions.setAutoFreeze = [this](bool on) { arrangementController.setAutoFreeze(on); };
        actions.ampImageSummary = [this] { return ampImageSummary(); };
        actions.ampImagesAuto = [this] { return ampImagesAuto; };
        actions.setAmpImagesAuto = [this](bool on)
        {
            ampImagesAuto = on;
            if (on)
                startAmpImageLookup();
            refreshAmpImage();
        };
        actions.retryAmpImages = [this] { retryAmpImages(); };
        actions.openAmpImageFolder = [this] { ampImages.folder().createDirectory(); ampImages.folder().startAsProcess(); };
        actions.tone3000State = [this]
        {
            if (tone3000::clientId().isEmpty()) return 0;
            const auto state = tone3000SignIn.state();
            if (state == Tone3000SignIn::State::starting || state == Tone3000SignIn::State::waitingForUser) return 3;
            return tone3000Session.signedIn() ? 2 : 1;
        };
        actions.toggleTone3000 = [this]
        {
            const auto state = tone3000SignIn.state();
            if (state == Tone3000SignIn::State::starting || state == Tone3000SignIn::State::waitingForUser)
            {
                tone3000SignIn.cancel();
                tone3000Prompt.reset();
            }
            else if (tone3000Session.signedIn())
            {
                setTone3000Session({});
                status.setText(uiText("Von TONE3000 getrennt."), juce::dontSendNotification);
            }
            else
                connectTone3000();
        };
        settingsWindow.reset(new SettingsDialog(audioEngine.deviceManager(), audioEngine.diagnosticLog().file(), std::move(actions), *pluginManager, [this]
        {
            settingsWindow->setVisible(false);
            updateAudioChip();
        }, [this]
        {
            settingsWindow->setVisible(false);
            startSetup(false);
        }, *updater, [this]
        {
            // A normal quit: settings, the open project and the live sound are saved first.
            audioEngine.diagnosticLog().log(Logger::Level::info, "[Update] quitting for the update");
            juce::JUCEApplication::getInstance()->systemRequestedQuit();
        }));
        settingsWindow->centreWithSize(820, 760);
    }
    else
        audioEngine.diagnosticLog().log(Logger::Level::info, "[UI] settings shown again");
    pluginManager->refresh();
    static_cast<SettingsDialog&>(*settingsWindow).showPage(static_cast<SettingsDialog::Page>(juce::jlimit(0, 3, page)));
    settingsWindow->setVisible(true);
    settingsWindow->toFront(true);
}

SoundState MainComponent::captureSoundState(bool includePlugins)
{
    auto state = currentSound;
    pedalPanel.capture(state);
    state.inputGainDb = static_cast<float>(inputGain.getValue()); state.bassDb = static_cast<float>(bass.getValue()); state.midDb = static_cast<float>(mid.getValue()); state.trebleDb = static_cast<float>(treble.getValue()); state.outputGainDb = static_cast<float>(outputGain.getValue());
    state.autoWahBypassed = !wahEnabled.getToggleState(); state.chorusBypassed = !chorusEnabled.getToggleState(); state.delayBypassed = !delayEnabled.getToggleState(); state.reverbBypassed = !reverbEnabled.getToggleState();
    state.namBypassed = !namEnabled.getToggleState(); state.irBypassed = !irEnabled.getToggleState();
    if (includePlugins)
        state.layout = audioEngine.rigChain().captureLayout(currentSound.layout);
    return state;
}

void MainComponent::applySoundState(const SoundState& state)
{
    currentSound = state;
    closePluginEditors(true); // plugins may be replaced
    audioEngine.rigChain().setLayout(state.layout);
    pedalPanel.restore(state);
    if (const auto* rig=rigLibrary.find(state.rigId))
    {
        // A factory sound shows in the selector unless an own sound saved from it is loaded.
        if (loadedPreset.isNull())
            for (int n=0;n<rigLibrary.rigs().size();++n)
                if(rigLibrary.rigs()[n].id==rig->id) presetBrowser.setSelectedFactory(n);
    }
    showAmpSelection(state);
    showLibrarySelection(state);
    effectParameters.setState(state);
    refreshBlockEditor();
    inputGain.setValue(state.inputGainDb, juce::dontSendNotification); bass.setValue(state.bassDb, juce::dontSendNotification); mid.setValue(state.midDb, juce::dontSendNotification); treble.setValue(state.trebleDb, juce::dontSendNotification); outputGain.setValue(state.outputGainDb, juce::dontSendNotification);
    audioEngine.applyEffectState(state);
    namEnabled.setToggleState(!state.namBypassed, juce::dontSendNotification); irEnabled.setToggleState(!state.irBypassed, juce::dontSendNotification);
    wahEnabled.setToggleState(!state.autoWahBypassed, juce::dontSendNotification); chorusEnabled.setToggleState(!state.chorusBypassed, juce::dontSendNotification); delayEnabled.setToggleState(!state.delayBypassed, juce::dontSendNotification); reverbEnabled.setToggleState(!state.reverbBypassed, juce::dontSendNotification);
    if (const auto id = juce::Uuid(state.namId); !id.isNull()) if (const auto* item = namLibrary.find(id); item != nullptr && !item->isMissing()) audioEngine.loadNamAsync(item->linkedFile);
    if (const auto id = juce::Uuid(state.irId); !id.isNull()) if (const auto* item = irLibrary.find(id); item != nullptr && !item->isMissing()) audioEngine.loadIr(item->linkedFile);
    refreshAmpImage();
}

void MainComponent::configureMainControls()
{
    const auto setup = [](nam::ui::RotaryParameterControl& c) { c.setRange(-24.0, 24.0, 0.1); c.setValue(0.0, juce::dontSendNotification); c.setValueFormatter([](double v) { return juce::String(v, 1) + " dB"; }); };
    setup(inputGain); setup(bass); setup(mid); setup(treble); setup(outputGain);
    inputGain.onValueChange = [this](double v) { audioEngine.setInputGainDb((float) v); }; bass.onValueChange = [this](double v) { audioEngine.setBassDb((float) v); }; mid.onValueChange = [this](double v) { audioEngine.setMidDb((float) v); }; treble.onValueChange = [this](double v) { audioEngine.setTrebleDb((float) v); }; outputGain.onValueChange = [this](double v) { audioEngine.setOutputGainDb((float) v); };
}

juce::File MainComponent::drumKitsDirectory() const
{
    // resources/drums next to resources/defaults.
    return defaultAssetsDirectory().getParentDirectory().getChildFile("drums");
}

juce::File MainComponent::guitarBanksDirectory() const
{
    // resources/guitars: the sampled DI guitar and the bass of the rock accompaniment.
    return defaultAssetsDirectory().getParentDirectory().getChildFile("guitars");
}

juce::File MainComponent::defaultAssetsDirectory() const
{
    juce::Array<juce::File> candidates;
    const auto executable = juce::File::getSpecialLocation(juce::File::currentExecutableFile);
    candidates.add(executable.getSiblingFile("resources").getChildFile("defaults"));
    candidates.add(executable.getParentDirectory().getParentDirectory()
                       .getChildFile("share").getChildFile("JamFoundry")
                       .getChildFile("resources").getChildFile("defaults"));
    candidates.add(juce::File::getCurrentWorkingDirectory().getChildFile("resources").getChildFile("defaults"));
    for (const auto& candidate : candidates)
        if (candidate.isDirectory())
            return candidate;
    return {};
}

void MainComponent::fillModelSelectors()
{
    ampSelector.clear(juce::dontSendNotification);
    curatedAmpIds.clear();
    juce::StringArray seen;
    for (const auto& model : curatedAmpLibrary.models())
    {
        if (seen.contains(model.ampId))
            continue;
        seen.add(model.ampId);
        curatedAmpIds.add(model.ampId);
        ampSelector.addItem(model.manufacturer + " " + model.ampName, curatedAmpIds.size());
    }
    // Own models from the library: everything that does not ship with the program.
    const auto bundled = defaultAssetsDirectory().getParentDirectory();
    userModelIds.clear();
    for (const auto& item : namLibrary.items())
        if (! item.isMissing() && ! item.linkedFile.isAChildOf(bundled))
            userModelIds.add(item.id);
    if (! userModelIds.isEmpty())
    {
        ampSelector.addSeparator();
        ampSelector.addSectionHeading("Eigene Modelle");
        for (int index = 0; index < userModelIds.size(); ++index)
            if (const auto* item = namLibrary.find(userModelIds[index]))
                ampSelector.addItem(item->displayName, firstUserModelId + index);
    }
    ampSelector.addSeparator();
    ampSelector.addItem(uiText("NAM-Dateien importieren …"), importEntryId);

    irSelector.clear(juce::dontSendNotification);
    irSelectorIds.clear();
    for (const auto& item : irLibrary.items())
        if (! item.isMissing())
        {
            irSelectorIds.add(item.id);
            irSelector.addItem(item.displayName, irSelectorIds.size());
        }
    irSelector.addSeparator();
    irSelector.addItem(uiText("IR-Dateien importieren …"), importEntryId);
}

void MainComponent::refreshModelSelectors()
{
    fillModelSelectors();
    showAmpSelection(currentSound);
    showLibrarySelection(currentSound);
    startAmpImageLookup(); // new models may have come in
}

void MainComponent::showAmpSelection(const SoundState& state)
{
    if (const auto* rig = rigLibrary.find(state.rigId))
    {
        ampSelector.setSelectedId(0, juce::dontSendNotification);
        ampSelector.setText(rig->ampFile.getFileNameWithoutExtension(), juce::dontSendNotification);
        configurationSelector.setSelectedId(0, juce::dontSendNotification);
        configurationSelector.setText("Werks-Sound: " + rig->name, juce::dontSendNotification);
    }
    if (const auto* model = curatedAmpLibrary.find(state.ampId, state.configurationId))
    {
        const auto ampIndex = curatedAmpIds.indexOf(model->ampId);
        if (ampIndex >= 0)
        {
            ampSelector.setSelectedId(ampIndex + 1, juce::dontSendNotification);
            configurationSelector.clear(juce::dontSendNotification);
            curatedConfigurationIds.clear();
            for (const auto& candidate : curatedAmpLibrary.models())
                if (candidate.ampId == model->ampId)
                {
                    curatedConfigurationIds.add(candidate.configurationId);
                    configurationSelector.addItem(candidate.configurationName, curatedConfigurationIds.size());
                }
            const auto configIndex = curatedConfigurationIds.indexOf(model->configurationId);
            if (configIndex >= 0)
                configurationSelector.setSelectedId(configIndex + 1, juce::dontSendNotification);
        }
    }
}

void MainComponent::showLibrarySelection(const SoundState& state)
{
    // An own model has no configurations: the second selector says so.
    if (curatedAmpLibrary.find(state.ampId, state.configurationId) == nullptr && rigLibrary.find(state.rigId) == nullptr)
        if (const auto index = userModelIds.indexOf(juce::Uuid(state.namId)); index >= 0)
        {
            ampSelector.setSelectedId(firstUserModelId + index, juce::dontSendNotification);
            configurationSelector.clear(juce::dontSendNotification);
            curatedConfigurationIds.clear();
            configurationSelector.setText("Eigenes Modell", juce::dontSendNotification);
        }
    irSelector.setSelectedId(irSelectorIds.indexOf(juce::Uuid(state.irId)) + 1, juce::dontSendNotification);
}

void MainComponent::importModelFiles(bool nam, std::function<void()> done)
{
    const juce::Component::SafePointer<MainComponent> self(this);
    modelChooser = std::make_shared<juce::FileChooser>(nam ? uiText("NAM-Modelle importieren") : uiText("Cabinet-IRs importieren"),
                                                       juce::File {}, juce::String(nam ? "*.nam" : "*.wav"));
    modelChooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectMultipleItems | juce::FileBrowserComponent::canSelectFiles,
        [self, nam, done = std::move(done)](const juce::FileChooser& chooser)
        {
            if (self == nullptr)
                return;
            const auto files = chooser.getResults();
            if (! files.isEmpty() && files.getFirst() != juce::File {})
            {
                self->importModels(files, nam, done == nullptr);
                if (done)
                    done();
            }
            self->modelChooser.reset();
        });
}

void MainComponent::configureCuratedSelectors()
{
    fillModelSelectors();

    irSelector.onChange = [this]
    {
        const auto id = irSelector.getSelectedId();
        if (id == importEntryId)
        {
            showLibrarySelection(currentSound); // the entry is an action, not a choice
            importModelFiles(false);
            return;
        }
        if (! juce::isPositiveAndBelow(id - 1, irSelectorIds.size()))
            return;
        if (const auto* item = irLibrary.find(irSelectorIds[id - 1]))
        {
            currentSound.irId = item->id.toString();
            audioEngine.loadIr(item->linkedFile);
        }
    };
    ampSelector.onChange = [this]
    {
        const auto chosen = ampSelector.getSelectedId();
        if (chosen == importEntryId)
        {
            showAmpSelection(currentSound);
            showLibrarySelection(currentSound);
            importModelFiles(true);
            return;
        }
        if (juce::isPositiveAndBelow(chosen - firstUserModelId, userModelIds.size()))
        {
            if (const auto* item = namLibrary.find(userModelIds[chosen - firstUserModelId]))
            {
                currentSound.rigId = {};
                currentSound.namId = item->id.toString();
                currentSound.ampId = "user-models";
                currentSound.configurationId = item->displayName;
                audioEngine.loadNamAsync(item->linkedFile);
                showLibrarySelection(currentSound);
            }
            return;
        }
        configurationSelector.clear(juce::dontSendNotification);
        curatedConfigurationIds.clear();
        const auto ampIndex = ampSelector.getSelectedId() - 1;
        if (! juce::isPositiveAndBelow(ampIndex, curatedAmpIds.size()))
            return;
        const auto ampId = curatedAmpIds[ampIndex];
        for (const auto& model : curatedAmpLibrary.models())
            if (model.ampId == ampId)
            {
                curatedConfigurationIds.add(model.configurationId);
                configurationSelector.addItem(model.configurationName, curatedConfigurationIds.size());
            }
        if (! curatedConfigurationIds.isEmpty())
            configurationSelector.setSelectedId(1, juce::sendNotificationSync);
    };
    configurationSelector.onChange = [this]
    {
        const auto ampIndex = ampSelector.getSelectedId() - 1;
        const auto configIndex = configurationSelector.getSelectedId() - 1;
        if (! juce::isPositiveAndBelow(ampIndex, curatedAmpIds.size())
             || ! juce::isPositiveAndBelow(configIndex, curatedConfigurationIds.size()))
            return;
        if (const auto* model = curatedAmpLibrary.find(curatedAmpIds[ampIndex], curatedConfigurationIds[configIndex]))
            applyCuratedModel(*model);
    };

    if (! curatedAmpIds.isEmpty())
        ampSelector.setSelectedId(1, juce::sendNotificationSync);
}

void MainComponent::configureRigs()
{
    juce::String error;
    const auto resources=defaultAssetsDirectory().getParentDirectory();
    rigLibrary.load(resources.getChildFile("rig-models/catalog.json"),resources,&error);
    // The complete rigs are the factory sounds of the one sound selector.
    juce::StringArray names;
    for (const auto& rig : rigLibrary.rigs())
        names.add(rig.name);
    presetBrowser.setFactorySounds(names);
    presetBrowser.onLoadFactory = [this](int index) { loadRig(index); };
    presetBrowser.onFactoryInfo = [this](int index)
    {
        if (!juce::isPositiveAndBelow(index,rigLibrary.rigs().size())) return;
        const auto& rig=rigLibrary.rigs()[index];
        const auto route=rig.routing=="full-rig" ? "Amp + Cab im Capture" : rig.routing=="amp-cab" ? "Amp > Cabinet" : "Pedal > Amp > Cabinet";
        const auto parts=juce::String(route)+"\n\nPedal: "+(rig.pedalFile==juce::File{} ? juce::String("im Capture / kein separater Slot") : rig.pedalFile.getFileNameWithoutExtension())
            +"\nAmp: "+rig.ampFile.getFileNameWithoutExtension()
            +"\nCabinet: "+(rig.cabFile==juce::File{} ? juce::String("im Capture") : rig.cabFile.getFileNameWithoutExtension())
            +"\n\n"+rig.description+"\n"+rig.provenance+"\n\nIm Capture enthaltene Effekte: "+(rig.embeddedEffects.isEmpty()?"keine weiteren angegeben":rig.embeddedEffects.joinIntoString(", "))
            +"\n\nOptionale Effekte: beim Laden alle AUS. Danach frei zuschaltbar.";
        juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::InfoIcon,"Werks-Sound: "+rig.name,parts);
    };
}

void MainComponent::stashSoundForAB()
{
    // The sound that is about to be replaced goes to the other A/B slot: one click brings it back.
    if (! abInitialised)
    {
        abState.a = captureSoundState();
        abState.b = abState.a;
        abState.usingA = true;
        abInitialised = true;
    }
    (abState.usingA ? abState.b : abState.a) = captureSoundState();
}

void MainComponent::loadRig(int index)
{
    if (!juce::isPositiveAndBelow(index,rigLibrary.rigs().size())) return;
    const auto& rig=rigLibrary.rigs()[index];
    // Validate again: files may have moved after the catalog was read.
    for (const auto& file : {rig.ampFile,rig.pedalFile,rig.cabFile})
        if (file!=juce::File{} && !file.existsAsFile())
        {status.setText("Datei des Werks-Sounds fehlt: "+file.getFullPathName(),juce::dontSendNotification); return;}
    stashSoundForAB();
    auto sound=rigLibrary.makeSound(rig,captureSoundState());
    const auto registerFile=[](LibraryManager& library,const juce::File& file)->juce::String
    {
        if(file==juce::File{}) return {};
        for(const auto& item:library.items()) if(item.linkedFile==file) return item.id.toString();
        if(auto id=library.importLink(file,{"Rig"})) return id->toString();
        return {};
    };
    sound.namId=registerFile(namLibrary,rig.ampFile);
    sound.irId=registerFile(irLibrary,rig.cabFile);
    if(sound.namId.isEmpty() || (rig.cabFile!=juce::File{} && sound.irId.isEmpty()))
    {status.setText("Der Werks-Sound konnte nicht registriert werden.",juce::dontSendNotification); return;}
    sound.rigId=rig.id;
    loadedPreset=juce::Uuid::null();
    audioEngine.appSettings().clearLastPreset();
    fillModelSelectors(); // the rig's files may be new in the libraries
    applySoundState(sound);
    presetBrowser.setSelectedFactory(index);
    status.setText("Sound geladen: "+rig.name+uiText(" – Zusatz-Effekte sind aus"),juce::dontSendNotification);
}

void MainComponent::applyCuratedModel(const CuratedAmpModel& model)
{
    const auto file = defaultAssetsDirectory().getChildFile(model.namFile);
    if (! file.existsAsFile())
        return;

    currentSound = captureSoundState();

    currentSound.ampId = model.ampId;
    currentSound.rigId.clear();
    currentSound.configurationId = model.configurationId;
    for (const auto& item : namLibrary.items())
        if (item.linkedFile == file)
        {
            currentSound.namId = item.id.toString();
            break;
        }

    currentSound.namBypassed = false;
    if (model.captureType == "FullRig")
    {
        currentSound.irBypassed = true;
    }
    else if (model.recommendedIrFile.isNotEmpty())
    {
        const auto irFile = defaultAssetsDirectory().getChildFile(model.recommendedIrFile);
        for (const auto& item : irLibrary.items())
            if (item.linkedFile == irFile)
            {
                currentSound.irId = item.id.toString();
                currentSound.irBypassed = false;
                break;
            }
    }

    audioEngine.loadNamAsync(file);
    applySoundState(currentSound);
}

void MainComponent::registerBundledDefaults()
{
    const auto defaultsDirectory = defaultAssetsDirectory();
    if (! defaultsDirectory.isDirectory())
        return;

    bool namChanged = false;
    for (const auto& model : curatedAmpLibrary.models())
    {
        const auto file = defaultsDirectory.getChildFile(model.namFile);
        if (! file.existsAsFile())
            continue;
        juce::Array<juce::Uuid> matches;
        for (const auto& item : namLibrary.items())
            if (item.linkedFile == file || item.metadataJson.contains(model.namFile))
                matches.add(item.id);
        if (! matches.isEmpty())
        {
            const auto keep = matches.getFirst();
            namLibrary.relink(keep, file);
            namLibrary.setMetadataJson(keep, model.metadataJson);
            namLibrary.setTags(keep, model.tags);
            for (int i = 1; i < matches.size(); ++i)
                namLibrary.erase(matches.getReference(i));
            namChanged = true;
        }
        else
        {
            juce::String error;
            if (namLibrary.importLink(file, model.tags, model.metadataJson, &error))
                namChanged = true;
        }
    }
    for (const auto& iterator : juce::RangedDirectoryIterator(defaultsDirectory, false, "*.nam", juce::File::findFiles))
    {
        const auto file = iterator.getFile();
        bool alreadyLinked = false;
        for (const auto& item : namLibrary.items())
            if (item.linkedFile == file) { alreadyLinked = true; break; }
        if (alreadyLinked)
            continue;

        juce::StringArray tags;
        const auto name = file.getFileNameWithoutExtension().toLowerCase();
        if (name.contains("clean")) tags.add("Clean");
        if (name.contains("crunch")) tags.add("Crunch");
        if (name.contains("6505") || name.contains("high")) tags.add("High Gain");
        if (tags.isEmpty()) tags.add("Other");
        juce::String error;
        if (namLibrary.importLink(file, tags, "{\"source\":\"pelennor2170/NAM_models\",\"default\":true}", &error))
            namChanged = true;
    }
    bool irChanged = false;
    for (const auto& iterator : juce::RangedDirectoryIterator(defaultsDirectory, false, "*.wav", juce::File::findFiles))
    {
        const auto file = iterator.getFile();
        juce::StringArray tags;
        const auto name = file.getFileNameWithoutExtension().toLowerCase();
        const auto fromTone3000 = name.startsWith("t3k ");
        if (name.contains("live room"))
            tags.add("Room");
        else
        {
            tags.add("4x12");
            tags.add(name.contains("emerald") ? "Open Back" : "Closed Back");
        }
        if (fromTone3000)
            tags.add("TONE3000");
        const juce::String source = fromTone3000 ? "TONE3000" : "Jester Dyne Productions";
        juce::String error;
        juce::Array<juce::Uuid> matches;
        for (const auto& item : irLibrary.items())
            if (item.linkedFile == file || item.displayName == file.getFileNameWithoutExtension())
                matches.add(item.id);
        if (! matches.isEmpty())
        {
            const auto keep = matches.getFirst();
            irLibrary.relink(keep, file);
            irLibrary.setMetadataJson(keep, "{\"source\":\"" + source + "\",\"default\":true,\"file\":\"" + file.getFileName() + "\"}");
            irLibrary.setTags(keep, tags);
            for (int i = 1; i < matches.size(); ++i)
                irLibrary.erase(matches.getReference(i));
            irChanged = true;
        }
        else if (irLibrary.importLink(file, tags, "{\"source\":\"" + source + "\",\"default\":true,\"file\":\"" + file.getFileName() + "\"}", &error))
            irChanged = true;
    }
    if (namChanged)
        audioEngine.appSettings().saveNamLibrary(namLibrary.toValueTree());
    if (irChanged)
        audioEngine.appSettings().saveIrLibrary(irLibrary.toValueTree());
}

void MainComponent::chooseModelFolder()
{
    modelChooser = std::make_shared<juce::FileChooser>(uiText("Modellordner wählen"), modelFolderRoot, "*");
    const juce::Component::SafePointer<MainComponent> self(this);
    modelChooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
        [self](const juce::FileChooser& chooser)
        {
            if (self == nullptr)
                return;
            const auto folder = chooser.getResult();
            self->modelChooser.reset();
            if (! folder.isDirectory())
                return;
            self->modelFolderRoot = folder;
            auto uiState = self->audioEngine.appSettings().loadUiState();
            if (! uiState.isValid())
                uiState = juce::ValueTree("uiState");
            uiState.setProperty("modelFolder", folder.getFullPathName(), nullptr);
            self->audioEngine.appSettings().saveUiState(uiState);
            self->syncModelFolder();
        });
}

void MainComponent::syncModelFolder()
{
    const auto models = modelFolder().sync(namLibrary);
    const auto irs = modelFolder().sync(irLibrary);
    if (models + irs > 0)
    {
        audioEngine.appSettings().saveNamLibrary(namLibrary.toValueTree());
        audioEngine.appSettings().saveIrLibrary(irLibrary.toValueTree());
        audioEngine.appSettings().flush();
        namBrowser.refresh();
        irBrowser.refresh();
        refreshModelSelectors();
        status.setText(juce::String(models + irs) + uiText(" neue Datei(en) aus dem Modellordner übernommen."), juce::dontSendNotification);
    }
}

void MainComponent::importModels(const juce::Array<juce::File>& selection, bool nam, bool loadIntoRig)
{
    auto& library = nam ? static_cast<LibraryManager&>(namLibrary) : static_cast<LibraryManager&>(irLibrary);
    const auto result = modelFolder().importFiles(library, selection);
    auto& settings = audioEngine.appSettings();
    if (nam) settings.saveNamLibrary(namLibrary.toValueTree()); else settings.saveIrLibrary(irLibrary.toValueTree());
    settings.flush();
    (nam ? namBrowser : irBrowser).refresh();
    fillModelSelectors();

    // The first imported model is loaded right away, as with a single import -
    // unless a track's effect window asked for the import: the live rig stays as it is.
    if (loadIntoRig && ! result.imported.isEmpty())
        if (const auto* item = library.find(result.imported.getFirst()))
        {
            if (nam)
            {
                currentSound.namId = item->id.toString();
                currentSound.ampId = "user-models";
                currentSound.configurationId = item->displayName;
                currentSound.namBypassed = false;
                audioEngine.loadNamAsync(item->linkedFile);
            }
            else
            {
                currentSound.irId = item->id.toString();
                currentSound.irBypassed = false;
                audioEngine.loadIr(item->linkedFile);
            }
            (nam ? namBrowser : irBrowser).setSelectedItem(item->id);
        }

    showAmpSelection(currentSound);
    showLibrarySelection(currentSound);
    juce::String summary = juce::String(result.imported.size()) + (nam ? uiText(" NAM-Modell(e)") : uiText(" IR(s)")) + uiText(" importiert");
    if (result.copied > 0)
        summary << ", " << result.copied << uiText(" in den Modellordner kopiert");
    if (result.alreadyPresent > 0)
        summary << ", " << result.alreadyPresent << uiText(" waren schon vorhanden");
    if (! result.failed.isEmpty())
        summary << uiText(" – Fehler: ") << result.failed.joinIntoString("; ");
    if (result.imported.isEmpty() && result.failed.isEmpty())
        summary = nam ? uiText("Keine .nam-Dateien gefunden.") : uiText("Keine .wav-Dateien gefunden.");
    status.setText(summary, juce::dontSendNotification);
}

bool MainComponent::isInterestedInFileDrag(const juce::StringArray& files)
{
    if (view == View::arrangement)
        return false; // the arrangement takes audio drops itself
    for (const auto& path : files)
        if (juce::File(path).isDirectory() || juce::File(path).hasFileExtension("nam"))
            return true;
    return false;
}

void MainComponent::filesDropped(const juce::StringArray& paths, int, int)
{
    juce::Array<juce::File> files;
    for (const auto& path : paths)
        files.add(juce::File(path));
    importModels(files, true);
}

std::vector<juce::Component*> MainComponent::rigComponents()
{
    return { &ampSelector, &configurationSelector,
             &inputGain, &bass, &mid, &treble, &outputGain, &inputMeter, &outputMeter, &chainViewport,
             &chainHelp, &irSelector, &presetBrowser, &effectParameters, &liveHint, &levelHistory, &ampImagePanel };
}

void MainComponent::configureArrangement()
{
    addChildComponent(arrangementView);
    // Main navigation; the signal chain is the rig's central control surface.
    tabs.setTabs({ { "RIG", uiText("Live-Rig: Signalkette, Amp, Effekte, Sounds (Tab wechselt zum Arrangement)") },
                   { "ARRANGEMENT", uiText("Mehrspur-Arrangement: aufnehmen, schneiden, mischen (Tab)") },
                   { "BIBLIOTHEK", uiText("NAM- und IR-Bibliothek: importieren, umbenennen, Tags, fehlende Dateien") } });
    tabs.onChange = [this](int index) { setView(index == 0 ? View::rig : index == 1 ? View::arrangement : View::library); };
    addAndMakeVisible(tabs);
    for (auto* hidden : std::initializer_list<juce::Component*> { &namEnabled, &irEnabled })
        hidden->setVisible(false);
    chainStrip.onToggle = [this](const juce::String& id) { toggleChainBlock(id); };
    chainStrip.onOpen = [this](const juce::String& id) { openChainBlock(id); };
    chainStrip.describe = [this](const chain::Node& node) { return describeBlock(node); };
    chainStrip.onLayoutChanged = [this](const chain::Layout& layout) { applyLayout(layout); };
    chainStrip.plugins = [this] { return pluginCatalog.visible(); };
    chainStrip.rescanPlugins = [this](std::function<void()> done) { scanPlugins({}, std::move(done)); };
    chainStrip.managePlugins = [this] { showPluginManager(); };
    chainViewport.setViewedComponent(&chainStrip, false);
    chainViewport.setScrollBarsShown(false, true);
    chainViewport.setScrollBarThickness(9);
    chainHint = uiText("LED: an/aus   ·   Klick: bearbeiten   ·   Ziehen: sortieren   ·   Rechtsklick: verbinden   ·   +: Plugin");
    chainHelp.setTooltip(chainHint);
    chainHelp.setWantsKeyboardFocus(false);
    chainHelp.onClick = [this] { status.setText(chainHint, juce::dontSendNotification); };
    addAndMakeVisible(chainHelp);
    addAndMakeVisible(chainViewport);
    chainStrip.setLayout(currentSound.layout);

    arrangementView.onStatus = [this](const juce::String& text) { status.setText(text, juce::dontSendNotification); };
    arrangementView.setKeyText([this](juce::CommandID id)
    {
        const auto keys = commandManager.getKeyMappings()->getKeyPressesAssignedToCommand(id);
        return keys.isEmpty() ? juce::String() : nam::ui::describeKey(keys.getFirst());
    });
    arrangementView.createTrackFxEditor = [this](const juce::Uuid& trackId) -> std::unique_ptr<juce::Component>
    {
        return std::make_unique<nam::ui::TrackFxComponent>(arrangementController, trackId, trackFxSources());
    };
    arrangementController.setTrackFxHandlers(
        [] { return std::make_shared<TrackRig>(); },
        [this](daw::TrackProcessor& processor, const juce::ValueTree& settings)
        {
            if (auto* chain = dynamic_cast<RigChain*>(&processor))
                if (const auto sound = SoundState::fromValueTree(settings))
                    applyTrackSound(*chain, *sound);
        });
    // A recording of the rig keeps the rig's sound: thawed, its dry original plays through it.
    arrangementController.setRigSound([this] { return captureSoundState().toValueTree(); });
    arrangementController.setReturnDefaults([](int slot)
    {
        // Returns start 100 % wet: A hall, B delay, C plate, D slapback.
        auto sound = SoundState::defaults();
        sound.namBypassed = true;
        sound.irBypassed = true;
        if (slot == 1 || slot == 3)
        {
            sound.delayBypassed = false;
            sound.delayMix = 1.0f;
            sound.delayTimeMs = slot == 1 ? 375.0f : 110.0f;
            sound.delayFeedback = slot == 1 ? 0.38f : 0.1f;
            sound.delayLowCutHz = 150.0f;
            sound.delayHighCutHz = slot == 1 ? 5000.0f : 7000.0f;
        }
        else
        {
            sound.reverbBypassed = false;
            sound.reverbMix = 1.0f;
            sound.reverbSize = slot == 0 ? 0.75f : 0.55f;
            sound.reverbDecay = slot == 0 ? 2.8f : 1.6f;
            sound.reverbDamping = slot == 0 ? 0.45f : 0.2f;
            sound.reverbPreDelayMs = slot == 0 ? 25.0f : 10.0f;
            sound.reverbLowCutHz = 180.0f;
            sound.reverbHighCutHz = slot == 0 ? 8000.0f : 12000.0f;
        }
        return sound.toValueTree();
    });

    arrangementController.setInstrumentFactory([this](const juce::ValueTree& settings) -> std::shared_ptr<daw::TrackInstrument>
    {
        if (settings.getProperty("type").toString() == "kit")
        {
            juce::String error;
            if (auto kit = daw::SampleKit::load(drumKitsDirectory(), settings.getProperty("kit").toString(), error))
                return kit;
            status.setText(uiText("Drum-Kit nicht verfügbar (") + error + uiText("), internes Synth-Kit wird verwendet."), juce::dontSendNotification);
            return std::make_shared<daw::DrumSynth>();
        }
        if (settings.getProperty("type").toString() == "guitar")
        {
            juce::String error;
            if (auto sampler = daw::GuitarSampler::load(guitarBanksDirectory(), settings, error))
                return sampler;
            status.setText(uiText("Gitarren-Samples nicht verfügbar (") + error + uiText("), der eingebaute Synth wird verwendet."), juce::dontSendNotification);
            return std::make_shared<daw::Synth>(daw::Synth::Preset::keys);
        }
        if (settings.getProperty("type").toString() != "vst3")
            return std::make_shared<daw::DrumSynth>();
        juce::String error;
        if (auto instrument = PluginInstrument::fromSettings(settings, error))
            return instrument;
        status.setText(uiText("Drum-Instrument nicht verfügbar (") + error + uiText("), internes Kit wird verwendet."), juce::dontSendNotification);
        return std::make_shared<daw::DrumSynth>();
    });
    arrangementView.showInstrumentMenu = [this](const juce::Uuid& trackId, juce::Component& target) { showInstrumentMenu(trackId, target); };
    arrangementView.createSpaceEffect = [this] { return spaceReverbSettings(); };
    arrangementView.createGuitarSound = [this](int side) { return rockGuitarSettings(side); };
    arrangementView.createDrumEditor = [this](const juce::Uuid& trackId, int pattern) -> std::unique_ptr<juce::Component>
    {
        nam::ui::DrumMachineComponent::Host host;
        host.instruments = [this] { return pluginCatalog.instruments(); };
        host.rescan = [this](std::function<void()> done) { scanPlugins({}, std::move(done)); };
        host.setSource = [this](const juce::Uuid& id, const juce::PluginDescription* description) { return setInstrumentSource(id, description); };
        host.setKit = [this](const juce::Uuid& id, const juce::String& kitId)
        {
            instrumentEditors.erase(id);
            return arrangementController.setTrackInstrument(id, kitId.isEmpty() ? daw::builtInInstrumentSettings() : daw::SampleKit::settingsFor(kitId));
        };
        host.openEditor = [this](const juce::Uuid& id) { openInstrumentEditor(id); };
        host.openArrangement = [this](const juce::Uuid& id) { arrangementView.openDrumArrangement(id, 0); };
        return std::make_unique<nam::ui::DrumMachineComponent>(arrangementController, trackId, pattern, std::move(host));
    };

    const auto saved = audioEngine.appSettings().loadUiState().getChildWithName("arrangementView");
    arrangementView.restoreState(saved);
    setView(saved.isValid() && static_cast<bool>(saved.getProperty("visible", false)) ? View::arrangement : View::rig);
}

//==============================================================================
void MainComponent::updateChainStrip()
{
    // Links or a side row add a band below the blocks: make room when a
    // loaded sound brings them (or takes them away).
    const auto height = chainStrip.preferredHeight();
    chainStrip.setLayout(currentSound.layout);
    if (chainStrip.preferredHeight() != height)
        resized();
}

nam::ui::SignalChainStrip::Block MainComponent::describeBlock(const chain::Node& node)
{
    const auto libraryName = [](LibraryManager& library, const juce::String& id)
    {
        if (const auto* item = id.isNotEmpty() ? library.find(juce::Uuid(id)) : nullptr)
            return item->displayName;
        return juce::String();
    };
    nam::ui::chainblocks::Context context;
    context.ampName = ampSelector.getSelectedId() > 0 ? ampSelector.getText() : libraryName(namLibrary, currentSound.namId);
    if (configurationSelector.getSelectedId() > 0)
        context.ampName << uiText(" · ") << configurationSelector.getText();
    context.irName = libraryName(irLibrary, currentSound.irId);
    context.pedalLoaded = pedalPanel.hasModel();
    context.pedalOn = pedalPanel.isActive();
    context.pedalName = pedalPanel.modelName();
    context.rig = &audioEngine.rigChain();
    return nam::ui::chainblocks::describe(node, currentSound, context);
}

void MainComponent::applyLayout(const chain::Layout& layout)
{
    currentSound.layout = layout;
    closePluginEditors(false); // editors go before their plugins
    audioEngine.rigChain().setLayout(layout);
    if (const auto& errors = audioEngine.rigChain().loadErrors(); ! errors.isEmpty())
        status.setText(uiText("Plugin nicht geladen: ") + errors.joinIntoString(" | "), juce::dontSendNotification);
    effectParameters.setState(currentSound);
    refreshBlockEditor();
    chainStrip.setLayout(layout);
    resized(); // the chain may need a second row
    repaint(); // the panels behind may have moved
}

void MainComponent::closePluginEditors(bool all)
{
    for (auto it = pluginEditors.begin(); it != pluginEditors.end();)
        if (all || currentSound.layout.find(it->first) == nullptr)
            it = pluginEditors.erase(it);
        else
            ++it;
}

void MainComponent::openPluginEditor(const juce::String& blockId)
{
    if (const auto existing = pluginEditors.find(blockId); existing != pluginEditors.end())
    {
        existing->second->setVisible(true);
        existing->second->toFront(true);
        return;
    }
    juce::String error;
    if (auto window = nam::ui::chainblocks::openPluginWindow(audioEngine.rigChain(), blockId, error))
        pluginEditors[blockId] = std::move(window);
    else
        status.setText(error, juce::dontSendNotification);
}

void MainComponent::toggleChainBlock(const juce::String& id)
{
    auto& sound = currentSound;
    if (const auto* node = sound.layout.find(id); node != nullptr && ! node->isBuiltin())
        nam::ui::chainblocks::togglePluginBlock(sound, audioEngine.rigChain(), id);
    else if (id == "pedal")
        pedalPanel.setActive(! pedalPanel.isActive()); // the pedal panel owns the pedal's switch
    else if (nam::ui::chainblocks::toggleBuiltin(sound, id))
    {
        audioEngine.applyEffectState(sound);
        effectParameters.setState(sound);
        refreshBlockEditor();
        namEnabled.setToggleState(! sound.namBypassed, juce::dontSendNotification);
        irEnabled.setToggleState(! sound.irBypassed, juce::dontSendNotification);
    }
    refreshBlockEditor();
    updateChainStrip();
}

void MainComponent::openChainBlock(const juce::String& id, bool openWindows)
{
    chainStrip.setSelected(id);
    editedBlock = id;
    // Effect cards of the panel, in card order.
    const std::pair<const char*, int> cards[] { { "drive", 0 }, { "autoWah", 1 }, { "chorus", 2 }, { "delay", 3 },
                                                { "reverb", 4 }, { "compressor", 5 }, { "wah", 6 } };
    for (const auto& [card, index] : cards)
        if (id == card)
        {
            effectParameters.showCard(index);
            return;
        }
    const auto* node = currentSound.layout.find(id);
    if (id == "pitch") effectParameters.showCustom(&pitchEditor, "PITCH", ! currentSound.pitchBypassed);
    else if (id == "geq") effectParameters.showCustom(&graphicEqEditor, "GRAPHIC EQ", ! currentSound.graphicEqBypassed);
    else if (id == "pedal")
    {
        effectParameters.showCustom(nullptr, "NAM-PEDAL", pedalPanel.isActive(), uiText("Das NAM-Pedal hat ein eigenes Fenster: Modell wählen, Pegel und Mix einstellen."));
        if (openWindows) showPedal();
    }
    else if (id == "amp" || id == "ampEq")
        effectParameters.showCustom(nullptr, "AMP", ! currentSound.namBypassed, uiText("Modell, Konfiguration, Box und die Klangregler stehen links in der Amp-Karte."));
    else if (id == "ir")
        effectParameters.showCustom(nullptr, "BOX / IR", ! currentSound.irBypassed, uiText("Die Box wählst du links in der Amp-Karte, rechts neben Amp und Konfiguration."));
    else if (node != nullptr && node->kind == "vst3")
    {
        effectParameters.showCustom(nullptr, "VST3-PLUGIN", ! node->bypassed, uiText("Das Plugin zeigt seine Einstellungen in einem eigenen Fenster. Ein Klick auf den Block öffnet es wieder."));
        if (openWindows) openPluginEditor(id);
    }
    else if (node != nullptr && node->kind == "transpose")
        effectParameters.showCustom(nullptr, "MIDI TRANSPONIEREN", ! node->bypassed, uiText("Rechtsklick auf den Block: Halbtöne und Verbindungen."));
    else
        effectParameters.showCustom(nullptr, id.toUpperCase(), true, uiText("Dieser Block hat keine eigenen Einstellungen."));
}

void MainComponent::refreshBlockEditor()
{
    pitchEditor.setSettings({ currentSound.pitchBypassed, currentSound.pitchSemitones, currentSound.pitchMix,
                              currentSound.pitchFormantPreserved, currentSound.pitchHighQuality, currentSound.pitchAnalogOctave });
    graphicEqEditor.setValues(currentSound.graphicEqBypassed, currentSound.graphicEqDb);
    const auto* node = currentSound.layout.find(editedBlock);
    if (editedBlock == "pitch") effectParameters.setCustomOn(! currentSound.pitchBypassed);
    else if (editedBlock == "geq") effectParameters.setCustomOn(! currentSound.graphicEqBypassed);
    else if (editedBlock == "pedal") effectParameters.setCustomOn(pedalPanel.isActive());
    else if (editedBlock == "amp" || editedBlock == "ampEq") effectParameters.setCustomOn(! currentSound.namBypassed);
    else if (editedBlock == "ir") effectParameters.setCustomOn(! currentSound.irBypassed);
    else if (node != nullptr && ! node->isBuiltin()) effectParameters.setCustomOn(! node->bypassed);
}

void MainComponent::setView(View next)
{
    view = next;
    arrangementVisible = next == View::arrangement;
    const auto rig = next == View::rig;
    for (auto* component : rigComponents())
        component->setVisible(rig);
    arrangementView.setVisible(next == View::arrangement);
    namBrowser.setVisible(next == View::library);
    irBrowser.setVisible(next == View::library);
    for (auto* button : { &libraryImport, &libraryRename, &libraryTags, &libraryRelink, &libraryDelete })
        button->setVisible(next == View::library);
    tabs.setSelected(rig ? 0 : next == View::arrangement ? 1 : 2);
    resized();
    repaint();
}

void MainComponent::openProject(const juce::File& file)
{
    arrangementView.autosave();
    const auto result = arrangementController.openProject(file);
    status.setText(result.wasOk() ? uiText("Projekt geöffnet: ") + file.getFileNameWithoutExtension() : result.getErrorMessage(), juce::dontSendNotification);
    if (result.wasOk())
        setArrangementVisible(true);
}

//==============================================================================
void MainComponent::setUpCommands()
{
    nam::ui::installGermanShortcutTexts();
    commandManager.registerAllCommandsForTarget(this);
    commandManager.setFirstCommandTarget(this);
    // Only the keys that differ from the defaults are stored.
    if (const auto stored = audioEngine.appSettings().loadUiState().getChildWithName("KEYMAPPINGS"); stored.isValid())
        if (const auto xml = stored.createXml())
            commandManager.getKeyMappings()->restoreFromXml(*xml);
    commandManager.getKeyMappings()->addChangeListener(this);
    addKeyListener(commandManager.getKeyMappings());
}

void MainComponent::saveKeyMappings(juce::ValueTree& uiState)
{
    uiState.removeChild(uiState.getChildWithName("KEYMAPPINGS"), nullptr);
    if (const auto xml = commandManager.getKeyMappings()->createXml(true))
        uiState.addChild(juce::ValueTree::fromXml(*xml), -1, nullptr);
}

void MainComponent::changeListenerCallback(juce::ChangeBroadcaster*)
{
    // A shortcut was changed in the overview: store it right away.
    auto& settings = audioEngine.appSettings();
    auto uiState = settings.loadUiState();
    if (! uiState.isValid())
        uiState = juce::ValueTree("uiState");
    saveKeyMappings(uiState);
    settings.saveUiState(uiState);
    settings.flush();
}

void MainComponent::showShortcuts()
{
    if (shortcutWindow == nullptr)
        shortcutWindow = std::make_unique<ShortcutWindow>(*commandManager.getKeyMappings());
    shortcutWindow->setVisible(true);
    shortcutWindow->toFront(true);
}

void MainComponent::followMouseWithWah()
{
    // The mouse plays the live rig's wah and those of track chains set to "MAUS".
    const auto live = currentSound.pedalWahMouse && ! currentSound.pedalWahBypassed;
    std::vector<RigChain*> trackChains;
    for (const auto& track : arrangementController.state().tracks)
        if (track.fx != nullptr && track.fx->enabled.load() && static_cast<bool>(track.fx->settings.getProperty("pedalWahMouse", false))
            && ! static_cast<bool>(track.fx->settings.getProperty("pedalWahBypassed", true)))
            if (auto* chain = dynamic_cast<RigChain*>(track.fx->processor.get()))
                trackChains.push_back(chain);
    if (! live && trackChains.empty())
    {
        lastMouseWah = -1.0f;
        return;
    }
    const auto mouse = juce::Desktop::getInstance().getMainMouseSource().getScreenPosition();
    const auto* display = juce::Desktop::getInstance().getDisplays().getDisplayForPoint(mouse.roundToInt());
    if (display == nullptr)
        return;
    // Top of the screen = toe (bright), bottom = heel (dark); 5 % at both
    // edges are dead zones, so the end positions are easy to reach.
    const auto area = display->userArea.toFloat();
    const auto margin = area.getHeight() * 0.05f;
    const auto position = juce::jlimit(0.0f, 1.0f, (area.getBottom() - margin - mouse.y) / std::max(1.0f, area.getHeight() - 2.0f * margin));
    if (std::abs(position - lastMouseWah) < 0.002f)
        return;
    lastMouseWah = position;
    for (auto* chain : trackChains)
        chain->setWahPosition(position);
    if (! live)
        return;
    currentSound.pedalWahPosition = position;
    audioEngine.setWahPosition(position);
    effectParameters.showWahPosition(position);
}

void MainComponent::toggleMouseWah()
{
    currentSound.pedalWahMouse = ! currentSound.pedalWahMouse;
    if (currentSound.pedalWahMouse)
        currentSound.pedalWahBypassed = false;
    audioEngine.applyEffectState(currentSound);
    effectParameters.setState(currentSound);
    refreshBlockEditor();
    status.setText(currentSound.pedalWahMouse ? uiText("Wah-Pedal per Maus: oben = Toe (hell), unten = Heel (dunkel). W schaltet aus.")
                                              : uiText("Wah-Pedal per Maus aus"),
                   juce::dontSendNotification);
}

void MainComponent::getAllCommands(juce::Array<juce::CommandID>& ids)
{
    for (const auto& definition : nam::ui::commandDefinitions())
        ids.add(definition.id);
}

void MainComponent::getCommandInfo(juce::CommandID id, juce::ApplicationCommandInfo& info)
{
    nam::ui::describeCommand(id, info, arrangementVisible);
}

bool MainComponent::perform(const InvocationInfo& info)
{
    switch (info.commandID)
    {
        case nam::ui::commands::toggleView: setView(view == View::rig ? View::arrangement : View::rig); return true;
        case nam::ui::commands::showShortcuts: showShortcuts(); return true;
        case nam::ui::commands::wahMouse: toggleMouseWah(); return true;
        default: return arrangementVisible && arrangementView.performCommand(info.commandID);
    }
}

void MainComponent::applyGraphicEq(bool bypassed, const std::array<float, 10>& bands)
{
    currentSound.graphicEqBypassed = bypassed;
    currentSound.graphicEqDb = bands;
    audioEngine.setGraphicEqBypassed(bypassed);
    for (int band = 0; band < static_cast<int>(bands.size()); ++band)
        audioEngine.setGraphicEqBandDb(band, bands[static_cast<size_t>(band)]);
}

void MainComponent::showPedal()
{
    if (! pedalWindow)
        pedalWindow = std::make_unique<PedalWindow>(pedalPanel);
    pedalWindow->setVisible(true);
    pedalWindow->toFront(true);
}

juce::Result MainComponent::setInstrumentSource(const juce::Uuid& trackId, const juce::PluginDescription* description)
{
    instrumentEditors.erase(trackId); // the editor belongs to the old instrument
    const auto* track = arrangementController.state().findTrack(trackId);
    const auto midi = track != nullptr && track->midi;
    // Drum hits go out on the General MIDI percussion channel, MIDI tracks on channel 1.
    const auto result = arrangementController.setTrackInstrument(trackId,
        description != nullptr ? PluginInstrument::settingsFor(*description, {}, midi ? 1 : 10)
                               : midi ? daw::synthInstrumentSettings() : daw::builtInInstrumentSettings());
    if (result.wasOk() && description != nullptr)
        openInstrumentEditor(trackId);
    return result;
}

void MainComponent::openInstrumentEditor(const juce::Uuid& trackId)
{
    const auto* track = arrangementController.state().findTrack(trackId);
    if (track == nullptr)
        return;
    auto instrument = std::dynamic_pointer_cast<PluginInstrument>(track->instrument->instrument);
    if (instrument == nullptr || instrument->instance() == nullptr)
    {
        status.setText(uiText("Die Spur nutzt ein eingebautes Instrument – es hat keinen Plugin-Editor."), juce::dontSendNotification);
        return;
    }
    if (const auto existing = instrumentEditors.find(trackId); existing != instrumentEditors.end())
    {
        existing->second->setVisible(true);
        existing->second->toFront(true);
        return;
    }
    auto* editor = instrument->instance()->createEditorIfNeeded();
    if (editor == nullptr)
    {
        status.setText(instrument->name() + uiText(" hat keine eigene Oberfläche."), juce::dontSendNotification);
        return;
    }
    auto window = std::make_unique<InstrumentEditorWindow>(instrument, editor);
    window->setVisible(true);
    instrumentEditors[trackId] = std::move(window);
}

void MainComponent::openOrganEditor(const juce::Uuid& trackId)
{
    if (const auto existing = instrumentEditors.find(trackId); existing != instrumentEditors.end() && dynamic_cast<OrganEditorWindow*>(existing->second.get()) != nullptr)
    {
        existing->second->setVisible(true);
        existing->second->toFront(true);
        return;
    }
    auto window = std::make_unique<OrganEditorWindow>(arrangementController, trackId);
    window->setVisible(true);
    instrumentEditors[trackId] = std::move(window);
}

juce::ValueTree MainComponent::spaceReverbSettings()
{
    // The "Atmo-Hall" return of accompaniments: Valhalla Supermassive if it is
    // installed, else Dragonfly Hall, else the built-in reverb at its largest.
    auto sound = SoundState::defaults();
    sound.namBypassed = true;
    sound.irBypassed = true;
    const auto plugins = pluginCatalog.visible();
    const juce::PluginDescription* choice = nullptr;
    for (const auto* wanted : { "Supermassive", "Dragonfly Hall" })
        for (const auto& description : plugins)
            if (choice == nullptr && description.name.containsIgnoreCase(wanted) && ! description.isInstrument)
                choice = &description;
    if (choice != nullptr)
    {
        Vst3Slot slot;
        if (slot.load(*choice).wasOk())
        {
            // 100 % wet, as a send effect should be.
            if (auto* plugin = slot.instance())
                for (auto* parameter : plugin->getParameters())
                {
                    const auto name = parameter->getName(64).trim().toLowerCase();
                    if (name == "mix" || name == "wet" || name == "dry/wet")
                        parameter->setValueNotifyingHost(1.0f);
                    else if (name.contains("dry"))
                        parameter->setValueNotifyingHost(0.0f);
                }
            const auto state = slot.saveState();
            if (state.isValid() && state.hasProperty("descriptionXml"))
            {
                chain::Node node;
                node.kind = "vst3";
                node.name = choice->name;
                node.plugin = state;
                sound.layout.add(node, static_cast<int>(sound.layout.serial.size()));
                return sound.toValueTree();
            }
        }
    }
    sound.reverbBypassed = false;
    sound.reverbMix = 1.0f;
    sound.reverbSize = 0.95f;
    sound.reverbDecay = 6.0f;
    sound.reverbDamping = 0.35f;
    sound.reverbPreDelayMs = 40.0f;
    sound.reverbLowCutHz = 200.0f;
    sound.reverbHighCutHz = 9000.0f;
    return sound.toValueTree();
}

juce::ValueTree MainComponent::rockGuitarSettings(int side)
{
    const auto& rig = daw::accompaniment::rockGuitarRig(side);
    const auto find = [this](const auto& library, const char* name) -> juce::String
    {
        const auto file = defaultAssetsDirectory().getChildFile(name);
        for (const auto& item : library.items())
            if (item.linkedFile == file && ! item.isMissing())
                return item.id.toString();
        return {};
    };
    auto sound = SoundState::defaults();
    sound.namId = find(namLibrary, rig.model);
    sound.irId = find(irLibrary, rig.cabinet);
    if (sound.namId.isEmpty())
        return {};
    sound.outputGainDb = rig.outputDb;
    if (const auto* model = curatedAmpLibrary.findByFile(rig.model))
    {
        sound.ampId = model->ampId;
        sound.configurationId = model->configurationId;
    }
    sound.irBypassed = sound.irId.isEmpty();
    return sound.toValueTree();
}

void MainComponent::showInstrumentMenu(const juce::Uuid& trackId, juce::Component& target)
{
    const auto* track = arrangementController.state().findTrack(trackId);
    if (track == nullptr || ! track->midi)
        return;
    const auto settings = track->instrument->settings;
    const auto isSynth = settings.getProperty("type").toString() == "synth";
    const auto isSampled = settings.getProperty("type").toString() == "guitar";
    const auto isOrgan = settings.getProperty("type").toString() == "organ";
    juce::PopupMenu menu;
    menu.addSectionHeader(uiText("Hammond-Orgel mit Leslie (setBfree)"));
    menu.addItem(uiText("Zugriegel, Leslie und Zerre einstellen …"), [this, trackId, isOrgan]
    {
        if (! isOrgan)
        {
            instrumentEditors.erase(trackId);
            if (const auto result = arrangementController.setTrackInstrument(trackId, daw::Organ::settingsFor(daw::Organ::rockPresetId())); result.failed())
            {
                status.setText(result.getErrorMessage(), juce::dontSendNotification);
                return;
            }
        }
        openOrganEditor(trackId);
    });
    for (const auto& preset : daw::Organ::presets())
    {
        const juce::String id(preset.id);
        menu.addItem(uiText(preset.name), true, isOrgan && settings.getProperty("preset").toString() == id, [this, trackId, id]
        {
            // An open editor follows the new registration.
            const auto editor = instrumentEditors.find(trackId);
            const auto wasOpen = editor != instrumentEditors.end() && editor->second->isVisible();
            instrumentEditors.erase(trackId);
            if (const auto result = arrangementController.setTrackInstrument(trackId, daw::Organ::settingsFor(id)); result.failed())
                status.setText(result.getErrorMessage(), juce::dontSendNotification);
            else if (wasOpen)
                openOrganEditor(trackId);
        });
    }
    menu.addSectionHeader(uiText("Gesampelte Instrumente"));
    for (const auto& bank : daw::GuitarSampler::bundledBanks())
    {
        const juce::String id(bank.id);
        menu.addItem(uiText(bank.name) + (bank.pickupFilter ? uiText(" – trocken, für Amp-Modelle in den Spur-Effekten") : juce::String()), true,
                     isSampled && settings.getProperty("bank").toString() == id, [this, trackId, id]
        {
            instrumentEditors.erase(trackId);
            if (const auto result = arrangementController.setTrackInstrument(trackId, daw::GuitarSampler::settingsFor(id)); result.failed())
                status.setText(result.getErrorMessage(), juce::dontSendNotification);
        });
    }
    menu.addSectionHeader(uiText("Eingebauter Synth"));
    for (int index = 0; index < daw::Synth::numPresets; ++index)
    {
        const auto preset = static_cast<daw::Synth::Preset>(index);
        menu.addItem(daw::Synth::presetName(preset), true, isSynth && daw::Synth::presetFromSettings(settings) == preset, [this, trackId, preset]
        {
            instrumentEditors.erase(trackId);
            arrangementController.setTrackInstrument(trackId, daw::synthInstrumentSettings(preset));
        });
    }
    menu.addSectionHeader(uiText("VST3-Instrumente"));
    const auto instruments = pluginCatalog.instruments();
    for (const auto& description : instruments)
        menu.addItem(description.name + (description.manufacturerName.isNotEmpty() ? "  (" + description.manufacturerName + ")" : juce::String()), true,
                     ! isSynth && ! isSampled && settings.getProperty("name").toString() == description.name, [this, trackId, description]
                     {
                         if (const auto result = setInstrumentSource(trackId, &description); result.failed())
                             status.setText(result.getErrorMessage(), juce::dontSendNotification);
                     });
    if (instruments.isEmpty())
        menu.addItem(uiText("(keine gefunden – Plugins verwalten …)"), false, false, [] {});
    menu.addSeparator();
    menu.addItem(uiText("Plugin-Fenster öffnen"), ! isSynth && ! isSampled, false, [this, trackId] { openInstrumentEditor(trackId); });
    menu.addItem(uiText("Plugins verwalten / importieren …"), [this] { showPluginManager(); });
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&target));
}

void MainComponent::scanPlugins(const juce::StringArray& only, std::function<void()> done)
{
    if (scanningPlugins)
        return;
    scanningPlugins = true;
    status.setText(uiText("Suche VST3-Plugins (in separaten Prozessen) …"), juce::dontSendNotification);
    const auto everything = only.isEmpty();
    if (pluginManager != nullptr)
        pluginManager->refresh();
    const juce::Component::SafePointer<MainComponent> self(this);
    pluginScanPool.addJob([self, catalogCopy = pluginCatalog, only, everything, done]
    {
        // Linux: a full search first sets up the Windows plugins (yabridge), whose
        // bridges then turn up in ~/.vst3 like any other plugin.
        juce::String bridgeStatus = catalogCopy.bridgeStatus;
        if (everything && windowsbridge::isSupportedPlatform()
            && (windowsbridge::bundledPluginFolder().isDirectory() || ! catalogCopy.windowsFolders.isEmpty()))
        {
            const auto error = windowsbridge::bridge(catalogCopy.windowsFolders);
            bridgeStatus = error.isNotEmpty() ? error : uiText("Windows-Plugins über yabridge eingerichtet (") + windowsbridge::wineVersion() + ").";
        }
        const auto files = everything ? catalogCopy.filesToScan() : only;
        auto result = PluginCatalog::scan(files);
        juce::MessageManager::callAsync([self, files, everything, result = std::move(result), bridgeStatus, done]
        {
            if (self == nullptr)
                return;
            self->scanningPlugins = false;
            auto& catalog = self->pluginCatalog;
            catalog.bridgeStatus = bridgeStatus;
            if (everything)
            {
                // Plugins that are gone leave the catalog with a full scan.
                catalog.plugins.clear();
                catalog.failures.clear();
            }
            catalog.merge(files, result);
            self->savePluginCatalog();
            auto message = juce::String(result.found.size()) + uiText(" VST3-Plugin(s) gefunden");
            if (! result.failures.empty())
                message << uiText(", ") << static_cast<int>(result.failures.size()) << uiText(" Datei(en) fehlerhaft – siehe „Plugins verwalten“");
            self->status.setText(message + ".", juce::dontSendNotification);
            if (self->pluginManager != nullptr)
                self->pluginManager->refresh();
            if (done)
                done();
        });
    });
}

void MainComponent::savePluginCatalog()
{
    auto uiState = audioEngine.appSettings().loadUiState();
    if (! uiState.isValid())
        uiState = juce::ValueTree("uiState");
    for (const auto* old : { "pluginCatalog", "vst3Catalog", "drumInstruments" })
        uiState.removeChild(uiState.getChildWithName(old), nullptr);
    uiState.appendChild(pluginCatalog.toValueTree(), nullptr);
    audioEngine.appSettings().saveUiState(uiState);
    updateChainStrip();
}

namespace
{
} // namespace

void MainComponent::ensurePluginManager()
{
    if (pluginManager != nullptr)
        return;
    nam::ui::PluginManagerComponent::Host host;
    host.catalog = [this]() -> PluginCatalog& { return pluginCatalog; };
    host.changed = [this] { savePluginCatalog(); };
    host.scan = [this](const juce::StringArray& files, std::function<void()> done) { scanPlugins(files, std::move(done)); };
    host.scanning = [this] { return scanningPlugins; };
    pluginManager = std::make_unique<nam::ui::PluginManagerComponent>(std::move(host));
}

void MainComponent::showPluginManager() { showSettings(2); }

nam::ui::TrackFxComponent::Sources MainComponent::trackFxSources()
{
    nam::ui::TrackFxComponent::Sources sources;
    // As in the rig: the amps of the collection with their configurations, then the own models.
    const auto bundled = defaultAssetsDirectory().getParentDirectory();
    juce::Array<juce::File> curatedFiles;
    for (const auto& model : curatedAmpLibrary.models())
    {
        const auto file = defaultAssetsDirectory().getChildFile(model.namFile);
        for (const auto& item : namLibrary.items())
            if (item.linkedFile == file)
            {
                sources.amps.push_back({ model.configurationName, item.id.toString(), model.manufacturer + " " + model.ampName });
                curatedFiles.add(file);
                break;
            }
    }
    for (const auto& item : namLibrary.items())
        if (! curatedFiles.contains(item.linkedFile) && ! item.isMissing())
            sources.amps.push_back({ item.displayName, item.id.toString(),
                                     item.linkedFile.isAChildOf(bundled) ? juce::String("Weitere Modelle") : juce::String() });
    for (const auto& item : irLibrary.items())
        if (! item.isMissing())
            sources.irs.push_back({ item.displayName, item.id.toString() });
    for (const auto& file : defaultAssetsDirectory().getSiblingFile("pedal-models").findChildFiles(juce::File::findFiles, false, "*.nam"))
        sources.pedals.push_back({ file.getFileNameWithoutExtension(), file.getFullPathName() });
    std::sort(sources.pedals.begin(), sources.pedals.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
    sources.captureLiveRig = [this] { return captureSoundState(); };
    sources.plugins = [this] { return pluginCatalog.visible(); };
    sources.rescanPlugins = [this](std::function<void()> done) { scanPlugins({}, std::move(done)); };
    sources.managePlugins = [this] { showPluginManager(); };
    sources.importFiles = [this](bool nam, std::function<void()> done) { importModelFiles(nam, std::move(done)); };
    sources.reload = [this] { return trackFxSources(); };
    return sources;
}

void MainComponent::applyTrackSound(RigChain& chain, const SoundState& sound)
{
    chain.applyEffectState(sound);
    chain.setNamPedal(sound.namPedalPath, sound.namPedalBypassed, sound.namPedalInputDb, sound.namPedalOutputDb);
    auto* rig = dynamic_cast<TrackRig*>(&chain);
    if (rig == nullptr)
        return;
    if (rig->namId != sound.namId)
    {
        rig->namId = sound.namId;
        if (const auto* item = namLibrary.find(juce::Uuid(sound.namId)); item != nullptr && ! item->isMissing())
            chain.loadNamAsync(item->linkedFile);
        else
            chain.setNamBypassed(true);
    }
    if (sound.namId.isEmpty())
        chain.setNamBypassed(true);
    if (rig->irId != sound.irId)
    {
        rig->irId = sound.irId;
        if (const auto* item = irLibrary.find(juce::Uuid(sound.irId)); item != nullptr && ! item->isMissing())
            chain.loadIr(item->linkedFile);
    }
    if (sound.irId.isEmpty())
        chain.setIrBypassed(true);
    chain.setLayout(sound.layout); // plugins reload only when their state changed
}

void MainComponent::exportDesignPreviews(const juce::File& folder, std::function<void()> done)
{
    folder.createDirectory();
    const auto original = getBounds();
    const auto originalView = view;
    const auto write = [folder](const juce::Image& image, const juce::String& name)
    {
        const auto file = folder.getChildFile(name + ".png");
        file.deleteFile();
        juce::FileOutputStream stream(file);
        juce::PNGImageFormat().writeImageToStream(image, stream);
    };
    const auto snapshot = [this, &write](const juce::String& name) { write(createComponentSnapshot(getLocalBounds(), true, 1.0f), name); };
    // Components that normally sit in their own window or call-out: on a window-coloured ground.
    const auto snapshotOf = [&write](juce::Component& component, const juce::String& name)
    {
        juce::Image image(juce::Image::ARGB, component.getWidth(), component.getHeight(), true);
        {
            juce::Graphics g(image);
            g.fillAll(Theme::surface());
            g.drawImageAt(component.createComponentSnapshot(component.getLocalBounds(), true, 1.0f), 0, 0);
        }
        write(image, name);
    };

    // The amp's picture is folded in the pictures of the rig, whatever the user has chosen.
    const auto pictureShown = ampImageShown;
    setAmpImageShown(false, false);
    for (auto size : { juce::Point<int>(1020, 821), juce::Point<int>(1280, 860), juce::Point<int>(1800, 1040), juce::Point<int>(2560, 1380) })
    {
        setSize(size.x, size.y);
        const auto prefix = juce::String(size.x) + "-";
        setView(View::rig);
        // The amp's picture on its way and open (folded: every other picture of the rig).
        for (const auto percent : { 25, 50, 75 })
        {
            ampImageReveal = static_cast<float>(percent) / 100.0f;
            layoutAmpCard();
            ampImagePanel.finishFade();
            snapshot(prefix + "amp-image-unfolding-" + juce::String(percent));
        }
        setAmpImageShown(true, false);
        snapshot(prefix + "amp-image-open");
        setAmpImageShown(false, false);
        for (int card : { 0, 1, 2, 3, 4, 5, 6 })
        {
            effectParameters.previewExpanded(card);
            snapshot(prefix + "card" + juce::String(card));
        }
        const auto savedEffects = effectParameters.state();
        for (int voice : { 1, 2 })
        {
            auto preview = savedEffects;
            preview.driveType = voice;
            effectParameters.setState(preview);
            effectParameters.previewExpanded(0);
            snapshot(prefix + "drive" + juce::String(voice));
        }
        effectParameters.setState(savedEffects);
        effectParameters.previewExpanded(0);

        // The other block editors and the diagnostics overlay.
        for (const auto* block : { "pitch", "geq", "amp" })
        {
            openChainBlock(block, false);
            snapshot(prefix + "editor-" + juce::String(block));
        }
        openChainBlock("drive", false);
        diagnosticsToggle.setToggleState(true, juce::sendNotificationSync);
        timerCallback();
        resized();
        snapshot(prefix + "rig-diagnostics");
        diagnosticsToggle.setToggleState(false, juce::sendNotificationSync);
        timerCallback();

        setView(View::arrangement);
        snapshot(prefix + "arrangement");
        arrangementView.previewLoop(true);
        snapshot(prefix + "arrangement-loop");
        arrangementView.previewLoop(false);
        setView(View::library);
        snapshot(prefix + "library");
    }
    setBounds(original);
    setView(View::rig);
    setAmpImageShown(pictureShown, false);

    // Separate windows and call-outs.
    {
        nam::ui::GraphicEqComponent eq;
        eq.setValues(currentSound.graphicEqBypassed, currentSound.graphicEqDb);
        eq.setSize(560, 330);
        snapshotOf(eq, "window-graphic-eq");
        nam::ui::PitchShiftComponent pitch;
        pitch.setSettings({ currentSound.pitchBypassed, currentSound.pitchSemitones, currentSound.pitchMix,
                            currentSound.pitchFormantPreserved, currentSound.pitchHighQuality, currentSound.pitchAnalogOctave });
        snapshotOf(pitch, "window-pitch");
        snapshotOf(pedalPanel, "window-pedal");
        const std::unique_ptr<juce::Component> shortcuts(new nam::ui::ShortcutEditor(*commandManager.getKeyMappings()));
        shortcuts->setSize(720, 760);
        snapshotOf(*shortcuts, "window-shortcuts");
        showSettings(2);
        snapshotOf(*pluginManager, "window-plugins");
        if (auto* content = settingsWindow->getContentComponent())
        {
            auto& dialog = static_cast<SettingsDialog&>(*settingsWindow);
            dialog.showPage(SettingsDialog::audioPage);
            snapshotOf(*content, "window-settings-audio");
            dialog.showPage(SettingsDialog::generalPage);
            snapshotOf(*content, "window-settings-general");
            // The update page with made-up releases (no network in the preview).
            update::Updater sample(JAMFOUNDRY_VERSION);
            const auto installed = update::Version::parse(JAMFOUNDRY_VERSION).value_or(update::Version {});
            std::vector<update::Release> releases;
            for (int step : { 2, 1 })
            {
                update::Release release;
                release.version = { installed.major, installed.minor + step, 0 };
                release.tag = "v" + release.version.toString();
                release.published = juce::Time(2026, 9 + step, 3, 12, 0); // months count from 0
                release.body = "## New in " + release.version.toString() + "\n\n- **Updates in the app.** Settings > Updates finds, downloads and installs new versions.\n"
                               "- Faster plugin scan.\n- Fixes for recording with ASIO.\n\n## Download\n\n| | |\n| --- | --- |\n";
                release.assets.push_back({ "JamFoundry-" + release.tag + "-setup.exe", "https://example.invalid/setup.exe", 182 * 1024 * 1024, {} });
                releases.push_back(release);
            }
            sample.showPreview(releases);
            nam::ui::UpdatePage page(sample, {});
            page.setSize(content->getWidth(), content->getHeight() - 36);
            snapshotOf(page, "window-settings-update");
        }
        settingsWindow->setVisible(false);
        if (! arrangementController.state().tracks.empty())
        {
            nam::ui::TrackFxComponent trackFx(arrangementController, arrangementController.state().tracks.front().id, trackFxSources());
            trackFx.setSize(980, 780);
            snapshotOf(trackFx, "window-track-fx");
        }
        {
            nam::ui::JamTrackPanel jam(arrangementController, {}, {});
            snapshotOf(jam, "window-jam-track");
            jam.show(0, 2, nam::ui::JamTrackPanel::chords);
            snapshotOf(jam, "window-jam-track-chords");
            jam.show(0, 2, nam::ui::JamTrackPanel::guitars);
            snapshotOf(jam, "window-jam-track-guitars");
            jam.show(0, 1, -1);
            snapshotOf(jam, "window-jam-track-drums");
            jam.show(1, 2, nam::ui::JamTrackPanel::pad);
            snapshotOf(jam, "window-jam-track-atmo");
            nam::ui::OrganEditor organ(arrangementController, juce::Uuid::null());
            for (auto* child : organ.getChildren())
                child->setEnabled(true);
            snapshotOf(organ, "window-organ");
        }
        for (const auto& track : arrangementController.state().tracks)
            if (track.drums && arrangementView.createDrumEditor)
            {
                const auto drumMachine = arrangementView.createDrumEditor(track.id, 0);
                snapshotOf(*drumMachine, "window-drum-machine");
                break;
            }
        juce::AlertWindow alert(uiText("Sound löschen"), uiText("Den ausgewählten Sound löschen?"), juce::MessageBoxIconType::WarningIcon);
        alert.addButton(uiText("Löschen"), 1);
        alert.addButton("Abbrechen", 0);
        alert.setLookAndFeel(&lookAndFeel);
        write(alert.createComponentSnapshot(alert.getLocalBounds(), true, 1.0f), "window-alert");
        alert.setLookAndFeel(nullptr);
    }

    if (!rigLibrary.rigs().isEmpty())
    {
        const auto savedSound=captureSoundState();
        const auto savedLoaded=loadedPreset;
        const auto savedLast=audioEngine.appSettings().loadLastPreset();
        loadRig(0);
        write(createComponentSnapshot(getLocalBounds()), "complete-rig");
        const auto checkSound=captureSoundState();
        juce::XmlElement result("RigUiCheck");
        result.setAttribute("rig",checkSound.rigId);
        result.setAttribute("extraEffectsOff",checkSound.driveBypassed && checkSound.autoWahBypassed && checkSound.chorusBypassed && checkSound.delayBypassed && checkSound.reverbBypassed && std::all_of(checkSound.layout.serial.begin(), checkSound.layout.serial.end(), [](const chain::Node& n) { return n.kind != "vst3" || n.bypassed; }));
        result.writeTo(folder.getChildFile("rig-ui-check.xml"));
        applySoundState(savedSound);
        loadedPreset=savedLoaded; presetBrowser.setSelectedFactory(-1); presetBrowser.setSelectedPreset(savedLoaded);
        if(savedLast) audioEngine.appSettings().saveLastPreset(*savedLast);
        else audioEngine.appSettings().clearLastPreset();
    }

    // Real desktop windows: a menu, then a call-out, each captured once it is up.
    const juce::Component::SafePointer<MainComponent> self(this);
    const auto captureOthers = [self, write](const juce::String& name)
    {
        auto& desktop = juce::Desktop::getInstance();
        int count = 0;
        for (int index = 0; index < desktop.getNumComponents(); ++index)
            if (auto* window = desktop.getComponent(index); window != nullptr && window->isVisible() && window != self->getTopLevelComponent()
                                                            && dynamic_cast<juce::TooltipWindow*>(window) == nullptr)
                write(window->createComponentSnapshot(window->getLocalBounds(), true, 1.0f), name + juce::String(count++));
    };
    presetBrowser.showSelectorPopup();
    juce::Timer::callAfterDelay(450, [self, captureOthers, originalView, done]
    {
        if (self == nullptr)
            return;
        captureOthers("window-menu");
        juce::PopupMenu::dismissAllActiveMenus();
        juce::Timer::callAfterDelay(450, [self, captureOthers, originalView, done]
        {
            if (self == nullptr)
                return;
            captureOthers("window-callout");
            auto& desktop = juce::Desktop::getInstance();
            for (int index = desktop.getNumComponents(); --index >= 0;)
                if (auto* box = dynamic_cast<juce::CallOutBox*>(desktop.getComponent(index)))
                    box->dismiss();
            // Editors of the arrangement that need no particular track.
            self->arrangementView.openProgressionEditor(0);
            self->arrangementView.openJamTrack(nam::ui::JamTrackPanel::drums);
            juce::Timer::callAfterDelay(450, [self, captureOthers, originalView, done]
            {
                if (self == nullptr)
                    return;
                captureOthers("window-editor");
                auto& windows = juce::Desktop::getInstance();
                for (int index = windows.getNumComponents(); --index >= 0;)
                    if (auto* window = dynamic_cast<juce::DocumentWindow*>(windows.getComponent(index)); window != nullptr && window != self->getTopLevelComponent())
                        window->closeButtonPressed();
                self->setView(originalView);
                if (done)
                    done();
            });
        });
    });
}

void MainComponent::paint(juce::Graphics& g)
{
    Theme::fillBackdrop(g, getLocalBounds());
    const auto width = static_cast<float>(getWidth());

    // Top bar: brand, navigation, audio status.
    g.setColour(Theme::panel());
    g.fillRect(topBar);
    g.setColour(juce::Colours::black.withAlpha(0.55f));
    g.drawHorizontalLine(topBar.getBottom() - 1, 0.0f, width);
    if (! brandHidden)
        nam::ui::BrandLogo::draw(g, brandArea);

    // Status bar.
    g.setColour(Theme::panel());
    g.fillRect(statusBar);
    g.setColour(juce::Colours::black.withAlpha(0.55f));
    g.drawHorizontalLine(statusBar.getY(), 0.0f, width);

    if (view != View::rig)
        return;

    // The rig's surfaces, in its own coordinates (enlarged with its controls on big windows).
    juce::Graphics::ScopedSaveState rigState(g);
    g.addTransform(juce::AffineTransform::scale(rigScale));

    // Sound bar: one selector for own sounds and factory sounds.
    Theme::drawCard(g, soundBar.toFloat());

    // Signal chain.
    Theme::drawCard(g, chainCard.toFloat());
    {
        auto header = chainCard.reduced(18, 0).removeFromTop(38);
        Theme::drawCaption(g, "SIGNALKETTE", header.removeFromLeft(140));
    }

    // Amp: model and configuration, the five main controls between the meters.
    Theme::drawCard(g, ampCard.toFloat());
    if (ampCaptionAlpha >= 1.0f)
        Theme::drawCaption(g, "AMP", ampCaption);
    else if (ampCaptionAlpha > 0.0f)
    {
        g.beginTransparencyLayer(ampCaptionAlpha);
        Theme::drawCaption(g, "AMP", ampCaption);
        g.endTransparencyLayer();
    }
    nam::ui::drawIcon(g, nam::ui::Icon::chevronRight, selectorArrow.toFloat().withSizeKeepingCentre(16.0f, 16.0f), Theme::faintText());
    for (const auto& divider : ampDividers)
    {
        // Hairlines on whole pixels, so they stay crisp while they move.
        const auto start = divider.line.getStart().roundToInt(), end = divider.line.getEnd().roundToInt();
        g.setColour(juce::Colours::white.withAlpha(0.06f * divider.alpha));
        g.fillRect(juce::Rectangle<int>(start, end).withSize(juce::jmax(1, end.x - start.x), juce::jmax(1, end.y - start.y)));
    }

    // Effects: the panel paints its cards on this surface.
    Theme::drawCard(g, effectParameters.getBounds().toFloat());

    // Levels: what comes in and what goes out, and what the rig is listening to.
    Theme::drawCard(g, sourceCard.toFloat());
    Theme::drawCaption(g, "PEGEL", sourceCard.reduced(18, 0).removeFromTop(40));
}

void MainComponent::updateLibraryActions()
{
    namBrowser.setActive(activeLibrary == &namBrowser);
    irBrowser.setActive(activeLibrary == &irBrowser);
    libraryImport.setButtonText(activeLibrary->typeName() + " importieren");
    const auto selected = activeLibrary->hasSelection();
    libraryRename.setEnabled(selected);
    libraryTags.setEnabled(selected);
    libraryDelete.setEnabled(selected);
    libraryRelink.setEnabled(activeLibrary->selectionIsMissing());
}

void MainComponent::resized()
{
    if (setupWizard != nullptr)
        setupWizard->setBounds(getLocalBounds());
    if (intro != nullptr && intro->getBounds() != getLocalBounds())
    {
        // The intro was drawn for the old size: the app simply takes over.
        intro.reset();
        brandHidden = false;
    }
    auto area = getLocalBounds();
    topBar = area.removeFromTop(54);
    statusBar = area.removeFromBottom(30);
    {
        auto bar = topBar.reduced(16, 0);
        brandArea = bar.removeFromLeft(176);
        bar.removeFromLeft(8);
        const auto tabsWidth = tabs.idealWidth();
        tabs.setBounds(bar.removeFromLeft(tabsWidth).withSizeKeepingCentre(tabsWidth, 34));
        settingsButton.setBounds(bar.removeFromRight(36).withSizeKeepingCentre(36, 32));
        bar.removeFromRight(6);
        shortcutsButton.setBounds(bar.removeFromRight(36).withSizeKeepingCentre(36, 32));
        bar.removeFromRight(12);
        bar.removeFromLeft(16);
        const auto chipWidth = juce::jmin(audioChip.idealWidth(), bar.getWidth());
        audioChip.setBounds(bar.removeFromRight(chipWidth).withSizeKeepingCentre(chipWidth, 30));
    }
    {
        auto bar = statusBar.reduced(16, 0);
        diagnosticsToggle.setBounds(bar.removeFromRight(84).withSizeKeepingCentre(84, 22));
        bar.removeFromRight(14);
        latency.setBounds(bar.removeFromRight(juce::jmin(380, bar.getWidth() / 2)));
        status.setBounds(bar.withTrimmedLeft(-4));
    }
    captureOverlay.setBounds(getLocalBounds().reduced(16, 62).removeFromTop(nam::ui::ProblemCaptureOverlay::height).removeFromRight(nam::ui::ProblemCaptureOverlay::width));
    if (diagnosticsPanel.isVisible())
        diagnosticsPanel.setBounds(area.reduced(16, 10).removeFromBottom(juce::jmin(diagnosticsPanel.preferredHeight(), area.getHeight() - 20)).removeFromRight(juce::jmin(640, area.getWidth() - 32)));

    soundBar = chainCard = ampCard = sourceCard = ampCaption = selectorArrow = {};
    ampDividers.clear();
    if (view == View::arrangement)
    {
        // The arrangement and the library use the whole window; the live rig keeps running.
        arrangementView.setBounds(area);
        return;
    }
    if (view == View::library)
    {
        auto content = area.reduced(16, 14);
        libraryActionRow = content.removeFromBottom(30);
        {
            auto row = libraryActionRow;
            libraryImport.setBounds(row.removeFromLeft(150));
            libraryDelete.setBounds(row.removeFromRight(96));
            row.removeFromRight(14);
            libraryRelink.setBounds(row.removeFromRight(128));
            row.removeFromRight(6);
            libraryTags.setBounds(row.removeFromRight(72));
            row.removeFromRight(6);
            libraryRename.setBounds(row.removeFromRight(108));
        }
        content.removeFromBottom(12);
        namBrowser.setBounds(content.removeFromLeft((content.getWidth() - 12) / 2));
        content.removeFromLeft(12);
        irBrowser.setBounds(content);
        return;
    }
    // Big windows enlarge the rig (up to 140 %) rather than spreading it thin.
    rigScale = juce::jlimit(1.0f, 1.4f, juce::jmin(static_cast<float>(area.getWidth()) / 1500.0f, static_cast<float>(area.getHeight()) / 840.0f));
    const auto transform = juce::AffineTransform::scale(rigScale);
    for (auto* component : rigComponents())
        component->setTransform(transform);
    layoutRig((area.toFloat() / rigScale).toNearestInt());
}

void MainComponent::layoutRig(juce::Rectangle<int> area)
{
    constexpr int gap = 12;
    // On very wide windows the rig stays centred at a comfortable width.
    auto content = area.withSizeKeepingCentre(juce::jmin(1720, area.getWidth()), area.getHeight()).reduced(16, 14);

    soundBar = content.removeFromTop(52);
    {
        presetBrowser.setBounds(soundBar.reduced(16, 11));
    }
    content.removeFromTop(gap);

    {
        // Many blocks scroll sideways; a second row appears for blocks beside the chain.
        const auto inner = content.getWidth() - 32;
        const auto stripWidth = chainStrip.preferredWidth(inner);
        const auto stripHeight = chainStrip.preferredHeight();
        const auto viewHeight = stripHeight + (stripWidth > inner ? 12 : 0);
        chainCard = content.removeFromTop(38 + viewHeight + 12);
        chainViewport.setBounds(chainCard.reduced(16, 0).withTrimmedTop(38).withHeight(viewHeight));
        chainStrip.setSize(stripWidth, stripHeight);
        chainHelp.setBounds(chainCard.reduced(16, 0).removeFromTop(38).removeFromRight(24).withSizeKeepingCentre(22, 22));
    }
    content.removeFromTop(gap);

    effectParameters.setBounds(content.removeFromRight(juce::jlimit(320, 440, content.getWidth() * 34 / 100)));
    content.removeFromRight(gap);

    // The amp takes the larger share; the level history keeps the rest.
    ampCard = content.removeFromTop(juce::jlimit(240, 480, juce::jmin(content.getHeight() - gap - 150, content.getHeight() * 66 / 100)));
    layoutAmpCard();
    content.removeFromTop(gap);

    sourceCard = content;
    {
        auto card = sourceCard.reduced(18, 0);
        auto header = card.removeFromTop(40);
        header.removeFromLeft(64); // the caption
        liveHint.setBounds(header);
        card.removeFromBottom(14);
        liveHint.setVisible(true);
        levelHistory.setVisible(true);
        levelHistory.setBounds(card);
    }
}

//==============================================================================
// The amp's picture.

MainComponent::AmpCardLayout MainComponent::ampCardLayout(juce::Rectangle<int> cardBounds, bool pictureOpen)
{
    AmpCardLayout layout;
    const auto whole = cardBounds.toFloat();
    auto card = whole.reduced(18.0f, 0.0f);
    if (pictureOpen)
    {
        // The picture takes the card's left side from top to bottom; everything else moves over.
        const auto frame = whole.reduced(12.0f);
        layout.picture = frame.withWidth(juce::jlimit(200.0f, juce::jmax(200.0f, whole.getWidth() * 0.4f), frame.getHeight() * 1.22f));
        card.setLeft(layout.picture.getRight() + 16.0f);
    }
    const auto header = card.removeFromTop(44.0f);
    layout.caption = header;
    if (! pictureOpen)
        layout.picture = juce::Rectangle<float>(34.0f, 24.0f).withPosition(header.getX() + 46.0f, header.getCentreY() - 12.0f);

    // Amp > configuration, then the cabinet: one row, or the cabinet below when the picture leaves little room.
    auto selectors = card.removeFromTop(34.0f);
    if (card.getWidth() < 520.0f)
    {
        card.removeFromTop(6.0f);
        layout.cabinet = card.removeFromTop(34.0f);
    }
    else
    {
        layout.cabinet = selectors.removeFromRight(juce::jlimit(150.0f, 260.0f, selectors.getWidth() * 0.28f));
        selectors.removeFromRight(12.0f);
    }
    const auto half = (selectors.getWidth() - 28.0f) * 0.5f;
    layout.amp = selectors.removeFromLeft(half);
    layout.arrow = selectors.removeFromLeft(28.0f);
    layout.configuration = selectors;

    card.removeFromTop(10.0f);
    card.removeFromBottom(12.0f);
    layout.inputMeter = card.removeFromLeft(40.0f);
    layout.outputMeter = card.removeFromRight(40.0f);
    card.reduce(10.0f, 0.0f);
    // Five knobs in a row need their width; with less, the tone controls go above the two levels.
    layout.stacked = card.getWidth() / 5.0f < 84.0f && card.getHeight() >= 170.0f;
    if (! layout.stacked)
    {
        const auto cell = card.getWidth() / 5.0f;
        for (size_t index = 0; index < layout.knobs.size(); ++index)
            layout.knobs[index] = card.withX(card.getX() + cell * static_cast<float>(index)).withWidth(cell).reduced(6.0f, 0.0f);
        for (const auto x : { card.getX() + cell, card.getX() + 4.0f * cell })
            layout.dividers.push_back({ x, card.getY() + 18.0f, x, card.getBottom() - 18.0f });
    }
    else
    {
        constexpr auto rowGap = 12.0f;
        const auto top = card.removeFromTop((card.getHeight() - rowGap) * 0.5f);
        card.removeFromTop(rowGap);
        const auto third = top.getWidth() / 3.0f, halfWidth = card.getWidth() * 0.5f;
        for (size_t index = 1; index <= 3; ++index)
            layout.knobs[index] = top.withX(top.getX() + third * static_cast<float>(index - 1)).withWidth(third).reduced(4.0f, 0.0f);
        layout.knobs[0] = card.withWidth(halfWidth).reduced(4.0f, 0.0f);
        layout.knobs[4] = card.withTrimmedLeft(halfWidth).reduced(4.0f, 0.0f);
        const auto line = top.getBottom() + rowGap * 0.5f;
        layout.dividers.push_back({ top.getX() + 12.0f, line, top.getRight() - 12.0f, line });
    }
    return layout;
}

void MainComponent::layoutAmpCard()
{
    if (ampCard.isEmpty())
        return;
    const auto folded = ampCardLayout(ampCard, false), open = ampCardLayout(ampCard, true);
    const auto t = ampImageReveal, unit = juce::jlimit(0.0f, 1.0f, t);
    const auto smooth = [](float value)
    {
        value = juce::jlimit(0.0f, 1.0f, value);
        return value * value * (3.0f - 2.0f * value);
    };
    const auto mix = [](float from, float to, float amount) { return from + (to - from) * amount; };
    // Every edge can follow its own clock, so fields change their row without crossing each other.
    const auto between = [&mix](const juce::Rectangle<float>& from, const juce::Rectangle<float>& to,
                                float left, float top, float right, float bottom)
    {
        return juce::Rectangle<float>::leftTopRightBottom(mix(from.getX(), to.getX(), left), mix(from.getY(), to.getY(), top),
                                                           mix(from.getRight(), to.getRight(), right), mix(from.getBottom(), to.getBottom(), bottom));
    };

    // Sideways everything follows the reveal. Where the open layout has other rows (cabinet below,
    // knobs in two rows), the rows part first ("early") and the fields widen into them afterwards ("late").
    const auto cabinetDrops = ! juce::approximatelyEqual(folded.cabinet.getY(), open.cabinet.getY());
    const auto reflow = cabinetDrops || folded.stacked != open.stacked;
    const auto early = reflow ? smooth(unit / 0.32f) : t;
    const auto late = cabinetDrops ? smooth((unit - 0.4f) / 0.6f) : t;

    ampSelector.setBounds(between(folded.amp, open.amp, t, t, t, t).toNearestInt());
    selectorArrow = between(folded.arrow, open.arrow, t, t, t, t).toNearestInt();
    configurationSelector.setBounds(between(folded.configuration, open.configuration, t, t, late, t).toNearestInt());
    irSelector.setBounds(between(folded.cabinet, open.cabinet, late, early, t, early).toNearestInt());
    inputMeter.setBounds(between(folded.inputMeter, open.inputMeter, t, early, t, t).toNearestInt());
    outputMeter.setBounds(between(folded.outputMeter, open.outputMeter, t, early, t, t).toNearestInt());
    size_t index = 0;
    for (auto* knob : { &inputGain, &bass, &mid, &treble, &outputGain })
    {
        knob->setBounds(between(folded.knobs[index], open.knobs[index], t, early, t, early).toNearestInt());
        ++index;
    }

    // The picture stays a thumbnail until the fields have made room beside it, then grows into
    // that room: its right edge keeps the same distance to them all the way.
    const auto contentLeft = mix(folded.amp.getX(), open.amp.getX(), t);
    const auto gap = open.amp.getX() - open.picture.getRight();
    const auto travel = open.amp.getX() - folded.amp.getX();
    const auto roomAt = travel > 1.0f ? juce::jlimit(0.0f, 0.9f, (folded.picture.getRight() + gap - folded.amp.getX()) / travel) : 0.0f;
    const auto grow = smooth((unit - roomAt) / (1.0f - roomAt));
    auto picture = between(folded.picture, open.picture, grow, grow, grow, grow);
    picture.setRight(juce::jmax(folded.picture.getRight(), contentLeft - gap));
    ampImagePanel.setBounds(picture.toNearestInt());
    ampImagePanel.setReveal(grow);

    // The caption does not travel under the picture: it fades out at its old place and in at the new one.
    ampCaption = (unit < 0.5f ? folded.caption : open.caption).toNearestInt();
    ampCaptionAlpha = unit < 0.5f ? smooth(1.0f - unit / 0.3f) : smooth((unit - 0.7f) / 0.3f);

    // Dividers of the same arrangement move along; different ones fade into each other.
    ampDividers.clear();
    if (folded.stacked == open.stacked && folded.dividers.size() == open.dividers.size())
        for (size_t line = 0; line < folded.dividers.size(); ++line)
        {
            const auto point = [&](juce::Point<float> from, juce::Point<float> to)
            {
                return juce::Point<float>(mix(from.x, to.x, t), mix(from.y, to.y, early));
            };
            ampDividers.push_back({ { point(folded.dividers[line].getStart(), open.dividers[line].getStart()),
                                      point(folded.dividers[line].getEnd(), open.dividers[line].getEnd()) }, 1.0f });
        }
    else
    {
        for (const auto& line : folded.dividers)
            ampDividers.push_back({ line, smooth(1.0f - unit / 0.25f) });
        for (const auto& line : open.dividers)
            ampDividers.push_back({ line, smooth((unit - 0.6f) / 0.4f) });
    }
    repaint((ampCard.toFloat().expanded(28.0f) * rigScale).getSmallestIntegerContainer());
}

void MainComponent::setAmpImageShown(bool shown, bool animate)
{
    const auto changed = ampImageShown != shown;
    ampImageShown = shown;
    // Kept at once, not only on an orderly close.
    if (changed && animate)
    {
        auto& settings = audioEngine.appSettings();
        auto uiState = settings.loadUiState();
        if (! uiState.isValid())
            uiState = juce::ValueTree("uiState");
        uiState.setProperty("ampImageShown", ampImageShown, nullptr);
        settings.saveUiState(uiState);
    }
    ampImageLastFrame = 0.0;
    if (animate && isShowing() && view == View::rig)
    {
        ampImageAnimating = true;
        return;
    }
    ampImageAnimating = false;
    ampImageReveal = shown ? 1.0f : 0.0f;
    ampImageVelocity = 0.0f;
    layoutAmpCard();
}

void MainComponent::animateAmpImage()
{
    if (! ampImageAnimating)
        return;
    const auto now = juce::Time::getMillisecondCounterHiRes() / 1000.0;
    auto elapsed = ampImageLastFrame > 0.0 ? juce::jlimit(0.0, 0.05, now - ampImageLastFrame) : 1.0 / 60.0;
    ampImageLastFrame = now;

    // A spring just short of critical damping: it starts quickly, lands softly, and a click
    // in mid-flight turns it around without a jump.
    constexpr double stiffness = 210.0, damping = 25.0, step = 1.0 / 240.0;
    const auto target = ampImageShown ? 1.0 : 0.0;
    double position = ampImageReveal, velocity = ampImageVelocity;
    for (; elapsed > 0.0; elapsed -= step)
    {
        const auto h = juce::jmin(step, elapsed);
        velocity += (stiffness * (target - position) - damping * velocity) * h;
        position += velocity * h;
    }
    if (std::abs(target - position) < 0.0015 && std::abs(velocity) < 0.02)
    {
        position = target;
        velocity = 0.0;
        ampImageAnimating = false;
    }
    ampImageReveal = static_cast<float>(position);
    ampImageVelocity = static_cast<float>(velocity);
    layoutAmpCard();
}

MainComponent::AmpIdentity MainComponent::ampIdentityFor(const juce::File& namFile) const
{
    if (namFile == juce::File())
        return {};
    // Every configuration of a bundled amp shows the same picture.
    const auto defaults = defaultAssetsDirectory();
    for (const auto& model : curatedAmpLibrary.models())
        if (defaults.getChildFile(model.namFile) == namFile)
            return { AmpImageStore::keyForAmp(model.ampId), (model.manufacturer + " " + model.ampName).trim(), curatedAmpLibrary.imagePage(model.ampId) };

    AmpIdentity identity { AmpImageStore::keyForModelFile(namFile), namFile.getFileNameWithoutExtension(), {} };
    for (const auto& item : namLibrary.items())
        if (item.linkedFile == namFile)
            identity.name = item.displayName;
    for (const auto& rig : rigLibrary.rigs())
        if (rig.ampFile == namFile && tone3000::isTonePageUrl(rig.source))
            identity.pageUrl = rig.source;
    return identity;
}

MainComponent::AmpIdentity MainComponent::currentAmpIdentity() const
{
    const auto* item = namLibrary.find(juce::Uuid(currentSound.namId));
    return item != nullptr ? ampIdentityFor(item->linkedFile) : AmpIdentity {};
}

std::vector<MainComponent::AmpIdentity> MainComponent::allAmpIdentities() const
{
    std::vector<AmpIdentity> amps;
    juce::StringArray keys;
    for (const auto& item : namLibrary.items())
    {
        if (item.isMissing())
            continue;
        auto amp = ampIdentityFor(item.linkedFile);
        if (amp.key.isNotEmpty() && ! keys.contains(amp.key))
        {
            keys.add(amp.key);
            amps.push_back(std::move(amp));
        }
    }
    return amps;
}

void MainComponent::startAmpImageLookup(bool evenIfSwitchedOff)
{
    if (! ampImagesAuto && ! evenIfSwitchedOff)
        return;
    // Without a known page only the search helps, and TONE3000 only lets signed-in users search.
    const auto canSearch = tone3000::clientId().isNotEmpty() && tone3000Session.signedIn();
    std::vector<AmpImageFetcher::Job> jobs;
    for (const auto& amp : allAmpIdentities())
        if (ampImages.find(amp.key) == nullptr && ! ampImagesUnreachable.contains(amp.key) && ! ampImageFetcher.isPending(amp.key)
            && (canSearch || tone3000::isTonePageUrl(amp.pageUrl)))
            jobs.push_back({ amp.key, amp.name, amp.pageUrl });
    if (jobs.empty())
        return;
    audioEngine.diagnosticLog().log(Logger::Level::info, "[AmpImages] looking up " + juce::String(static_cast<int>(jobs.size())) + " amps on TONE3000");
    ampImageFetcher.add(jobs);
    refreshAmpImage();
}

void MainComponent::retryAmpImages()
{
    const auto forgotten = ampImages.forgetNotFound();
    ampImagesUnreachable.clear();
    startAmpImageLookup(true);
    const auto pending = ampImageFetcher.pendingCount();
    status.setText(pending > 0 ? uiText("Amp-Bilder: ") + juce::String(pending) + uiText(" Amps werden bei TONE3000 gesucht …")
                               : forgotten > 0 ? uiText("Amp-Bilder: Für diese Amps ist keine TONE3000-Seite bekannt; die Suche braucht die Anmeldung.")
                                               : uiText("Amp-Bilder: Es fehlt kein Bild, das gesucht werden könnte."),
                   juce::dontSendNotification);
    refreshAmpImage();
}

void MainComponent::handleAmpImageResult(const AmpImageFetcher::Result& result)
{
    const auto* existing = ampImages.find(result.key);
    const auto keepOwn = existing != nullptr && existing->fromUser; // chosen by hand while the lookup ran
    switch (result.outcome)
    {
        case AmpImageFetcher::Outcome::found:
            if (! keepOwn)
            {
                AmpImageRecord record;
                record.title = result.tone.title;
                record.creator = result.tone.creator;
                record.pageUrl = result.tone.pageUrl;
                ampImages.setFound(result.key, result.jpeg, "jpg", std::move(record));
            }
            break;
        case AmpImageFetcher::Outcome::notFound:
            if (! keepOwn)
                ampImages.setNotFound(result.key);
            break;
        case AmpImageFetcher::Outcome::unreachable:
            ampImagesUnreachable.addIfNotAlreadyThere(result.key);
            break;
        case AmpImageFetcher::Outcome::needsAccount:
            break;
    }
    audioEngine.diagnosticLog().log(Logger::Level::info, "[AmpImages] " + result.key + ": "
        + (result.outcome == AmpImageFetcher::Outcome::found ? "found (" + result.tone.pageUrl + ")"
           : result.outcome == AmpImageFetcher::Outcome::notFound ? "not found"
           : result.outcome == AmpImageFetcher::Outcome::unreachable ? "TONE3000 not reachable" : "needs the TONE3000 sign-in"));
    if (ampImageFetcher.pendingCount() == 0)
        status.setText(uiText("Amp-Bilder: ") + ampImageSummary(), juce::dontSendNotification);
    refreshAmpImage();
}

void MainComponent::refreshAmpImage()
{
    const auto amp = currentAmpIdentity();
    const auto* record = ampImages.find(amp.key);
    const auto found = record != nullptr && record->state == AmpImageRecord::State::found;
    const auto canSignIn = tone3000::clientId().isNotEmpty();
    const auto searchable = tone3000::isTonePageUrl(amp.pageUrl) || (canSignIn && tone3000Session.signedIn());
    const juce::String lookup = found ? "found " + record->file + juce::String(record->checked)
                              : ampImageFetcher.isPending(amp.key) ? "pending"
                              : record != nullptr ? "notFound"
                              : ampImagesUnreachable.contains(amp.key) ? "offline"
                              : ! searchable ? (canSignIn ? "signIn" : "unknown")
                              : ampImagesAuto ? "waiting" : "off";
    const auto state = amp.key + "\n" + amp.name + "\n" + lookup;
    if (state == shownAmpImageState)
        return;
    shownAmpImageState = state;

    nam::ui::AmpImagePanel::Content content;
    content.key = amp.key;
    content.ampName = amp.name;
    if (found)
    {
        content.image = juce::ImageFileFormat::loadFrom(ampImages.imageFile(amp.key));
        content.pageTitle = record->title;
        content.hasPage = record->pageUrl.startsWith("https://www.tone3000.com/");
        content.credit = record->fromUser ? uiText("Eigenes Bild")
                       : uiText("Bild: TONE3000") + (record->creator.isNotEmpty() ? uiText(" · ") + record->creator : juce::String());
    }
    if (! content.image.isValid())
    {
        const auto ownPicture = uiText("Rechtsklick: eigenes Bild wählen");
        if (amp.key.isEmpty()) content.message = uiText("Kein Amp geladen");
        else if (found) { content.message = uiText("Das Bild lässt sich nicht lesen"); content.hint = uiText("Rechtsklick: erneut suchen"); }
        else if (lookup == "pending") { content.message = uiText("Bild wird bei TONE3000 gesucht …"); content.busy = true; }
        else if (lookup == "notFound") { content.message = uiText("Kein Bild bei TONE3000 gefunden"); content.hint = ownPicture; }
        else if (lookup == "offline") { content.message = uiText("TONE3000 ist nicht erreichbar"); content.hint = uiText("Beim nächsten Start wird es erneut versucht."); }
        else if (lookup == "signIn") { content.message = uiText("Für dieses Modell hilft nur die TONE3000-Suche"); content.hint = uiText("Anmelden: Einstellungen › Ordner & Programme. Oder Rechtsklick: eigenes Bild wählen"); }
        else if (lookup == "unknown") { content.message = uiText("Für dieses Modell ist kein Bild hinterlegt"); content.hint = ownPicture; }
        else if (lookup == "off") { content.message = uiText("Automatisches Laden ist ausgeschaltet"); content.hint = uiText("Rechtsklick: jetzt bei TONE3000 suchen"); }
        else { content.message = uiText("Bild wird gleich geladen …"); content.busy = true; }
    }
    ampImagePanel.setContent(std::move(content));
}

void MainComponent::showAmpImageMenu()
{
    const auto amp = currentAmpIdentity();
    if (amp.key.isEmpty())
        return;
    const auto* record = ampImages.find(amp.key);
    const auto found = record != nullptr && record->state == AmpImageRecord::State::found;
    const auto page = found ? record->pageUrl : juce::String();
    juce::PopupMenu menu;
    menu.addItem(1, uiText("Seite bei TONE3000 öffnen"), page.startsWith("https://www.tone3000.com/"));
    menu.addItem(2, uiText("Eigenes Bild wählen …"));
    menu.addItem(3, uiText("Bei TONE3000 erneut suchen"), ! ampImageFetcher.isPending(amp.key));
    menu.addItem(4, uiText("Bild entfernen"), found);
    menu.addSeparator();
    menu.addItem(5, uiText(ampImageShown ? "Bild einklappen" : "Bild aufklappen"));
    menu.addItem(6, uiText("Einstellungen für Amp-Bilder …"));
    menu.showMenuAsync(juce::PopupMenu::Options(), [self = juce::Component::SafePointer<MainComponent>(this), amp, page](int choice)
    {
        if (self == nullptr)
            return;
        switch (choice)
        {
            case 1: juce::URL(page).launchInDefaultBrowser(); break;
            case 2: self->chooseAmpImage(); break;
            case 3:
            {
                const auto canSearch = tone3000::clientId().isNotEmpty() && self->tone3000Session.signedIn();
                if (! canSearch && ! tone3000::isTonePageUrl(amp.pageUrl))
                {
                    self->status.setText(uiText("Für dieses Modell ist keine TONE3000-Seite bekannt; die Suche braucht die Anmeldung (Einstellungen)."), juce::dontSendNotification);
                    break;
                }
                self->ampImages.remove(amp.key);
                self->ampImagesUnreachable.removeString(amp.key);
                self->ampImageFetcher.add({ { amp.key, amp.name, amp.pageUrl } });
                break;
            }
            case 4: self->ampImages.setNotFound(amp.key); break; // remembered, so the next start does not bring it back
            case 5: self->setAmpImageShown(! self->ampImageShown); break;
            case 6: self->showSettings(1); break;
            default: break;
        }
        self->refreshAmpImage();
    });
}

void MainComponent::chooseAmpImage()
{
    const auto amp = currentAmpIdentity();
    if (amp.key.isEmpty())
        return;
    ampImageChooser = std::make_shared<juce::FileChooser>(uiText("Bild für ") + amp.name, juce::File::getSpecialLocation(juce::File::userPicturesDirectory),
                                                          "*.jpg;*.jpeg;*.png;*.gif");
    ampImageChooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [self = juce::Component::SafePointer<MainComponent>(this), amp](const juce::FileChooser& chooser)
        {
            if (self == nullptr)
                return;
            const auto file = chooser.getResult();
            self->ampImageChooser.reset();
            if (! file.existsAsFile())
                return;
            juce::MemoryBlock data;
            const auto prepared = file.getSize() < 64 * 1024 * 1024 && file.loadFileAsData(data) ? AmpImageFetcher::prepareImage(data) : std::nullopt;
            if (! prepared)
            {
                self->status.setText(uiText("Das ist kein lesbares Bild (JPEG, PNG oder GIF): ") + file.getFileName(), juce::dontSendNotification);
                return;
            }
            AmpImageRecord record;
            record.fromUser = true;
            record.title = file.getFileNameWithoutExtension();
            self->ampImages.setFound(amp.key, *prepared, "jpg", std::move(record));
            self->refreshAmpImage();
            if (! self->ampImageShown)
                self->setAmpImageShown(true);
        });
}

juce::String MainComponent::ampImageSummary() const
{
    int total = 0, found = 0, notFound = 0, loading = 0, open = 0;
    for (const auto& amp : allAmpIdentities())
    {
        ++total;
        if (const auto* record = ampImages.find(amp.key))
            ++(record->state == AmpImageRecord::State::found ? found : notFound);
        else if (ampImageFetcher.isPending(amp.key))
            ++loading;
        else
            ++open;
    }
    const auto separator = uiText(" · ");
    auto text = juce::String(found) + " von " + juce::String(total) + " Amps haben ein Bild";
    if (loading > 0) text += separator + juce::String(loading) + " werden gesucht";
    if (notFound > 0) text += separator + juce::String(notFound) + " nicht gefunden";
    if (open > 0) text += separator + juce::String(open) + uiText(" ohne bekannte TONE3000-Seite");
    return text;
}

juce::File MainComponent::tone3000SessionFile()
{
    return audioEngine.appSettings().settingsFile().getSiblingFile("tone3000-session.json");
}

void MainComponent::setTone3000Session(const tone3000::Session& session)
{
    tone3000Session = session;
    if (session.signedIn())
        tone3000SessionFile().replaceWithText(juce::JSON::toString(session.toJson()));
    else
        tone3000SessionFile().deleteFile();
    ampImageFetcher.setAccount(tone3000::clientId(), tone3000Session);
    shownAmpImageState.clear();
    refreshAmpImage();
}

void MainComponent::connectTone3000()
{
    const auto client = tone3000::clientId();
    if (client.isEmpty())
        return;
    status.setText(uiText("TONE3000: Anmeldung wird vorbereitet …"), juce::dontSendNotification);
    tone3000SignIn.start(client);
}

void MainComponent::tone3000SignInChanged()
{
    switch (tone3000SignIn.state())
    {
        case Tone3000SignIn::State::waitingForUser:
        {
            const auto code = tone3000SignIn.code();
            juce::URL(code.verificationUriComplete).launchInDefaultBrowser();
            tone3000Prompt = std::make_unique<juce::AlertWindow>(uiText("Mit TONE3000 verbinden"),
                uiText("Im Browser öffnet sich ") + code.verificationUri + uiText(". Melde dich dort an und bestätige diesen Code:\n\n")
                    + code.userCode + uiText("\n\nJamFoundry wartet, bis du bestätigt hast, und sucht dann die fehlenden Amp-Bilder."),
                juce::MessageBoxIconType::InfoIcon, this);
            tone3000Prompt->addButton("Abbrechen", 0, juce::KeyPress(juce::KeyPress::escapeKey));
            tone3000Prompt->enterModalState(true, juce::ModalCallbackFunction::create([self = juce::Component::SafePointer<MainComponent>(this)](int)
            {
                // Closed by the user: the sign-in is over. (Closed by the app: the state has moved on already.)
                if (self != nullptr && self->tone3000SignIn.state() == Tone3000SignIn::State::waitingForUser)
                {
                    self->tone3000SignIn.cancel();
                    self->status.setText(uiText("TONE3000: Anmeldung abgebrochen."), juce::dontSendNotification);
                }
            }), false);
            break;
        }
        case Tone3000SignIn::State::signedIn:
            tone3000Prompt.reset();
            setTone3000Session(tone3000SignIn.session());
            status.setText(uiText("Mit TONE3000 verbunden. Fehlende Amp-Bilder werden gesucht …"), juce::dontSendNotification);
            // What was not found without the search gets its second chance now.
            ampImages.forgetNotFound();
            ampImagesUnreachable.clear();
            startAmpImageLookup(true);
            break;
        case Tone3000SignIn::State::failed:
        {
            tone3000Prompt.reset();
            const auto error = tone3000SignIn.error();
            status.setText(uiText("TONE3000: ") + (error == "denied" ? uiText("Die Anmeldung wurde abgelehnt.")
                                                   : error == "expired" ? uiText("Der Code ist abgelaufen. Bitte noch einmal verbinden.")
                                                                        : uiText("Anmeldung fehlgeschlagen: ") + error),
                           juce::dontSendNotification);
            break;
        }
        case Tone3000SignIn::State::idle:
        case Tone3000SignIn::State::starting:
            break;
    }
}

//==============================================================================
// Setup assistant.

bool MainComponent::needsSetup()
{
    auto& settings = audioEngine.appSettings();
    const auto uiState = settings.loadUiState();
    if (static_cast<bool>(uiState.getProperty("setupPending", false)))
        return true;
    // An installation from before the assistant has its device saved: nothing to ask.
    return ! uiState.hasProperty("setupDone") && settings.loadAudioDeviceState() == nullptr;
}

void MainComponent::startSetup(bool firstRun)
{
    if (setupWizard != nullptr || intro != nullptr)
        return;
    auto& settings = audioEngine.appSettings();
    if (firstRun)
    {
        // Closing the app half-way brings the assistant back on the next start.
        auto uiState = settings.loadUiState();
        if (! uiState.isValid())
            uiState = juce::ValueTree("uiState");
        uiState.setProperty("setupPending", true, nullptr);
        settings.saveUiState(uiState);
        unfoldAmpImageAfterIntro = true;
        // Measured and first played with a clean Fender: the Twin Reverb with its cabinet.
        setView(View::rig);
        if (const auto index = curatedAmpIds.indexOf("fender-twin-reverb"); index >= 0)
        {
            if (ampSelector.getSelectedId() == index + 1)
                ampSelector.setSelectedId(0, juce::dontSendNotification);
            ampSelector.setSelectedId(index + 1, juce::sendNotificationSync);
        }
    }
    juce::String amp;
    if (const auto* model = curatedAmpLibrary.find(currentSound.ampId, currentSound.configurationId))
        amp = model->manufacturer + " " + model->ampName;
    if (amp.trim().isEmpty())
        amp = ampSelector.getText().isNotEmpty() ? ampSelector.getText() : uiText("dein aktuelles Rig");

    audioEngine.diagnosticLog().log(Logger::Level::info, juce::String("[Setup] assistant opened") + (firstRun ? " (first run)" : ""));
    setupWizard = std::make_unique<nam::ui::SetupWizard>(audioEngine, amp.trim());
    setupWizard->onFinished = [this](bool completed) { finishSetup(completed); };
    addAndMakeVisible(*setupWizard);
    setupWizard->setBounds(getLocalBounds());
    setupWizard->toFront(true);
    setupWizard->grabKeyboardFocus();
}

void MainComponent::finishSetup(bool completed)
{
    auto& settings = audioEngine.appSettings();
    auto uiState = settings.loadUiState();
    if (! uiState.isValid())
        uiState = juce::ValueTree("uiState");
    uiState.setProperty("setupDone", true, nullptr);
    uiState.removeProperty("setupPending", nullptr);
    settings.saveUiState(uiState);
    // The rig the assistant set up, and the picture that opens after the animation, are what the
    // next start shows, even if this one never closes cleanly.
    saveRigState();
    audioEngine.diagnosticLog().log(Logger::Level::info, juce::String("[Setup] assistant ") + (completed ? "completed" : "skipped")
                                    + "; " + audioSummary());
    // Not from inside the assistant's own button callback: it is about to go.
    juce::MessageManager::callAsync([safe = juce::Component::SafePointer<MainComponent>(this)]
    {
        if (safe == nullptr || safe->setupWizard == nullptr)
            return;
        const auto assistant = safe->setupWizard->createComponentSnapshot(safe->setupWizard->getLocalBounds(), true, 1.0f);
        const auto card = safe->setupWizard->cardBounds();
        safe->setupWizard.reset();
        safe->playIntro(assistant, card);
    });
}

void MainComponent::saveRigState()
{
    auto& settings = audioEngine.appSettings();
    auto uiState = settings.loadUiState();
    if (! uiState.isValid())
        uiState = juce::ValueTree("uiState");
    uiState.setProperty("ampImageShown", ampImageShown || unfoldAmpImageAfterIntro, nullptr);
    uiState.removeChild(uiState.getChildWithName("lastRigSound"), nullptr);
    juce::ValueTree lastRig("lastRigSound");
    lastRig.addChild(captureSoundState().toValueTree(), -1, nullptr);
    uiState.addChild(lastRig, -1, nullptr);
    settings.saveUiState(uiState);
    settings.flush();
}

void MainComponent::playStartIntro()
{
    if (setupWizard == nullptr && intro == nullptr)
        playIntro({}, {}, nam::ui::IntroAnimation::Style::quick);
}

void MainComponent::playIntro(const juce::Image& assistant, juce::Rectangle<int> assistantCard, nam::ui::IntroAnimation::Style style)
{
    // The app as it will look, up to date and without the logo that is about to fly in.
    brandHidden = true;
    timerCallback();
    resized();
    nam::ui::IntroAnimation::Scene scene;
    scene.assistant = assistant;
    scene.assistantCard = assistantCard;
    const auto* display = juce::Desktop::getInstance().getDisplays().getDisplayForRect(getScreenBounds());
    scene.appScale = display != nullptr ? juce::jlimit(1.0f, 3.0f, static_cast<float>(display->scale)) : 1.0f;
    scene.app = createComponentSnapshot(getLocalBounds(), true, scene.appScale);
    scene.topBar = topBar;
    scene.statusBar = statusBar;
    scene.brandArea = brandArea;
    // Only the assistant's card has something to pour into the panels.
    if (view == View::rig && style == nam::ui::IntroAnimation::Style::full)
        for (const auto& panel : { soundBar, chainCard, ampCard, effectParameters.getBounds(), sourceCard })
            if (! panel.isEmpty())
                scene.panels.push_back((panel.toFloat() * rigScale).toNearestInt());

    intro = std::make_unique<nam::ui::IntroAnimation>(std::move(scene), style);
    // Not inline: the lambda goes with the intro it belongs to, so it must not touch anything after that.
    intro->onFinished = [this] { introFinished(); };
    addAndMakeVisible(*intro);
    intro->setBounds(getLocalBounds());
    intro->toFront(true);
    intro->grabKeyboardFocus();
}

void MainComponent::introFinished()
{
    intro.reset();
    brandHidden = false;
    repaint();
    grabKeyboardFocus();
    // After the first-run assistant the amp's picture unfolds; from then on it stays as the player leaves it.
    if (std::exchange(unfoldAmpImageAfterIntro, false))
    {
        setView(View::rig);
        setAmpImageShown(true);
    }
}

void MainComponent::exportSetupPreviews(const juce::File& folder, std::function<void()> done)
{
    folder.createDirectory();
    juce::Component::SafePointer<MainComponent> self(this);
    const auto shot = [self, folder](const juce::String& name)
    {
        if (self == nullptr)
            return;
        const auto file = folder.getChildFile(name + ".png");
        file.deleteFile();
        juce::FileOutputStream stream(file);
        juce::PNGImageFormat().writeImageToStream(self->createComponentSnapshot(self->getLocalBounds(), true, 1.0f), stream);
    };
    // One step of the script after the other, each once the assistant is idle again.
    struct Script
    {
        std::vector<std::function<void()>> steps;
        size_t next = 0;
    };
    auto script = std::make_shared<Script>();
    const auto wizard = [self]() -> nam::ui::SetupWizard* { return self != nullptr ? self->setupWizard.get() : nullptr; };
    auto& simulation = setup::simulation::controls();
    simulation.cableLoop.store(false);
    simulation.guitarPeak.store(0.0f);
    simulation.howl.store(0.0f);

    script->steps = {
        [=] { shot("setup-1-interface"); if (auto* w = wizard()) w->pressPrimary(); },
        [=] { shot("setup-2-result"); if (auto* w = wizard()) w->pressPrimary(); },
        [=, &simulation] { shot("setup-3-cable"); simulation.cableLoop.store(true); if (auto* w = wizard()) w->pressPrimary(); },
        [=, &simulation] { shot("setup-3-measured"); simulation.howl.store(0.03f); if (auto* w = wizard()) w->pressSecondary(); },
        [=, &simulation] { shot("setup-3-disturbed"); simulation.howl.store(0.0f); if (auto* w = wizard()) w->pressSecondary(); },
        [=] { if (auto* w = wizard()) w->pressPrimary(); },
        [=, &simulation] { shot("setup-3-cable-still-in"); simulation.cableLoop.store(false); simulation.guitarPeak.store(0.22f); if (auto* w = wizard()) w->pressPrimary(); },
        [=] { shot("setup-4-level"); if (auto* w = wizard()) w->pressPrimary(); },
        [=] { shot("setup-5-done"); },
    };
    const auto run = std::make_shared<std::function<void()>>();
    *run = [self, script, run, done, wizard, folder, shot]
    {
        if (self == nullptr)
            return;
        if (auto* w = wizard(); w != nullptr && w->isBusy())
        {
            // A picture from the middle of the driver search.
            if (w->currentStep() == nam::ui::SetupWizard::Step::latency && ! folder.getChildFile("setup-2-measuring.png").existsAsFile())
                juce::Timer::callAfterDelay(2600, [shot] { shot("setup-2-measuring"); });
            juce::Timer::callAfterDelay(300, [run] { (*run)(); });
            return;
        }
        if (script->next < script->steps.size())
        {
            const auto last = script->next + 1 == script->steps.size();
            script->steps[script->next++]();
            if (! last)
            {
                juce::Timer::callAfterDelay(1700, [run] { (*run)(); });
                return;
            }
        }
        if (done)
            done();
    };
    startSetup(true);
    juce::Timer::callAfterDelay(1500, [run] { (*run)(); });
}

void MainComponent::exportIntroPreviews(const juce::File& folder, std::function<void()> done)
{
    folder.createDirectory();
    juce::Component::SafePointer<MainComponent> self(this);
    const auto shot = [self, folder](const juce::String& name)
    {
        if (self == nullptr)
            return;
        const auto file = folder.getChildFile(name + ".png");
        file.deleteFile();
        juce::FileOutputStream stream(file);
        juce::PNGImageFormat().writeImageToStream(self->createComponentSnapshot(self->getLocalBounds(), true, 1.0f), stream);
    };
    // The way a user gets there fastest: the assistant of a first start, skipped at once.
    startSetup(true);
    if (setupWizard == nullptr)
    {
        if (done)
            done();
        return;
    }
    shot("intro-00-assistant");
    setupWizard->pressSkip();

    const auto wait = std::make_shared<std::function<void()>>();
    auto framesTaken = std::make_shared<bool>(false);
    *wait = [self, wait, framesTaken, shot, done]
    {
        if (self == nullptr)
            return;
        if (! *framesTaken)
        {
            if (self->intro == nullptr)
            {
                juce::Timer::callAfterDelay(100, [wait] { (*wait)(); });
                return;
            }
            // The closing animation, frozen at its key moments, then let run to its end.
            int index = 0;
            for (const auto time : { 0.15, 0.5, 0.8, 1.1, 1.4, 1.6, 1.66, 1.8, 2.0, 2.3, 2.7, 3.0, 3.2, 3.42, 3.6 })
            {
                self->intro->showTime(time);
                shot("intro-" + juce::String(++index).paddedLeft('0', 2) + "-" + juce::String(juce::roundToInt(time * 1000.0)) + "ms");
            }
            *framesTaken = true;
            self->intro->playFrom(3.6);
        }
        // After onFinished: the app as the user sees it once the animation is over.
        if (self->intro != nullptr)
        {
            juce::Timer::callAfterDelay(100, [wait] { (*wait)(); });
            return;
        }
        juce::Timer::callAfterDelay(600, [self, shot, done]
        {
            if (self == nullptr)
                return;
            shot("intro-end");
            if (done)
                done();
        });
    };
    juce::Timer::callAfterDelay(300, [wait] { (*wait)(); });
}
