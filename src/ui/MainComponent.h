#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "audio/AudioEngine.h"
#include "ui/components/AmberTheme.h"
#include "ui/components/Icons.h"
#include "ui/components/HeaderControls.h"
#include "ui/components/AudioMeter.h"
#include "ui/components/RotaryParameterControl.h"
#include "ui/diagnostics/DiagnosticsPanel.h"
#include "library/NamLibrary.h"
#include "library/IRLibrary.h"
#include "presets/PresetManager.h"
#include "ui/presets/PresetManagementComponent.h"
#include "ui/effects/EffectParameterPanel.h"
#include "ui/library/LibraryBrowser.h"
#include "library/CuratedAmpLibrary.h"
#include "library/RigLibrary.h"
#include "library/ModelFolder.h"
#include "ui/plugins/NamPedalPanel.h"
#include "ui/plugins/PluginManagerComponent.h"
#include "audio/plugins/PluginCatalog.h"
#include "audio/plugins/WindowsPluginBridge.h"
#include "ui/arrangement/ArrangementView.h"
#include "ui/arrangement/TrackFxComponent.h"
#include "ui/effects/PitchShiftComponent.h"
#include "ui/arrangement/DrumMachineComponent.h"
#include "audio/plugins/PluginInstrument.h"
#include "audio/plugins/Vst3Slot.h"
#include "daw/ArrangementController.h"
#include "daw/Synth.h"
#include "ui/shortcuts/Shortcuts.h"
#include "ui/rig/SignalChainStrip.h"
#include "ui/rig/AmpImagePanel.h"
#include "library/AmpImageStore.h"
#include "library/AmpImageFetcher.h"
#include "ui/onboarding/SetupWizard.h"
#include "ui/onboarding/IntroAnimation.h"
#include "update/Updater.h"

