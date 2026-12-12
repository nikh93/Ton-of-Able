#include <juce_core/juce_core.h>

#include "update/UpdateLogic.h"

#if JUCE_LINUX
 #include <unistd.h>
#endif

namespace
{
using namespace update;

juce::String utf8(const char* text) { return juce::String(juce::CharPointer_UTF8(text)); }

// The shape of GitHub's release list (only the fields the app reads).
const char* releaseJson = R"([
  { "tag_name": "plugin-extras", "name": "Plugin extras", "draft": false, "prerelease": false, "body": "", "assets": [] },
  { "tag_name": "v0.4.0", "name": "JamFoundry v0.4.0", "draft": false, "prerelease": false,
    "html_url": "https://github.com/nikh93/JamFoundry/releases/tag/v0.4.0", "published_at": "2026-11-02T10:00:00Z",
    "body": "## New in 0.4.0\n\n- Jam tracks", "assets": [] },
  { "tag_name": "v0.6.0", "name": "JamFoundry v0.6.0", "draft": true, "prerelease": false, "body": "", "assets": [] },
  { "tag_name": "v0.5.1", "name": "JamFoundry v0.5.1", "draft": false, "prerelease": false,
    "html_url": "https://github.com/nikh93/JamFoundry/releases/tag/v0.5.1", "published_at": "2026-12-10T09:30:00Z",
    "body": "## New in 0.5.1\n\n- Fix for the tuner\n\n## Download\n\n| a | b |",
    "assets": [
      { "name": "JamFoundry-v0.5.1-setup.exe", "size": 190000000, "digest": "sha256:ABCDEF0123",
        "browser_download_url": "https://github.com/nikh93/JamFoundry/releases/download/v0.5.1/JamFoundry-v0.5.1-setup.exe" },
      { "name": "JamFoundry-v0.5.1-win64.zip", "size": 200000000,
        "browser_download_url": "https://github.com/nikh93/JamFoundry/releases/download/v0.5.1/JamFoundry-v0.5.1-win64.zip" },
      { "name": "JamFoundry-v0.5.1-x86_64.AppImage", "size": 210000000,
        "browser_download_url": "https://github.com/nikh93/JamFoundry/releases/download/v0.5.1/JamFoundry-v0.5.1-x86_64.AppImage" },
      { "name": "JamFoundry-v0.5.1-linux-x86_64.tar.gz", "size": 205000000,
        "browser_download_url": "https://github.com/nikh93/JamFoundry/releases/download/v0.5.1/JamFoundry-v0.5.1-linux-x86_64.tar.gz" },
      { "name": "evil.exe", "size": 1, "browser_download_url": "http://example.com/evil.exe" } ] },
  { "tag_name": "v0.5.0", "name": "JamFoundry v0.5.0", "draft": false, "prerelease": false, "published_at": "2026-12-01T09:30:00Z",
    "body": "Faster scans.", "assets": [] },
  { "tag_name": "v0.7.0-beta", "name": "Beta", "draft": false, "prerelease": true, "body": "", "assets": [] }
])";

#if JUCE_LINUX
/** Shell scripts need plain line feeds (replaceWithText writes CR LF by default). */
void writeUnix(const juce::File& file, const juce::String& text)
{
    file.replaceWithText(text, false, false, "\n");
}

/** Runs a generated update script to the end (it normally runs detached after the app quit). */
bool runScript(const juce::File& script, const juce::String& text)
{
    writeUnix(script, text);
    juce::ChildProcess shell;
    return shell.start(juce::StringArray { "/bin/sh", script.getFullPathName() }, 0) && shell.waitForProcessToFinish(20000)
           && shell.getExitCode() == 0;
}

/** A process id that no longer exists: a child that has finished and been collected. */
int finishedProcessId()
{
    juce::ChildProcess child;
    child.start(juce::StringArray { "sh", "-c", "echo $$" });
    const auto pid = child.readAllProcessOutput().trim().getIntValue();
    child.waitForProcessToFinish(5000);
    return pid;
}

bool isExecutable(const juce::File& file)
{
    return access(file.getFullPathName().toRawUTF8(), X_OK) == 0;
}

juce::String fakeProgram(const juce::File& marker, const juce::String& word)
{
    return "#!/bin/sh\necho " + word + " > '" + marker.getFullPathName().replace("'", "'\\''") + "'\n";
}
#endif
} // namespace

class UpdateTests final : public juce::UnitTest
{
public:
    UpdateTests() : juce::UnitTest("Update", "Update") {}

