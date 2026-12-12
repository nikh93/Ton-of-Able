#include <juce_gui_extra/juce_gui_extra.h>

#include "ui/MainComponent.h"
#include "audio/plugins/PluginInstrument.h"
#include "audio/setup/SimulatedDevices.h"
#include "../tests/PluginHostChecks.h"
#include "../tests/NamPedalChecks.h"
#include "../tests/RigChecks.h"
#include "../tests/RigAudioChecks.h"
#include "../tests/DrumInstrumentChecks.h"
#include "../tests/ChainRoutingChecks.h"

class JamFoundryApplication final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override { return "JamFoundry"; }
    const juce::String getApplicationVersion() override { return JAMFOUNDRY_VERSION; }
    bool moreThanOneInstanceAllowed() override { return true; }

    void initialise(const juce::String& commandLine) override
    {
        windowsbridge::prepareEnvironment();
        auto args = juce::StringArray::fromTokens(commandLine, true);
        for (auto& arg : args) arg=arg.unquoted();
        if (args.size()==3 && args[0]=="--rig-audio-test")
        {
            setApplicationReturnValue(runRigAudioChecks(juce::File(args[1]),juce::File(args[2])));
            quit(); return;
        }
        if (args.size()==3 && args[0]=="--rig-test")
        {
            setApplicationReturnValue(runRigChecks(juce::File(args[1]),juce::File(args[2])));
            quit(); return;
        }
        // Device-free integration checks for the independent pedal slot.
        if (args.size()==3 && args[0]=="--nam-pedal-test")
        {
            setApplicationReturnValue(runNamPedalChecks(juce::File(args[1]),juce::File(args[2])));
            quit(); return;
        }
        if (args.size()==3 && args[0]=="--vst3-test")
        {
            setApplicationReturnValue(runPluginHostChecks(juce::File(args[1]),juce::File(args[2])));
            quit(); return;
        }
        if (args.size()==4 && args[0]=="--chain-routing-test")
        {
            setApplicationReturnValue(runChainRoutingChecks(juce::File(args[1]),juce::File(args[2]),juce::File(args[3])));
            quit(); return;
        }
        if (args.size()==3 && args[0]=="--drum-instrument-test")
        {
            setApplicationReturnValue(runDrumInstrumentChecks(juce::File(args[1]),juce::File(args[2])));
            quit(); return;
        }
        if (args.size()==3 && args[0]=="--scan-vst3-all")
        {
            juce::XmlElement report("plugins");
            for (const auto& description : Vst3Slot::scanFile(juce::File(args[1])))
                report.addChildElement(description.createXml().release());
            report.writeTo(juce::File(args[2]));
            quit(); return;
        }
        // The setup assistant on simulated devices: to try it (--setup-demo), for pictures of its steps
        // (--setup-preview=folder) or of the closing animation after "Einrichtung überspringen" (--intro-preview=folder).
        const auto setupPreview = commandLine.startsWith("--setup-preview=");
        const auto introPreview = commandLine.startsWith("--intro-preview=");
        const auto setupDemo = args.size() == 1 && args[0] == "--setup-demo";
        if (setupPreview || introPreview || setupDemo)
            setup::simulation::enable();
        mainWindow = std::make_unique<MainWindow>(getApplicationName());
        if (args.size() == 1 && args[0].endsWithIgnoreCase(".tonproj"))
            if (auto* c = dynamic_cast<MainComponent*>(mainWindow->getContentComponent()))
                c->openProject(juce::File::getCurrentWorkingDirectory().getChildFile(args[0]));
        if (args.size() == 1 && args[0] == "--device-test")
        {
            // Switches through all drivers and buffer sizes (see the log), then quits.
            juce::Timer::callAfterDelay(2500, [this] {
                if (auto* c = dynamic_cast<MainComponent*>(mainWindow->getContentComponent()))
                    c->runDeviceSwitchTest([this](int failures) { setApplicationReturnValue(failures == 0 ? 0 : 1); quit(); });
                else
                    quit();
            });
        }
        if (setupPreview || introPreview)
        {
            auto folder = juce::File(commandLine.fromFirstOccurrenceOf("=", false, false).unquoted());
            juce::Timer::callAfterDelay(1800, [this, folder, introPreview] {
                if (auto* c = dynamic_cast<MainComponent*>(mainWindow->getContentComponent()))
                {
                    if (introPreview)
                        c->exportIntroPreviews(folder, [] { quit(); });
                    else
                        c->exportSetupPreviews(folder, [] { quit(); });
                }
                else
                    quit();
            });
            return;
        }
        // The first start (or --setup) opens the setup assistant; the diagnostic modes stay untouched.
        const auto plainStart = args.isEmpty() || (args.size() == 1 && args[0].endsWithIgnoreCase(".tonproj"));
        const auto forceSetup = setupDemo || (args.size() == 1 && args[0] == "--setup");
        if (auto* c = dynamic_cast<MainComponent*>(mainWindow->getContentComponent()))
        {
            if (forceSetup || (plainStart && c->needsSetup()))
                c->startSetup(true);
            else if (plainStart)
                c->playStartIntro();
        }
        if (commandLine.startsWith("--design-preview="))
        {
            auto folder = juce::File(commandLine.fromFirstOccurrenceOf("=", false, false).unquoted());
            juce::Timer::callAfterDelay(1800, [this, folder] {
                if (auto* c = dynamic_cast<MainComponent*>(mainWindow->getContentComponent()))
                    c->exportDesignPreviews(folder, [] { quit(); });
                else
                    quit();
            });
        }
    }

    void shutdown() override { mainWindow.reset(); }
    void systemRequestedQuit() override { quit(); }

private:
    class MainWindow final : public juce::DocumentWindow
    {
    public:
        explicit MainWindow(const juce::String& name)
            : DocumentWindow(name, nam::ui::AmberTheme::background(), DocumentWindow::allButtons)
        {
            setUsingNativeTitleBar(true);
            setResizable(true, true);
            setResizeLimits(1020, 860, 2600, 1800);
            auto* content = new MainComponent();
            setContentOwned(content, true);
            if (const auto savedBounds = content->appSettings().loadWindowBounds())
                setBounds(savedBounds->withSize(juce::jmax(1020, savedBounds->getWidth()), juce::jmax(860, savedBounds->getHeight())));
            else
                centreWithSize(1280, 900);
            setVisible(true);
        }

        ~MainWindow() override
        {
            if (auto* content = dynamic_cast<MainComponent*>(getContentComponent()))
                content->appSettings().saveWindowBounds(getBounds());
        }

        void parentHierarchyChanged() override { DocumentWindow::parentHierarchyChanged(); nam::ui::useDarkTitleBar(*this); }
        void closeButtonPressed() override
        {
            JUCEApplication::getInstance()->systemRequestedQuit();
        }
    };

    std::unique_ptr<MainWindow> mainWindow;
};

START_JUCE_APPLICATION(JamFoundryApplication)
