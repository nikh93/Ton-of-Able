#pragma once

#include "UpdateLogic.h"

#include <juce_events/juce_events.h>

#include <functional>
#include <memory>

namespace update
{
/** Looks for a newer GitHub release, downloads the file for this installation and installs it.

    Checking and downloading run on a background thread; everything else, the state and the
    change messages included, belongs to the message thread. Installing ends the app the normal
    way (settings, the open project and the live sound are saved as on every quit); a helper
    (the new installer, or a small script) puts the new files in place and starts the app again.
    Settings, projects, models, presets and plugins live outside the program folder and are not
    touched. */
class Updater final : public juce::ChangeBroadcaster, private juce::Thread
{
public:
    enum class State { idle, checking, upToDate, available, downloading, installing, failed };

    explicit Updater(juce::String currentVersion);
    ~Updater() override;

    void check();
    /** Downloads and installs the newest release (also again after a failed attempt);
        `quitApp` is called once the helper runs. */
    void install(std::function<void()> quitApp);
    void cancel();

    [[nodiscard]] State state() const noexcept { return currentState; }
    [[nodiscard]] const juce::String& message() const noexcept { return statusMessage; }
    [[nodiscard]] double progress() const noexcept { return downloadProgress; }
    [[nodiscard]] const std::vector<Release>& newerReleases() const noexcept { return newer; }
    [[nodiscard]] const Version& currentVersion() const noexcept { return installed; }
    [[nodiscard]] InstallKind installKind() const noexcept { return kind; }
    /** The file that will be downloaded, or nullptr (no release, or nothing for this installation). */
    [[nodiscard]] const Asset* updateAsset() const;
    [[nodiscard]] juce::String releasePage() const;

    struct Outcome
    {
        bool happened = false, succeeded = false;
        juce::String message;
    };
    /** After a restart: whether the last update went in. Also removes what it left behind. */
    static Outcome finishedUpdate(const juce::String& currentVersion);

    /** Fixed content for the design preview, without network. */
    void showPreview(std::vector<Release> releases);

private:
    enum class Job { none, check, download };
    struct Prepared { juce::File download, package; };

    void run() override;
    void runCheck();
    void runDownload(Asset asset, InstallKind targetKind);
    void post(std::function<void(Updater&)> change);
    void setState(State, juce::String message);
    bool launchHelper(const Prepared&);

    Version installed;
    InstallKind kind = InstallKind::unmanaged;
    juce::File appDirectory;
    State currentState = State::idle;
    juce::String statusMessage;
    double downloadProgress = 0.0;
    std::vector<Release> newer;
    Job job = Job::none;
    Asset pendingAsset;
    juce::String pendingVersion;
    std::function<void()> quit;
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
};
} // namespace update