    void runTest() override
    {
        beginTest("Versions from tags");
        {
            expect(Version::parse("v0.4.0") == Version { 0, 4, 0 });
            expect(Version::parse("1.2") == Version { 1, 2, 0 });
            expect(Version::parse(" V2.10.3 ") == Version { 2, 10, 3 });
            expect(! Version::parse("plugin-extras").has_value());
            expect(! Version::parse("v1.0-beta").has_value());
            expect(! Version::parse("v1..0").has_value());
            expect(! Version::parse("build-42").has_value());
            expect(Version { 0, 9, 0 } < Version { 0, 10, 0 });
            expect(Version { 0, 4, 0 } < Version { 0, 4, 1 });
            expect(! (Version { 1, 0, 0 } < Version { 0, 99, 99 }));
            expectEquals(Version { 0, 5, 1 }.toString(), juce::String("0.5.1"));
        }

        beginTest("GitHub releases: published version tags only, newest first");
        const auto releases = parseReleases(juce::JSON::parse(releaseJson));
        {
            expectEquals(static_cast<int>(releases.size()), 3);
            expectEquals(releases[0].tag, juce::String("v0.5.1"));
            expectEquals(releases[1].tag, juce::String("v0.5.0"));
            expectEquals(releases[2].tag, juce::String("v0.4.0"));
            expectEquals(static_cast<int>(releases[0].assets.size()), 4, "plain http links are dropped");
            expectEquals(releases[0].assets[0].sha256, juce::String("abcdef0123"));
            expect(releases[0].assets[1].sha256.isEmpty());
            expectEquals(releases[0].assets[0].size, static_cast<juce::int64>(190000000));
            expect(parseReleases(juce::var()).empty());
            expect(parseReleases(juce::JSON::parse("{\"message\":\"Not Found\"}")).empty());
        }

        beginTest("Only releases after the installed one count");
        {
            const auto newer = newerThan(releases, { 0, 4, 0 });
            expectEquals(static_cast<int>(newer.size()), 2);
            expectEquals(newer.front().version.toString(), juce::String("0.5.1"));
            expect(newerThan(releases, { 0, 5, 1 }).empty());
            expect(newerThan(releases, { 1, 0, 0 }).empty());
        }

        beginTest("How the app was installed");
        {
            InstallFacts facts;
            facts.windows = true;
            facts.hasUninstaller = true;
            expect(detectInstallKind(facts) == InstallKind::windowsInstaller, "the installer elevates itself");
            facts.hasUninstaller = false;
            facts.hasResources = true;
            facts.writable = true;
            expect(detectInstallKind(facts) == InstallKind::windowsPortable);
            facts.writable = false;
            expect(detectInstallKind(facts) == InstallKind::unmanaged);
            facts = {};
            facts.hasResources = true;
            expect(detectInstallKind(facts) == InstallKind::unmanaged, "read-only folder");
            facts.writable = true;
            expect(detectInstallKind(facts) == InstallKind::linuxPortable);
            facts.appImage = "/home/me/Apps/JamFoundry-v0.4.0-x86_64.AppImage";
            facts.hasResources = false;
            expect(detectInstallKind(facts) == InstallKind::linuxAppImage);
            facts = {};
            facts.writable = true;
            expect(detectInstallKind(facts) == InstallKind::unmanaged, "a build or system install without resources next to it");
        }

        beginTest("The download that fits the installation");
        {
            const auto& release = releases[0];
            expectEquals(assetFor(release, InstallKind::windowsInstaller)->name, juce::String("JamFoundry-v0.5.1-setup.exe"));
            expectEquals(assetFor(release, InstallKind::windowsPortable)->name, juce::String("JamFoundry-v0.5.1-win64.zip"));
            expectEquals(assetFor(release, InstallKind::linuxAppImage)->name, juce::String("JamFoundry-v0.5.1-x86_64.AppImage"));
            expectEquals(assetFor(release, InstallKind::linuxPortable)->name, juce::String("JamFoundry-v0.5.1-linux-x86_64.tar.gz"));
            expect(assetFor(release, InstallKind::unmanaged) == nullptr);
            expect(assetFor(releases[1], InstallKind::windowsInstaller) == nullptr);
        }

        beginTest("Release notes as plain text");
        {
            const auto notesFile = juce::File(JAMFOUNDRY_RESOURCES_DIR).getSiblingFile("packaging").getChildFile("release-notes-v0.4.0.md");
            expect(notesFile.existsAsFile());
            const auto text = notesToText(notesFile.loadFileAsString());
            expect(text.startsWith(utf8("• Jam-Track dialog.")), text.substring(0, 80));
            expect(text.contains(utf8("• Rock band.")));
            expect(text.contains("Fixes for switching audio drivers"));
            expect(! text.contains("**") && ! text.contains("<img") && ! text.contains("|"), "no markup or tables");
            expect(! text.contains("What it does") && ! text.contains("Download"), "only the section with the changes");

            const auto plain = notesToText("Intro with a [link](https://x.y) and ![logo](a.png)\r\n\r\n\r\n* `code` and __bold__\n  - nested");
            expectEquals(plain, utf8("Intro with a link and\n\n• code and bold\n    • nested"));
            expect(notesToText("").isEmpty());
            expectEquals(notesToText("### Changes\n- one\n#### Detail\n- two\n### Other\n- three"), utf8("• one\nDetail\n• two"));
            expectEquals(notesToText(utf8("## Neue Oberfläche\nText\n## Neu\n- eins\n## Behoben\n- zwei")), utf8("• eins"),
                         "a heading that only starts like \"Neu\" is not the changes section");
        }

        beginTest("Change log since the installed version");
        {
            const auto log = changeLog(newerThan(releases, { 0, 4, 0 }));
            expect(log.startsWith(utf8("JamFoundry 0.5.1 – 10.12.2026\n• Fix for the tuner")), log);
            expect(log.contains(utf8("\n\nJamFoundry 0.5.0 – 01.12.2026\nFaster scans.")), log);
            expect(! log.contains("0.4.0"));
            Release empty;
            empty.version = { 1, 0, 0 };
            expectEquals(changeLog({ empty }), utf8("JamFoundry 1.0.0\n(keine Beschreibung)"));
        }

        beginTest("Installer command line for an unattended update");
        {
            const juce::File dir(juce::File::getSeparatorString() + "Programs" + juce::File::getSeparatorString() + "Jam Foundry");
            const auto log = dir.getSiblingFile("update.log");
            const auto perUser = installerArguments(dir, true, log);
            expect(perUser.contains("/SILENT") && perUser.contains("/SUPPRESSMSGBOXES") && perUser.contains("/NORESTART"));
            expect(perUser.contains("/CURRENTUSER") && ! perUser.contains("/ALLUSERS"), "a per-user install stays per user");
            expect(perUser.contains("/DIR=\"" + dir.getFullPathName() + "\""));
            expect(installerArguments(dir, false, log).contains("/ALLUSERS"));

            const auto script = windowsInstallerScript(4242, juce::File(juce::File::getSeparatorString() + "it's" + juce::File::getSeparatorString() + "setup.exe"),
                                                       perUser, dir, "JamFoundry.exe", log);
            expect(script.contains("Wait-Process -Id 4242"));
            expect(script.contains("it''s"), "quotes are doubled in PowerShell strings");
            expect(script.contains("-Wait -PassThru") && script.contains("$setup.ExitCode -eq 0"));
            expect(script.contains("/DIR=\"" + dir.getFullPathName() + "\""));
            expect(script.indexOf("Start-Process -FilePath") < script.lastIndexOf("Start-Process -FilePath"), "the app is started again in any case");

            const auto copy = windowsCopyScript(7, dir.getSiblingFile("package"), dir, "JamFoundry.exe", log, log.getSiblingFile("result.txt"));
            expect(copy.contains("& robocopy") && copy.contains("/E /R:30 /W:1") && ! copy.contains("/MIR") && ! copy.contains("/PURGE"),
                   "robocopy adds and replaces, never deletes");
        }

        beginTest("The package folder inside an archive");
        {
            const juce::TemporaryFile temp;
            const auto root = temp.getFile();
            root.getChildFile("JamFoundry").getChildFile("resources").createDirectory();
            expect(findPackageRoot(root, "jamfoundry") == juce::File());
            root.getChildFile("JamFoundry").getChildFile("jamfoundry").create();
            expect(findPackageRoot(root, "jamfoundry") == root.getChildFile("JamFoundry"));
            root.deleteRecursively();
        }

       #if JUCE_LINUX
        beginTest("Linux folder update: new files in, own files kept, app started again");
        {
            const juce::TemporaryFile temp;
            const auto base = temp.getFile().getChildFile("it's a test");
            const auto app = base.getChildFile("JamFoundry");
            const auto package = base.getChildFile("Update").getChildFile("package").getChildFile("JamFoundry");
            const auto started = base.getChildFile("started.txt");
            app.getChildFile("resources").createDirectory();
            app.getChildFile("resources").getChildFile("model.nam").replaceWithText("old model");
            app.getChildFile("my-plugin.vst3").replaceWithText("installed by the user");
            writeUnix(app.getChildFile("jamfoundry"), fakeProgram(started, "old"));
            package.getChildFile("resources").createDirectory();
            package.getChildFile("resources").getChildFile("model.nam").replaceWithText("new model");
            package.getChildFile("resources").getChildFile("new.wav").replaceWithText("new file");
            writeUnix(package.getChildFile("jamfoundry"), fakeProgram(started, "new"));
            package.getChildFile("jamfoundry").setExecutePermission(true);
            const auto log = base.getChildFile("update.log");
            const auto result = base.getChildFile("result.txt");

            expect(runScript(base.getChildFile("update.sh"), linuxCopyScript(finishedProcessId(), package, app, "jamfoundry", log, result)));
            expectEquals(result.loadFileAsString().trim(), juce::String("ok"));
            expectEquals(app.getChildFile("resources").getChildFile("model.nam").loadFileAsString(), juce::String("new model"));
            expect(app.getChildFile("resources").getChildFile("new.wav").existsAsFile());
            expectEquals(app.getChildFile("my-plugin.vst3").loadFileAsString(), juce::String("installed by the user"));
            expect(isExecutable(app.getChildFile("jamfoundry")));
            expectEquals(started.loadFileAsString().trim(), juce::String("new"), "the new version is started");
            base.getParentDirectory().deleteRecursively();
        }

        beginTest("AppImage update: same file name, executable, started again");
        {
            const juce::TemporaryFile temp;
            const auto base = temp.getFile().getChildFile("Apps dir");
            base.createDirectory();
            const auto appImage = base.getChildFile("JamFoundry-v0.4.0-x86_64.AppImage");
            const auto download = base.getChildFile("cache").getChildFile("JamFoundry-v0.5.1-x86_64.AppImage");
            const auto started = base.getChildFile("started.txt");
            writeUnix(appImage, fakeProgram(started, "old"));
            appImage.setExecutePermission(true);
            download.create();
            writeUnix(download, fakeProgram(started, "new"));
            const auto result = base.getChildFile("result.txt");

            expect(runScript(base.getChildFile("update.sh"), appImageScript(finishedProcessId(), download, appImage, base.getChildFile("update.log"), result)));
            expectEquals(result.loadFileAsString().trim(), juce::String("ok"));
            expect(isExecutable(appImage));
            expect(! base.getChildFile(appImage.getFileName() + ".update").exists());
            expectEquals(started.loadFileAsString().trim(), juce::String("new"));
            base.getParentDirectory().deleteRecursively();
        }

        beginTest("The update script waits until the app has quit, and not for its zombie");
        {
            const juce::TemporaryFile temp;
            const auto base = temp.getFile();
            base.createDirectory();
            const auto quitMarker = base.getChildFile("quit.txt");
            // Stands in for the app: notes that it quits, quits, and is not collected (a zombie)
            // until the script is done. The script would hang if it waited for the zombie.
            juce::ChildProcess app;
            app.start(juce::StringArray { "sh", "-c", "echo $$; sleep 0.5; echo quit > '" + quitMarker.getFullPathName() + "'" });
            juce::String firstLine;
            char c = 0;
            while (app.readProcessOutput(&c, 1) == 1 && c != '\n')
                firstLine += c;
            const auto pid = firstLine.trim().getIntValue();
            expectGreaterThan(pid, 0);
            const auto started = base.getChildFile("started.txt");
            const auto download = base.getChildFile("new.AppImage");
            writeUnix(download, "#!/bin/sh\nif [ -f '" + quitMarker.getFullPathName() + "' ]; then echo after-quit; else echo too-early; fi > '"
                                    + started.getFullPathName() + "'\n");
            expect(runScript(base.getChildFile("update.sh"),
                             appImageScript(pid, download, base.getChildFile("app.AppImage"), base.getChildFile("update.log"), base.getChildFile("result.txt"))),
                   "the script finishes although the app is a zombie");
            expectEquals(started.loadFileAsString().trim(), juce::String("after-quit"));
            app.waitForProcessToFinish(1000);
            base.deleteRecursively();
        }
       #endif
    }
};

static UpdateTests updateTests;
