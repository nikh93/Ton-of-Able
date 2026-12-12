#include "Updater.h"

#include <juce_cryptography/juce_cryptography.h>

#if JUCE_WINDOWS
 #include <process.h>
#else
 #include <fcntl.h>
 #include <sys/syscall.h>
 #include <sys/wait.h>
 #include <unistd.h>
#endif

namespace update
{
namespace
{
juce::String utf8(const char* text) { return juce::String(juce::CharPointer_UTF8(text)); }

#if JUCE_WINDOWS
const juce::String exeName { "JamFoundry.exe" };
#else
const juce::String exeName { "jamfoundry" };
#endif

int processId()
{
   #if JUCE_WINDOWS
    return _getpid();
   #else
    return static_cast<int>(getpid());
   #endif
}

/** Downloads and unpacked files: in the temp folder on Windows, in ~/.cache on Linux (/tmp is often small). */
juce::File stagingFolder()
{
   #if JUCE_WINDOWS
    return juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("JamFoundry-Update");
   #else
    const auto cache = juce::SystemStats::getEnvironmentVariable("XDG_CACHE_HOME", {});
    const auto base = juce::File::isAbsolutePath(cache) ? juce::File(cache)
                                                        : juce::File::getSpecialLocation(juce::File::userHomeDirectory).getChildFile(".cache");
    return base.getChildFile("JamFoundry").getChildFile("Update");
   #endif
}

/** A real write test: directory attributes say little about permissions on Windows. */
bool canWrite(const juce::File& folder)
{
    const auto probe = folder.getChildFile(".jamfoundry-write-test-" + juce::String::toHexString(juce::Random::getSystemRandom().nextInt()));
    bool ok = false;
    {
        juce::FileOutputStream out(probe);
        ok = out.openedOk() && out.writeText("x", false, false, nullptr);
    }
    probe.deleteFile();
    return ok;
}

juce::String megabytes(juce::int64 bytes)
{
    return juce::String(juce::roundToInt(static_cast<double>(bytes) / (1024.0 * 1024.0)));
}

juce::String apiHeaders(const Version& installed)
{
    return "User-Agent: JamFoundry/" + installed.toString() + "\r\nAccept: application/vnd.github+json\r\n";
}

#if JUCE_WINDOWS
/** True when the installer put this copy into the user's own programs folder (no admin rights). */
bool installedPerUser(const juce::File& appDirectory)
{
    const auto key = "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" + installerAppId + "_is1\\";
    if (! juce::WindowsRegistry::valueExists(key + "InstallLocation"))
        return false;
    return juce::File(juce::WindowsRegistry::getValue(key + "InstallLocation").trimCharactersAtEnd("\\")) == appDirectory;
}

bool writeScript(const juce::File& file, const juce::String& text)
{
    file.deleteFile();
    juce::FileOutputStream out(file);
    if (! out.openedOk())
        return false;
    // Windows PowerShell reads a script as UTF-8 only with the byte order mark (paths may hold umlauts).
    const unsigned char bom[] { 0xef, 0xbb, 0xbf };
    out.write(bom, sizeof(bom));
    out.writeText(text, false, false, nullptr);
    out.flush();
    return out.getStatus().wasOk();
}

bool runPowerShell(const juce::File& script)
{
    const auto powershell = juce::File::getSpecialLocation(juce::File::windowsSystemDirectory)
                                .getChildFile("WindowsPowerShell\\v1.0\\powershell.exe");
    return powershell.startAsProcess("-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File \"" + script.getFullPathName() + "\"");
}
#else
bool writeScript(const juce::File& file, const juce::String& text)
{
    return file.replaceWithText(text, false, false, "\n") && file.setExecutePermission(true);
}

/** Starts `sh script` detached from the app: own session, no inherited file handles (an
    inherited ALSA or JACK handle would keep the device busy for the restarted app). */
bool runShell(const juce::File& script, const juce::File& workingDirectory)
{
    const auto scriptPath = script.getFullPathName();
    const auto directory = workingDirectory.getFullPathName();
    const char* path = scriptPath.toRawUTF8();
    const char* folder = directory.toRawUTF8();
    char shell[] = "/bin/sh";
    char* const argv[] { shell, const_cast<char*>(path), nullptr };
    const auto maxFiles = juce::jlimit(256L, 65536L, sysconf(_SC_OPEN_MAX));

    const auto child = fork();
    if (child < 0)
        return false;
    if (child == 0)
    {
        // Only async-signal-safe calls between fork and exec.
        setsid();
        if (fork() != 0)
            _exit(0); // the grandchild is adopted by init, nobody has to wait for it
        if (chdir(folder) != 0)
            _exit(126);
        const int nullDevice = open("/dev/null", O_RDWR);
        dup2(nullDevice, 0);
        dup2(nullDevice, 1);
        dup2(nullDevice, 2);
       #ifdef SYS_close_range
        if (syscall(SYS_close_range, 3U, ~0U, 0U) != 0)
       #endif
            for (long fd = 3; fd < maxFiles; ++fd)
                close(static_cast<int>(fd));
        execv(shell, argv);
        _exit(127);
    }
    int status = 0;
    waitpid(child, &status, 0);
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}
#endif
} // namespace

Updater::Updater(juce::String currentVersion)
    : juce::Thread("JamFoundry update"), installed(Version::parse(currentVersion).value_or(Version {}))
{
    appDirectory = juce::File::getSpecialLocation(juce::File::currentExecutableFile).getParentDirectory();
}

Updater::~Updater()
{
    signalThreadShouldExit();
    stopThread(20000);
    *alive = false;
}

void Updater::post(std::function<void(Updater&)> change)
{
    juce::MessageManager::callAsync([token = alive, this, change = std::move(change)]
    {
        if (*token)
            change(*this);
    });
}

void Updater::setState(State newState, juce::String newMessage)
{
    currentState = newState;
    statusMessage = std::move(newMessage);
    sendChangeMessage();
}

const Asset* Updater::updateAsset() const
{
    return newer.empty() ? nullptr : assetFor(newer.front(), kind);
}

juce::String Updater::releasePage() const
{
    if (! newer.empty() && newer.front().pageUrl.isNotEmpty())
        return newer.front().pageUrl;
    return "https://github.com/" + repository + "/releases/latest";
}

void Updater::check()
{
    if (currentState == State::checking || currentState == State::downloading || currentState == State::installing)
        return;
    waitForThreadToExit(2000);

    // How this copy was installed decides what to download; looked up only when needed.
    InstallFacts facts;
   #if JUCE_WINDOWS
    facts.windows = true;
    facts.hasUninstaller = ! appDirectory.findChildFiles(juce::File::findFiles, false, "unins*.exe").isEmpty();
   #else
    facts.appImage = juce::SystemStats::getEnvironmentVariable("APPIMAGE", {});
   #endif
    facts.hasResources = appDirectory.getChildFile("resources").isDirectory();
    if (! facts.hasUninstaller && (facts.hasResources || facts.appImage.isNotEmpty()))
        facts.writable = canWrite(facts.appImage.isNotEmpty() ? juce::File(facts.appImage).getParentDirectory() : appDirectory);
    kind = detectInstallKind(facts);

    job = Job::check;
    setState(State::checking, utf8("Suche nach Updates …"));
    startThread();
}

void Updater::install(std::function<void()> quitApp)
{
    const auto* asset = updateAsset();
    if (asset == nullptr || (currentState != State::available && currentState != State::failed))
        return;
    waitForThreadToExit(2000);
    quit = std::move(quitApp);
    pendingAsset = *asset;
    pendingVersion = newer.front().version.toString();
    job = Job::download;
    downloadProgress = 0.0;
    setState(State::downloading, utf8("Lade JamFoundry ") + newer.front().version.toString() + utf8(" herunter …"));
    startThread();
}

void Updater::cancel()
{
    if (currentState == State::downloading)
        signalThreadShouldExit();
}

void Updater::showPreview(std::vector<Release> releases)
{
    newer = newerThan(releases, installed);
    kind = InstallKind::windowsInstaller;
    setState(newer.empty() ? State::upToDate : State::available,
             newer.empty() ? utf8("JamFoundry ist auf dem neuesten Stand.")
                           : "Version " + newer.front().version.toString() + utf8(" ist verfügbar."));
}

void Updater::run()
{
    if (job == Job::check)
        runCheck();
    else if (job == Job::download)
        runDownload(pendingAsset, kind);
}

void Updater::runCheck()
{
    int status = 0;
    const juce::URL url("https://api.github.com/repos/" + repository + "/releases?per_page=30");
    const auto stream = url.createInputStream(juce::URL::InputStreamOptions(juce::URL::ParameterHandling::inAddress)
                                                  .withExtraHeaders(apiHeaders(installed))
                                                  .withConnectionTimeoutMs(10000)
                                                  .withNumRedirectsToFollow(5)
                                                  .withStatusCode(&status));
    if (stream == nullptr || status == 0)
    {
        post([](Updater& u) { u.setState(State::failed, utf8("Keine Verbindung zu GitHub. Prüfe die Internetverbindung und versuche es noch einmal.")); });
        return;
    }
    if (status == 403 || status == 429)
    {
        post([](Updater& u) { u.setState(State::failed, utf8("GitHub nimmt gerade keine Anfragen an. Bitte später noch einmal versuchen.")); });
        return;
    }
    if (status >= 400)
    {
        post([status](Updater& u) { u.setState(State::failed, "GitHub antwortet mit Fehler " + juce::String(status) + "."); });
        return;
    }
    const auto json = juce::JSON::parse(stream->readEntireStreamAsString());
    if (threadShouldExit())
        return;
    if (json.getArray() == nullptr)
    {
        post([](Updater& u) { u.setState(State::failed, utf8("Die Antwort von GitHub ließ sich nicht lesen.")); });
        return;
    }
    auto releases = parseReleases(json);
    post([releases = std::move(releases)](Updater& u)
    {
        u.newer = newerThan(releases, u.installed);
        if (u.newer.empty())
            u.setState(State::upToDate, utf8("JamFoundry ist auf dem neuesten Stand."));
        else
            u.setState(State::available, "Version " + u.newer.front().version.toString() + utf8(" ist verfügbar."));
    });
}

void Updater::runDownload(Asset asset, InstallKind targetKind)
{
    const auto folder = stagingFolder();
    const auto fail = [this, folder](juce::String text)
    {
        folder.deleteRecursively();
        post([text](Updater& u) { u.setState(State::failed, text); });
    };
    folder.deleteRecursively();
    if (! folder.createDirectory())
        return fail(utf8("Der Ordner für den Download ließ sich nicht anlegen: ") + folder.getFullPathName());
    if (asset.size > 0 && folder.getBytesFreeOnVolume() < asset.size * 3)
        return fail(utf8("Zu wenig freier Speicher für das Update (etwa ") + megabytes(asset.size * 3) + utf8(" MB nötig)."));

    // 1. Download.
    const auto download = folder.getChildFile(juce::File::createLegalFileName(asset.name));
    {
        int status = 0;
        const auto stream = juce::URL(asset.url).createInputStream(juce::URL::InputStreamOptions(juce::URL::ParameterHandling::inAddress)
                                                                       .withExtraHeaders("User-Agent: JamFoundry/" + installed.toString() + "\r\n")
                                                                       .withConnectionTimeoutMs(20000)
                                                                       .withNumRedirectsToFollow(8)
                                                                       .withStatusCode(&status));
        if (stream == nullptr || status >= 400)
            return fail(utf8("Der Download ließ sich nicht starten") + (status >= 400 ? " (Fehler " + juce::String(status) + ")." : juce::String(".")));
        juce::FileOutputStream out(download);
        if (! out.openedOk())
            return fail(utf8("Die Datei ließ sich nicht speichern: ") + download.getFullPathName());
        const auto total = asset.size > 0 ? asset.size : stream->getTotalLength();
        juce::HeapBlock<char> buffer(1 << 16);
        juce::int64 done = 0;
        auto lastPost = juce::Time::getMillisecondCounter();
        for (;;)
        {
            if (threadShouldExit())
            {
                out.flush();
                folder.deleteRecursively();
                post([](Updater& u) { u.setState(State::available, utf8("Download abgebrochen.")); });
                return;
            }
            const auto read = stream->read(buffer.get(), 1 << 16);
            if (read < 0)
                return fail(utf8("Der Download wurde unterbrochen."));
            if (read == 0)
                break;
            if (! out.write(buffer.get(), static_cast<size_t>(read)))
                return fail(utf8("Die Datei ließ sich nicht speichern (Speicher voll?)."));
            done += read;
            if (const auto now = juce::Time::getMillisecondCounter(); now - lastPost > 150 && total > 0)
            {
                lastPost = now;
                const auto fraction = static_cast<double>(done) / static_cast<double>(total);
                const auto text = utf8("Lade JamFoundry ") + pendingVersion + utf8(" herunter … ")
                                  + megabytes(done) + " von " + megabytes(total) + " MB";
                post([fraction, text](Updater& u)
                {
                    if (u.currentState != State::downloading)
                        return;
                    u.downloadProgress = fraction;
                    u.statusMessage = text;
                    u.sendChangeMessage();
                });
            }
        }
        out.flush();
        if (! out.getStatus().wasOk())
            return fail(utf8("Die Datei ließ sich nicht speichern (Speicher voll?)."));
        if (asset.size > 0 && done != asset.size)
            return fail(utf8("Der Download ist unvollständig. Bitte noch einmal versuchen."));
    }

    // 2. Integrity: GitHub publishes a SHA-256 digest for every release file.
    post([](Updater& u) { u.downloadProgress = -1.0; u.statusMessage = utf8("Prüfe den Download …"); u.sendChangeMessage(); });
    if (asset.sha256.isNotEmpty() && juce::SHA256(download).toHexString().toLowerCase() != asset.sha256)
        return fail(utf8("Der Download ist beschädigt (Prüfsumme stimmt nicht). Bitte noch einmal versuchen."));
    if (threadShouldExit())
        return;

    // 3. Unpack archives and look at what came out before anything is replaced.
    Prepared prepared;
    prepared.download = download;
    if (targetKind == InstallKind::windowsPortable || targetKind == InstallKind::linuxPortable)
    {
        post([](Updater& u) { u.statusMessage = utf8("Entpacke …"); u.sendChangeMessage(); });
        const auto unpacked = folder.getChildFile("package");
        unpacked.createDirectory();
        if (targetKind == InstallKind::windowsPortable)
        {
            juce::ZipFile zip(download);
            if (zip.getNumEntries() == 0 || zip.uncompressTo(unpacked, true).failed())
                return fail(utf8("Das ZIP-Archiv ließ sich nicht entpacken."));
        }
        else
        {
            juce::ChildProcess tar;
            if (! tar.start(juce::StringArray { "tar", "-xzf", download.getFullPathName(), "-C", unpacked.getFullPathName() }, 0)
                || ! tar.waitForProcessToFinish(300000) || tar.getExitCode() != 0)
                return fail(utf8("Das Archiv ließ sich nicht entpacken."));
        }
        prepared.package = findPackageRoot(unpacked, exeName);
        if (prepared.package == juce::File() || ! prepared.package.getChildFile("resources").isDirectory())
            return fail(utf8("Im Archiv fehlt das Programm. Das Update wurde nicht installiert."));
        download.deleteFile();
    }

    post([prepared](Updater& u)
    {
        u.setState(State::installing, utf8("JamFoundry wird beendet, aktualisiert und neu gestartet …"));
        if (! u.launchHelper(prepared))
        {
            u.setState(State::failed, utf8("Das Update ließ sich nicht starten. Die bisherige Version bleibt."));
            return;
        }
        // The helper waits until the app has quit (and saved its settings) before it replaces anything.
        if (u.quit)
            juce::Timer::callAfterDelay(500, u.quit);
    });
}

bool Updater::launchHelper(const Prepared& prepared)
{
    const auto folder = stagingFolder();
    const auto target = newer.empty() ? juce::String() : newer.front().version.toString();
    const auto result = folder.getChildFile("result.txt");
    const auto log = folder.getChildFile("update.log");
    result.deleteFile();
    // Read by the restarted app: did the new version arrive?
    if (! folder.getChildFile("pending.txt").replaceWithText(target + "\n"))
        return false;

   #if JUCE_WINDOWS
    const auto script = folder.getChildFile("update.ps1");
    juce::String text;
    if (kind == InstallKind::windowsInstaller)
        text = windowsInstallerScript(processId(), prepared.download, installerArguments(appDirectory, installedPerUser(appDirectory), log),
                                      appDirectory, exeName, result);
    else if (kind == InstallKind::windowsPortable)
        text = windowsCopyScript(processId(), prepared.package, appDirectory, exeName, log, result);
    else
        return false;
    return writeScript(script, text) && runPowerShell(script);
   #else
    const auto script = folder.getChildFile("update.sh");
    juce::String text;
    if (kind == InstallKind::linuxAppImage)
        text = appImageScript(processId(), prepared.download, juce::File(juce::SystemStats::getEnvironmentVariable("APPIMAGE", {})), log, result);
    else if (kind == InstallKind::linuxPortable)
        text = linuxCopyScript(processId(), prepared.package, appDirectory, exeName, log, result);
    else
        return false;
    return writeScript(script, text) && runShell(script, folder);
   #endif
}

Updater::Outcome Updater::finishedUpdate(const juce::String& currentVersion)
{
    const auto folder = stagingFolder();
    const auto pending = folder.getChildFile("pending.txt");
    if (! pending.existsAsFile())
    {
        // A cancelled or failed download.
        if (folder.isDirectory())
            folder.deleteRecursively();
        return {};
    }
    const auto targetText = pending.loadFileAsString().trim();
    pending.deleteFile();
    const auto target = Version::parse(targetText);
    const auto current = Version::parse(currentVersion);
    if (target && current && ! (*current < *target))
    {
        folder.deleteRecursively(); // the installer may still hold its file; the next start removes it
        return { true, true, "JamFoundry wurde auf Version " + target->toString() + " aktualisiert." };
    }
    return { true, false, utf8("Das Update auf Version ") + targetText + utf8(" wurde nicht installiert. Protokoll: ")
                              + folder.getChildFile("update.log").getFullPathName() };
}
} // namespace update
