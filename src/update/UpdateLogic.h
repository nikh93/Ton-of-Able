#pragma once

#include <juce_core/juce_core.h>

#include <optional>
#include <vector>

/** The parts of the in-app update that need no network or process: versions, GitHub
    releases, the download for this installation and the scripts that swap the files. */
namespace update
{
/** The GitHub repository whose releases are offered as updates. */
inline const juce::String repository { "nikh93/JamFoundry" };

/** The Inno Setup AppId of the installer (packaging/installer/JamFoundry.iss). */
inline const juce::String installerAppId { "{394C2EE4-C0B7-4F22-9AED-CD3765B71064}" };

struct Version
{
    int major = 0, minor = 0, patch = 0;

    /** "v0.4.0", "0.4.0" or "0.4"; nullopt for anything else ("plugin-extras", "v1.0-beta"). */
    static std::optional<Version> parse(const juce::String& text);
    [[nodiscard]] juce::String toString() const;
    [[nodiscard]] int compare(const Version& other) const noexcept;
    bool operator<(const Version& other) const noexcept { return compare(other) < 0; }
    bool operator==(const Version& other) const noexcept { return compare(other) == 0; }
};

struct Asset
{
    juce::String name, url;
    juce::int64 size = 0;
    juce::String sha256; ///< lower-case hex, empty when GitHub gave no digest
};

struct Release
{
    juce::String tag, title, body, pageUrl;
    Version version;
    juce::Time published;
    std::vector<Asset> assets;
};

/** Published releases with a version tag from the GitHub API's release list, newest first.
    Drafts and pre-releases are left out. */
std::vector<Release> parseReleases(const juce::var& json);

/** The releases newer than `current`, newest first. */
std::vector<Release> newerThan(const std::vector<Release>& releases, const Version& current);

/** How this copy of the app was installed, which decides what to download and how to replace it. */
enum class InstallKind
{
    windowsInstaller, ///< Inno Setup install: run the new setup silently
    windowsPortable,  ///< portable ZIP: copy the new files over the folder
    linuxAppImage,    ///< replace the AppImage file
    linuxPortable,    ///< tar.gz folder: copy the new files over the folder
    unmanaged         ///< a system install or a folder without write access: only the release page
};

struct InstallFacts
{
    bool windows = false;
    juce::String appImage;      ///< $APPIMAGE when running from an AppImage
    bool hasUninstaller = false; ///< unins000.exe next to the exe
    bool hasResources = false;   ///< a resources folder next to the exe
    bool writable = false;       ///< the folder (or the AppImage's folder) can be written
};

InstallKind detectInstallKind(const InstallFacts& facts);

/** The release file for this kind of installation, or nullptr. */
const Asset* assetFor(const Release& release, InstallKind kind);

/** Release notes as plain text: the "New in"/"Changes" section when there is one, without
    images, tables, HTML and Markdown markup. */
juce::String notesToText(const juce::String& markdown);

/** All changes since the installed version, one block per release, newest first. */
juce::String changeLog(const std::vector<Release>& newer);

/** Inno Setup command line for an unattended update of the installation in `appDir`. */
juce::StringArray installerArguments(const juce::File& appDir, bool perUser, const juce::File& log);

/** PowerShell script (Windows installer): waits for the app to quit, runs `setup` with `arguments`,
    writes "ok" or "failed" to `result` and starts the app again - the new one, or the old one
    when the setup did not run through. */
juce::String windowsInstallerScript(int processId, const juce::File& setup, const juce::StringArray& arguments,
                                    const juce::File& appDir, const juce::String& exeName, const juce::File& result);

/** PowerShell script (portable Windows folder): waits for the app to quit, copies `package`
    over `appDir` with robocopy, writes "ok" or "failed" to `result` and starts the app again. */
juce::String windowsCopyScript(int processId, const juce::File& package, const juce::File& appDir,
                               const juce::String& exeName, const juce::File& log, const juce::File& result);

/** sh script (Linux tar.gz folder): the same with cp. */
juce::String linuxCopyScript(int processId, const juce::File& package, const juce::File& appDir,
                             const juce::String& exeName, const juce::File& log, const juce::File& result);

/** sh script (AppImage): waits for the app to quit, puts `download` in place of `appImage`
    (same name, so shortcuts keep working) and starts it again. */
juce::String appImageScript(int processId, const juce::File& download, const juce::File& appImage,
                            const juce::File& log, const juce::File& result);

/** The folder of an unpacked release archive that holds `exeName` (the archive's top folder). */
juce::File findPackageRoot(const juce::File& unpacked, const juce::String& exeName);
} // namespace update
