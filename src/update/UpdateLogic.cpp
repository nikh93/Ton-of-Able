#include "UpdateLogic.h"

#include <algorithm>

namespace update
{
namespace
{
juce::String utf8(const char* text) { return juce::String(juce::CharPointer_UTF8(text)); }

/** Single-quoted for sh: the only special character inside is the quote itself. */
juce::String shQuote(const juce::String& text) { return "'" + text.replace("'", "'\\''") + "'"; }

/** Single-quoted for PowerShell: a quote is written twice. */
juce::String psQuote(const juce::String& text) { return "'" + text.replace("'", "''") + "'"; }

juce::String withoutHtml(const juce::String& text)
{
    juce::String out;
    auto p = text.getCharPointer();
    while (! p.isEmpty())
    {
        const auto c = *p;
        const auto next = *(p + 1);
        if (c == '<' && (juce::CharacterFunctions::isLetter(next) || next == '/' || next == '!'))
        {
            while (! p.isEmpty() && *p != '>')
                ++p;
            if (! p.isEmpty())
                ++p;
            continue;
        }
        out += juce::String::charToString(c);
        ++p;
    }
    return out;
}

/** Drops images, keeps the text of links. */
juce::String withoutLinks(const juce::String& line)
{
    juce::String out;
    int i = 0;
    const int n = line.length();
    while (i < n)
    {
        const bool image = line[i] == '!' && i + 1 < n && line[i + 1] == '[';
        if (line[i] == '[' || image)
        {
            const int open = image ? i + 1 : i;
            const int close = line.indexOfChar(open, ']');
            if (close > open && close + 1 < n && line[close + 1] == '(')
            {
                const int end = line.indexOfChar(close + 1, ')');
                if (end > close)
                {
                    if (! image)
                        out += line.substring(open + 1, close);
                    i = end + 1;
                    continue;
                }
            }
        }
        out += juce::String::charToString(line[i]);
        ++i;
    }
    return out;
}

int headingLevel(const juce::String& line)
{
    int level = 0;
    while (level < line.length() && line[level] == '#')
        ++level;
    return level > 0 && level < line.length() && line[level] == ' ' ? level : 0;
}

/** "New in 0.5.0", "Neu", "Changes:" - whole words, so "Neue Oberfläche" is not one. */
bool isChangesHeading(const juce::String& heading)
{
    const auto text = heading.trim().toLowerCase();
    for (const auto* word : { "new in", "neu in", "what's new", "what is new", "new", "neu", "neuerungen", "changes", "changelog", "änderungen" })
    {
        const auto start = utf8(word);
        if (text == start || text.startsWith(start + " ") || text.startsWith(start + ":"))
            return true;
    }
    return false;
}

juce::String plainLine(const juce::String& raw)
{
    auto line = withoutLinks(raw).trimEnd();
    if (const auto level = headingLevel(line.trimStart()); level > 0)
        return line.trimStart().substring(level).trim();
    const auto indent = line.length() - line.trimStart().length();
    auto body = line.trimStart();
    juce::String prefix;
    if (body.startsWith("- ") || body.startsWith("* ") || body.startsWith("+ "))
    {
        prefix = juce::String(indent >= 2 ? "    " : "") + utf8("• ");
        body = body.substring(2).trimStart();
    }
    body = body.replace("**", "").replace("__", "").replace("`", "");
    return prefix + body;
}
} // namespace

std::optional<Version> Version::parse(const juce::String& text)
{
    auto rest = text.trim();
    if (rest.startsWithChar('v') || rest.startsWithChar('V'))
        rest = rest.substring(1);
    const auto parts = juce::StringArray::fromTokens(rest, ".", "");
    if (parts.isEmpty() || parts.size() > 3)
        return std::nullopt;
    int numbers[3] {};
    for (int i = 0; i < parts.size(); ++i)
    {
        if (parts[i].isEmpty() || parts[i].length() > 6 || ! parts[i].containsOnly("0123456789"))
            return std::nullopt;
        numbers[i] = parts[i].getIntValue();
    }
    return Version { numbers[0], numbers[1], numbers[2] };
}

juce::String Version::toString() const
{
    return juce::String(major) + "." + juce::String(minor) + "." + juce::String(patch);
}

int Version::compare(const Version& other) const noexcept
{
    if (major != other.major) return major < other.major ? -1 : 1;
    if (minor != other.minor) return minor < other.minor ? -1 : 1;
    if (patch != other.patch) return patch < other.patch ? -1 : 1;
    return 0;
}

std::vector<Release> parseReleases(const juce::var& json)
{
    std::vector<Release> releases;
    if (const auto* list = json.getArray())
        for (const auto& entry : *list)
        {
            if (! entry.isObject() || static_cast<bool>(entry.getProperty("draft", false)) || static_cast<bool>(entry.getProperty("prerelease", false)))
                continue;
            const auto tag = entry.getProperty("tag_name", {}).toString();
            const auto version = Version::parse(tag);
            if (! version)
                continue;
            Release release;
            release.tag = tag;
            release.version = *version;
            release.title = entry.getProperty("name", {}).toString();
            release.body = entry.getProperty("body", {}).toString();
            release.pageUrl = entry.getProperty("html_url", {}).toString();
            release.published = juce::Time::fromISO8601(entry.getProperty("published_at", {}).toString());
            if (const auto* assets = entry.getProperty("assets", {}).getArray())
                for (const auto& item : *assets)
                {
                    Asset asset;
                    asset.name = item.getProperty("name", {}).toString();
                    asset.url = item.getProperty("browser_download_url", {}).toString();
                    asset.size = static_cast<juce::int64>(item.getProperty("size", 0));
                    if (const auto digest = item.getProperty("digest", {}).toString(); digest.startsWithIgnoreCase("sha256:"))
                        asset.sha256 = digest.substring(7).trim().toLowerCase();
                    if (asset.name.isNotEmpty() && asset.url.startsWithIgnoreCase("https://"))
                        release.assets.push_back(asset);
                }
            releases.push_back(std::move(release));
        }
    std::stable_sort(releases.begin(), releases.end(), [](const Release& a, const Release& b) { return b.version < a.version; });
    return releases;
}

std::vector<Release> newerThan(const std::vector<Release>& releases, const Version& current)
{
    std::vector<Release> newer;
    for (const auto& release : releases)
        if (current < release.version)
            newer.push_back(release);
    return newer;
}

InstallKind detectInstallKind(const InstallFacts& facts)
{
    if (facts.windows)
    {
        if (facts.hasUninstaller)
            return InstallKind::windowsInstaller;
        return facts.hasResources && facts.writable ? InstallKind::windowsPortable : InstallKind::unmanaged;
    }
    if (facts.appImage.isNotEmpty())
        return facts.writable ? InstallKind::linuxAppImage : InstallKind::unmanaged;
    return facts.hasResources && facts.writable ? InstallKind::linuxPortable : InstallKind::unmanaged;
}

const Asset* assetFor(const Release& release, InstallKind kind)
{
    const char* suffix = nullptr;
    switch (kind)
    {
        case InstallKind::windowsInstaller: suffix = "-setup.exe"; break;
        case InstallKind::windowsPortable: suffix = "-win64.zip"; break;
        case InstallKind::linuxAppImage: suffix = "x86_64.AppImage"; break;
        case InstallKind::linuxPortable: suffix = "linux-x86_64.tar.gz"; break;
        case InstallKind::unmanaged: return nullptr;
    }
    for (const auto& asset : release.assets)
        if (asset.name.endsWithIgnoreCase(suffix))
            return &asset;
    return nullptr;
}

juce::String notesToText(const juce::String& markdown)
{
    const auto lines = juce::StringArray::fromLines(withoutHtml(markdown.replace("\r\n", "\n")));

    // Only the section with the changes, when the notes have one.
    int first = 0, last = lines.size();
    for (int i = 0; i < lines.size(); ++i)
        if (const auto level = headingLevel(lines[i].trim()); level > 0 && isChangesHeading(lines[i].trim().substring(level)))
        {
            first = i + 1;
            for (int j = first; j < lines.size(); ++j)
                if (const auto other = headingLevel(lines[j].trim()); other > 0 && other <= level)
                {
                    last = j;
                    break;
                }
            break;
        }

    juce::StringArray out;
    for (int i = first; i < last; ++i)
    {
        const auto trimmed = lines[i].trim();
        if (trimmed.startsWithChar('|'))
            continue; // tables
        const auto line = plainLine(lines[i]);
        if (line.trim().isEmpty() && (out.isEmpty() || out[out.size() - 1].isEmpty()))
            continue;
        out.add(line.trim().isEmpty() ? juce::String() : line);
    }
    while (! out.isEmpty() && out[out.size() - 1].isEmpty())
        out.remove(out.size() - 1);
    return out.joinIntoString("\n");
}

juce::String changeLog(const std::vector<Release>& newer)
{
    juce::StringArray blocks;
    for (const auto& release : newer)
    {
        auto header = "JamFoundry " + release.version.toString();
        if (release.published.toMilliseconds() > 0)
            header << utf8(" – ") << release.published.formatted("%d.%m.%Y");
        auto notes = notesToText(release.body);
        if (notes.isEmpty())
            notes = utf8("(keine Beschreibung)");
        blocks.add(header + "\n" + notes);
    }
    return blocks.joinIntoString("\n\n");
}

juce::StringArray installerArguments(const juce::File& appDir, bool perUser, const juce::File& log)
{
    return { "/SILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/SP-", "/CLOSEAPPLICATIONS",
             perUser ? "/CURRENTUSER" : "/ALLUSERS",
             "/DIR=\"" + appDir.getFullPathName() + "\"",
             "/LOG=\"" + log.getFullPathName() + "\"" };
}

juce::String windowsInstallerScript(int processId, const juce::File& setup, const juce::StringArray& arguments,
                                    const juce::File& appDir, const juce::String& exeName, const juce::File& result)
{
    const auto exe = appDir.getChildFile(exeName);
    juce::StringArray script;
    script.add("# JamFoundry update: waits for the app to quit, runs the new installer and starts the app again.");
    script.add("$ErrorActionPreference = 'SilentlyContinue'");
    script.add("Wait-Process -Id " + juce::String(processId) + " -Timeout 120");
    script.add("$setup = Start-Process -FilePath " + psQuote(setup.getFullPathName()) + " -ArgumentList "
               + psQuote(arguments.joinIntoString(" ")) + " -Wait -PassThru");
    // Declined administrator rights or a failed setup leave the old version, which starts again.
    script.add("if ($setup -and $setup.ExitCode -eq 0) { Set-Content -LiteralPath " + psQuote(result.getFullPathName()) + " -Value 'ok' }");
    script.add("else { Set-Content -LiteralPath " + psQuote(result.getFullPathName()) + " -Value \"failed $($setup.ExitCode)\" }");
    script.add("Start-Process -FilePath " + psQuote(exe.getFullPathName()) + " -WorkingDirectory " + psQuote(appDir.getFullPathName()));
    return script.joinIntoString("\r\n") + "\r\n";
}

juce::String windowsCopyScript(int processId, const juce::File& package, const juce::File& appDir,
                               const juce::String& exeName, const juce::File& log, const juce::File& result)
{
    const auto exe = appDir.getChildFile(exeName);
    juce::StringArray script;
    script.add("# JamFoundry update: waits for the app to quit, copies the new version over it and starts it again.");
    script.add("$ErrorActionPreference = 'SilentlyContinue'");
    script.add("Wait-Process -Id " + juce::String(processId) + " -Timeout 120");
    // robocopy retries files that are still locked and leaves files it does not replace alone.
    script.add("& robocopy " + psQuote(package.getFullPathName()) + " " + psQuote(appDir.getFullPathName())
               + " /E /R:30 /W:1 /NP /NFL /NDL " + psQuote("/LOG+:" + log.getFullPathName()) + " | Out-Null");
    script.add("$code = $LASTEXITCODE");
    script.add("if ($code -lt 8) { Set-Content -LiteralPath " + psQuote(result.getFullPathName()) + " -Value 'ok' }");
    script.add("else { Set-Content -LiteralPath " + psQuote(result.getFullPathName()) + " -Value \"failed $code\" }");
    script.add("Start-Process -FilePath " + psQuote(exe.getFullPathName()) + " -WorkingDirectory " + psQuote(appDir.getFullPathName()));
    return script.joinIntoString("\r\n") + "\r\n";
}

namespace
{
juce::StringArray shellPrelude(int processId, const juce::File& log)
{
    return {
        "#!/bin/sh",
        "# JamFoundry update: waits for the app to quit, puts the new version in place and starts it again.",
        "exec >>" + shQuote(log.getFullPathName()) + " 2>&1",
        "pid=" + juce::String(processId),
        // A process that has quit but was not yet collected by its parent is a zombie (state Z).
        "alive() { [ -r /proc/$pid/stat ] && [ \"$(sed 's/^.*) \\(.\\).*$/\\1/' /proc/$pid/stat 2>/dev/null)\" != Z ]; }",
        "i=0",
        "while alive && [ $i -lt 600 ]; do sleep 0.2; i=$((i+1)); done",
    };
}
} // namespace

juce::String linuxCopyScript(int processId, const juce::File& package, const juce::File& appDir,
                             const juce::String& exeName, const juce::File& log, const juce::File& result)
{
    auto script = shellPrelude(processId, log);
    script.add("if cp -a " + shQuote(package.getFullPathName() + "/.") + " " + shQuote(appDir.getFullPathName() + "/")
               + "; then echo ok > " + shQuote(result.getFullPathName()) + "; else echo failed > " + shQuote(result.getFullPathName()) + "; fi");
    script.add("cd " + shQuote(appDir.getFullPathName()) + " && exec " + shQuote("./" + exeName));
    return script.joinIntoString("\n") + "\n";
}

juce::String appImageScript(int processId, const juce::File& download, const juce::File& appImage,
                            const juce::File& log, const juce::File& result)
{
    auto script = shellPrelude(processId, log);
    const auto part = shQuote(appImage.getFullPathName() + ".update");
    script.add("if cp " + shQuote(download.getFullPathName()) + " " + part + " && chmod +x " + part + " && mv -f " + part + " "
               + shQuote(appImage.getFullPathName()) + "; then echo ok > " + shQuote(result.getFullPathName())
               + "; else rm -f " + part + "; echo failed > " + shQuote(result.getFullPathName()) + "; fi");
    script.add("exec " + shQuote(appImage.getFullPathName()));
    return script.joinIntoString("\n") + "\n";
}

juce::File findPackageRoot(const juce::File& unpacked, const juce::String& exeName)
{
    if (unpacked.getChildFile(exeName).existsAsFile())
        return unpacked;
    for (const auto& child : unpacked.findChildFiles(juce::File::findDirectories, false))
    {
        if (child.getChildFile(exeName).existsAsFile())
            return child;
        for (const auto& grandChild : child.findChildFiles(juce::File::findDirectories, false))
            if (grandChild.getChildFile(exeName).existsAsFile())
                return grandChild;
    }
    return {};
}
} // namespace update