class MainComponent final : public juce::Component, public juce::FileDragAndDropTarget, public juce::ApplicationCommandTarget,
                            private juce::Timer, private juce::ChangeListener
{
public:
    MainComponent();
    ~MainComponent() override;

    AppSettings& appSettings() noexcept { return audioEngine.appSettings(); }

    void paint(juce::Graphics&) override;
    void resized() override;
    /** Writes snapshots of every view and window into the folder, then calls done. */
    void exportDesignPreviews(const juce::File&, std::function<void()> done);
    /** --device-test: see AudioEngine::runDeviceSwitchTest. */
    void runDeviceSwitchTest(std::function<void(int failures)> done) { audioEngine.runDeviceSwitchTest(std::move(done)); }
    bool isInterestedInFileDrag(const juce::StringArray&) override;
    void filesDropped(const juce::StringArray&, int, int) override;
    /** Opens a .tonproj (e.g. passed on the command line) in the arrangement view. */
    void openProject(const juce::File&);
    /** True on the very first start, and after an assistant that was not finished. */
    [[nodiscard]] bool needsSetup();
    /** Opens the setup assistant over the window. The first run loads the clean Fender amp to measure and play with. */
    void startSetup(bool firstRun);
    /** An ordinary start: the logo is forged in two seconds and flies to its place. */
    void playStartIntro();
    /** --setup-preview: runs the assistant on simulated devices and writes a picture of every step
        into the folder, then calls done. The closing animation is --intro-preview's. */
    void exportSetupPreviews(const juce::File&, std::function<void()> done);
    /** --intro-preview: opens the assistant as on a first start, presses "Einrichtung überspringen",
        writes the closing animation at its key moments, lets it end and writes the app as it is
        then (intro-end.png), then calls done. */
    void exportIntroPreviews(const juce::File&, std::function<void()> done);

    // juce::ApplicationCommandTarget: every keyboard shortcut is a command (see ui/shortcuts).
    juce::ApplicationCommandTarget* getNextCommandTarget() override { return nullptr; }
    void getAllCommands(juce::Array<juce::CommandID>&) override;
    void getCommandInfo(juce::CommandID, juce::ApplicationCommandInfo&) override;
    bool perform(const InvocationInfo&) override;

private:
    void configureMainControls();
    void configureCuratedSelectors();
    void applyCuratedModel(const CuratedAmpModel& model);
    void configureRigs();
    void loadRig(int index);
    void stashSoundForAB();
    void refreshBlockEditor();
    juce::File defaultAssetsDirectory() const;
    juce::File drumKitsDirectory() const;
    juce::File guitarBanksDirectory() const;
    void registerBundledDefaults();
    void timerCallback() override;
    void changeListenerCallback(juce::ChangeBroadcaster*) override;
    void setUpCommands();
    void saveKeyMappings(juce::ValueTree& uiState);
    void showShortcuts();
    /** Mouse as wah pedal: the vertical position on the screen moves the pedal. */
    void followMouseWithWah();
    void toggleMouseWah();
    [[nodiscard]] SoundState captureSoundState(bool includePlugins = true);
    /** Program, device, rig and project as text, for a problem report. */
    [[nodiscard]] juce::String problemReportState();
    void applySoundState(const SoundState& state);
    void configurePresetBrowser();
    void persistPresetState();
    void setLoadedPreset(const juce::Uuid& id);
    void switchAB(bool useA);
    void showAudioSettings();
    void finishSetup(bool completed);
    /** Writes the live rig and whether the amp picture is open, so the next start shows them as they are. */
    void saveRigState();
    /** The closing animation is over: the app takes over again. */
    void introFinished();
    /** The assistant turns into the app while the logo is forged. */
    void playIntro(const juce::Image& assistant, juce::Rectangle<int> assistantCard,
                   nam::ui::IntroAnimation::Style = nam::ui::IntroAnimation::Style::full);
    void showSettings(int page);
    void adoptLinkedModels();
    void chooseFfmpeg();
    void ensurePluginManager();
    juce::String audioSummary() const;
    void updateAudioChip();
    /** Lays out the live rig below the top bar: sound bar, signal chain, amp, source, effects.
        The area is in the rig's own (unscaled) coordinates, see rigScale. */
    void layoutRig(juce::Rectangle<int> area);

    // The amp's picture (from TONE3000, or chosen by hand), folded out of the amp card.
    struct AmpIdentity { juce::String key, name, pageUrl; };
    /** Positions of everything on the amp card, with the picture folded or open. */
    struct AmpCardLayout
    {
        juce::Rectangle<float> picture, caption, amp, arrow, configuration, cabinet, inputMeter, outputMeter;
        std::array<juce::Rectangle<float>, 5> knobs; // INPUT, BASS, MID, TREBLE, OUTPUT
        std::vector<juce::Line<float>> dividers;
        bool stacked = false;                        // the knobs sit in two rows
    };
    [[nodiscard]] static AmpCardLayout ampCardLayout(juce::Rectangle<int> card, bool pictureOpen);
    /** Places the amp card's controls between the folded and the open layout (ampImageReveal). */
    void layoutAmpCard();
    void setAmpImageShown(bool shown, bool animate = true);
    void animateAmpImage();
    [[nodiscard]] AmpIdentity ampIdentityFor(const juce::File& namFile) const;
    [[nodiscard]] AmpIdentity currentAmpIdentity() const;
    [[nodiscard]] std::vector<AmpIdentity> allAmpIdentities() const;
    /** Queues a lookup for every amp that has neither a picture nor a "not found". */
    void startAmpImageLookup(bool evenIfSwitchedOff = false);
    void retryAmpImages();
    void handleAmpImageResult(const AmpImageFetcher::Result&);
    /** Shows the current amp's picture, or why there is none. */
    void refreshAmpImage();
    void showAmpImageMenu();
    void chooseAmpImage();
    [[nodiscard]] juce::String ampImageSummary() const;
    [[nodiscard]] juce::File tone3000SessionFile();
    void setTone3000Session(const tone3000::Session&);
    void connectTone3000();
    void tone3000SignInChanged();
    void configureArrangement();
    /** Main views, chosen with the tabs in the header. */
    enum class View { rig, arrangement, library };
    void setView(View);
    void setArrangementVisible(bool visible) { setView(visible ? View::arrangement : View::rig); }
    void applyGraphicEq(bool bypassed, const std::array<float, 10>& bands);
    void showPedal();
    /** Applies an edited signal chain to the live rig. */
    void applyLayout(const chain::Layout&);
    [[nodiscard]] nam::ui::SignalChainStrip::Block describeBlock(const chain::Node&);
    void openPluginEditor(const juce::String& blockId);
    /** Closes plugin windows of blocks that are gone (or all). */
    void closePluginEditors(bool all);
    // The signal chain strip: blocks in processing order, LED = on/off, click = editor.
    void updateChainStrip();
    void toggleChainBlock(const juce::String& id);
    void openChainBlock(const juce::String& id, bool openWindows = true);
    [[nodiscard]] ModelFolder modelFolder() const { return ModelFolder(modelFolderRoot); }
    void importModels(const juce::Array<juce::File>& selection, bool nam, bool loadIntoRig = true);
    void importModelFiles(bool nam, std::function<void()> done = {});
    void fillModelSelectors();
    void refreshModelSelectors();
    void showAmpSelection(const SoundState&);
    void showLibrarySelection(const SoundState&);
    void chooseModelFolder();
    void syncModelFolder();
    /** Scans plugin files (each in a child process) into the catalog; no files: everything. */
    void scanPlugins(const juce::StringArray& files, std::function<void()> done);
    void savePluginCatalog();
    void showPluginManager();
    void openInstrumentEditor(const juce::Uuid& trackId);
    /** Instrument of a drum or MIDI track: a VST3 instrument, or null for the built-in one. */
    juce::Result setInstrumentSource(const juce::Uuid& trackId, const juce::PluginDescription* description);
    /** The instrument menu of a MIDI track (synth presets, VST3 instruments, plugin window). */
    juce::ValueTree spaceReverbSettings();
    /** The amp and cabinet of a rock accompaniment guitar (0 left, 1 right); invalid if the bundled models are gone. */
    juce::ValueTree rockGuitarSettings(int side);
    void showInstrumentMenu(const juce::Uuid& trackId, juce::Component& target);
    void openOrganEditor(const juce::Uuid& trackId);
    [[nodiscard]] nam::ui::TrackFxComponent::Sources trackFxSources();
    void applyTrackSound(RigChain& chain, const SoundState& sound);
    [[nodiscard]] std::vector<juce::Component*> rigComponents();

    AudioEngine audioEngine;
    daw::ArrangementController arrangementController { audioEngine.arrangement(), audioEngine.deviceManager(),
                                                       [this] { return audioEngine.rigLatencySamples(); } };
    nam::ui::ArrangementView arrangementView { arrangementController };
    juce::File modelFolderRoot;
    std::shared_ptr<juce::FileChooser> modelChooser;
    PluginCatalog pluginCatalog;
    std::unique_ptr<nam::ui::PluginManagerComponent> pluginManager;
    std::map<juce::String, std::unique_ptr<juce::DocumentWindow>> pluginEditors; // by chain block
    juce::ThreadPool pluginScanPool { juce::ThreadPoolOptions {}.withThreadName("Plugin scan").withNumberOfThreads(1) };
    bool scanningPlugins = false;
    std::map<juce::Uuid, std::unique_ptr<juce::DocumentWindow>> instrumentEditors;
    bool arrangementVisible = false;
    View view = View::rig;
    nam::ui::SignalChainStrip chainStrip;
    juce::Viewport chainViewport;
    nam::ui::SegmentedTabs tabs;
    NamPedalPanel pedalPanel { audioEngine };
    std::unique_ptr<juce::DocumentWindow> pedalWindow;
    juce::ApplicationCommandManager commandManager;
    juce::TimedCallback wahMouseTimer { [this] { followMouseWithWah(); } };
    float lastMouseWah = -1.0f;
    std::unique_ptr<juce::DocumentWindow> shortcutWindow; // after commandManager: it edits its key mappings
    NamLibrary namLibrary;
    IRLibrary irLibrary;
    PresetManager presetManager;
    nam::ui::PresetManagementComponent presetBrowser;
    nam::ui::EffectParameterPanel effectParameters;
    nam::ui::LibraryBrowser namBrowser { namLibrary, "NAM-BIBLIOTHEK" };
    nam::ui::LibraryBrowser irBrowser { irLibrary, "IR-BIBLIOTHEK" };
    // One row of actions for both library lists; it acts on the list last clicked.
    juce::TextButton libraryImport, libraryRename { "Umbenennen" }, libraryTags { "Tags" }, libraryRelink, libraryDelete { "Entfernen" };
    nam::ui::LibraryBrowser* activeLibrary = &namBrowser;
    juce::Rectangle<int> libraryActionRow;
    void updateLibraryActions();
    CuratedAmpLibrary curatedAmpLibrary;
    RigLibrary rigLibrary;
    juce::Uuid loadedPreset;
    SoundState currentSound;
    ABState abState;
    bool abInitialised = false;
    juce::Label status;
    juce::Label latency;
    /** Audio device summary in the top bar; a click opens the settings. */
    nam::ui::StatusChip audioChip;
    nam::ui::IconButton settingsButton { nam::ui::Icon::gear };
    nam::ui::IconButton shortcutsButton { nam::ui::Icon::keyboard };
    juce::ComboBox ampSelector;
    juce::ComboBox irSelector; // the cabinet IR, beside amp and configuration
    juce::Array<juce::Uuid> userModelIds, irSelectorIds;
    static constexpr int firstUserModelId = 5000, importEntryId = 9001;
    juce::ComboBox configurationSelector;
    juce::Label liveHint;
    // Editors of the chain blocks that are not effect cards; the panel on the right shows one at a time.
    nam::ui::PitchShiftComponent pitchEditor;
    nam::ui::GraphicEqComponent graphicEqEditor;
    juce::String editedBlock { "drive" };
    juce::ToggleButton namEnabled { "NAM" };
    juce::ToggleButton irEnabled { "IR" };
    juce::TextButton diagnosticsToggle { "Diagnose" };
    juce::ToggleButton wahEnabled { "Auto-Wah" };
    juce::ToggleButton chorusEnabled { "Chorus" };
    juce::ToggleButton delayEnabled { "Delay" };
    juce::ToggleButton reverbEnabled { "Reverb" };
    nam::ui::RotaryParameterControl inputGain { "INPUT" };
    nam::ui::RotaryParameterControl bass { "BASS" };
    nam::ui::RotaryParameterControl mid { "MID" };
    nam::ui::RotaryParameterControl treble { "TREBLE" };
    nam::ui::RotaryParameterControl outputGain { "OUTPUT" };
    nam::ui::AudioMeter inputMeter { &audioEngine.inputPeakSource() };
    nam::ui::AudioMeter outputMeter { &audioEngine.outputPeakSource() };
    /** Live mode: what arrives from the guitar and what leaves the rig. */
    nam::ui::LevelHistory levelHistory { &audioEngine.inputPeakSource(), &audioEngine.outputPeakSource() };
    // Before the panel that shows its buttons.
    nam::ui::ProblemReporter problemReporter { audioEngine,
        { [this] { return problemReportState(); },
          [this]
          {
              juce::StringArray names;
              for (const auto& track : arrangementController.state().tracks)
                  names.add(track.name);
              return names;
          } },
        this };
    nam::ui::ProblemCaptureOverlay captureOverlay { problemReporter };
    nam::ui::DiagnosticsPanel diagnosticsPanel {
        [this] { return audioEngine.performanceSnapshot(); },
        [this] { return audioEngine.recentLogEntries(); }
    };
    // Before the settings window, whose update page listens to it.
    std::unique_ptr<update::Updater> updater;
    std::unique_ptr<juce::DocumentWindow> settingsWindow;
    std::shared_ptr<juce::FileChooser> namChooser;
    std::shared_ptr<juce::FileChooser> irChooser;
    nam::ui::StudioLookAndFeel lookAndFeel;
    // Painted surfaces of the current layout (empty while their view is hidden).
    juce::Rectangle<int> topBar, statusBar, soundBar, chainCard, ampCard, sourceCard;
    juce::Rectangle<int> brandArea, selectorArrow, ampCaption;
    /** On large windows the whole rig is drawn enlarged instead of leaving empty margins. */
    float rigScale = 1.0f;
    struct AmpDivider { juce::Line<float> line; float alpha; };
    std::vector<AmpDivider> ampDividers; // between INPUT | tone | OUTPUT, or between the two rows of knobs
    float ampCaptionAlpha = 1.0f;        // the caption fades while the picture unfolds past it
    AmpImageStore ampImages { audioEngine.appSettings().settingsFile().getSiblingFile("amp-images") };
    AmpImageFetcher ampImageFetcher;
    Tone3000SignIn tone3000SignIn;
    tone3000::Session tone3000Session;
    std::unique_ptr<juce::AlertWindow> tone3000Prompt;
    nam::ui::AmpImagePanel ampImagePanel;
    juce::String shownAmpImageState;     // what the panel currently shows: amp key and lookup state
    juce::StringArray ampImagesUnreachable; // lookups that failed for lack of a connection in this session
    bool ampImagesAuto = true;           // look up missing pictures on start
    bool ampImageShown = false;          // unfolded
    bool unfoldAmpImageAfterIntro = false; // the first-run assistant opens the picture once its animation ends
    float ampImageReveal = 0.0f, ampImageVelocity = 0.0f;
    bool ampImageAnimating = false;
    double ampImageLastFrame = 0.0;
    std::shared_ptr<juce::FileChooser> ampImageChooser;
    juce::VBlankAttachment ampImageFrames { this, [this] { animateAmpImage(); } };
    juce::String chainHint;
    juce::TextButton chainHelp { "?" }; // the chain's gestures as a tooltip instead of a permanent line
    juce::StringArray curatedAmpIds;
    juce::StringArray curatedConfigurationIds;
    // On the desktop (no parent), so tooltips also work in the separate windows.
    juce::TooltipWindow tooltips { nullptr, 500 };
    // Overlays over the whole window; they go before the engine does.
    std::unique_ptr<nam::ui::SetupWizard> setupWizard;
    std::unique_ptr<nam::ui::IntroAnimation> intro;
    bool brandHidden = false; // while the intro's flying logo has not landed in the top bar

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MainComponent)
};
