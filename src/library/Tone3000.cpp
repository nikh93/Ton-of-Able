#include "Tone3000.h"

namespace tone3000
{
namespace
{
constexpr auto site = "https://www.tone3000.com";
constexpr auto tokenEndpoint = "https://www.tone3000.com/api/v1/oauth/token";
constexpr auto deviceEndpoint = "https://www.tone3000.com/api/v1/oauth/device_authorization";

juce::String userAgent()
{
   #ifdef JAMFOUNDRY_VERSION
    return "JamFoundry/" JAMFOUNDRY_VERSION;
   #else
    return "JamFoundry";
   #endif
}

/** The few character references that occur in page titles and addresses. */
juce::String decodeEntities(juce::String text)
{
    if (! text.containsChar('&'))
        return text;
    juce::String out;
    for (int index = 0; index < text.length();)
    {
        const auto end = text[index] == '&' ? text.indexOfChar(index, ';') : -1;
        if (end > index && end - index <= 9)
        {
            const auto name = text.substring(index + 1, end);
            juce::juce_wchar character = 0;
            if (name == "amp") character = '&';
            else if (name == "quot") character = '"';
            else if (name == "apos") character = '\'';
            else if (name == "lt") character = '<';
            else if (name == "gt") character = '>';
            else if (name.startsWithIgnoreCase("#x")) character = static_cast<juce::juce_wchar>(name.substring(2).getHexValue32());
            else if (name.startsWithChar('#')) character = static_cast<juce::juce_wchar>(name.substring(1).getIntValue());
            if (character != 0)
            {
                out += juce::String::charToString(character);
                index = end + 1;
                continue;
            }
        }
        out += juce::String::charToString(text[index++]);
    }
    return out;
}

/** The content of <meta property="..." content="...">, whatever the order of the attributes. */
juce::String metaContent(const juce::String& html, const juce::String& property)
{
    const auto marker = "property=\"" + property + "\"";
    const auto at = html.indexOf(marker);
    if (at < 0)
        return {};
    const auto tagStart = html.substring(0, at).lastIndexOf("<meta");
    const auto tagEnd = html.indexOfChar(at, '>');
    if (tagStart < 0 || tagEnd < 0)
        return {};
    const auto tag = html.substring(tagStart, tagEnd);
    const auto content = tag.indexOf("content=\"");
    if (content < 0)
        return {};
    const auto valueStart = content + 9;
    const auto valueEnd = tag.indexOfChar(valueStart, '"');
    return valueEnd > valueStart ? decodeEntities(tag.substring(valueStart, valueEnd)) : juce::String();
}

juce::String form(std::initializer_list<std::pair<const char*, juce::String>> fields)
{
    juce::StringArray parts;
    for (const auto& [name, value] : fields)
        parts.add(juce::String(name) + "=" + juce::URL::addEscapeChars(value, true));
    return parts.joinIntoString("&");
}

bool fillSession(const juce::var& json, Session& session)
{
    const auto access = json.getProperty("access_token", {}).toString();
    if (access.isEmpty())
        return false;
    session.accessToken = access;
    if (const auto renewed = json.getProperty("refresh_token", {}).toString(); renewed.isNotEmpty())
        session.refreshToken = renewed;
    const auto seconds = juce::jmax(60, static_cast<int>(json.getProperty("expires_in", 3600)));
    session.expiresAt = juce::Time::currentTimeMillis() + static_cast<juce::int64>(seconds) * 1000;
    return true;
}

juce::String errorText(const Response& response)
{
    if (! response.reached())
        return "TONE3000 is not reachable.";
    const auto json = juce::JSON::parse(response.text());
    const auto description = json.getProperty("error_description", {}).toString();
    const auto error = json.getProperty("error", {}).toString();
    return description.isNotEmpty() ? description : error.isNotEmpty() ? error : "HTTP " + juce::String(response.status);
}
} // namespace

//==============================================================================
juce::String Response::text() const
{
    const auto* bytes = static_cast<const unsigned char*>(body.getData());
    auto size = static_cast<int>(body.getSize());
    // Step back over a UTF-8 sequence that the size limit cut in the middle.
    int tail = 0;
    while (tail < 3 && tail < size && (bytes[size - 1 - tail] & 0xc0) == 0x80)
        ++tail;
    if (tail < size)
    {
        const auto lead = bytes[size - 1 - tail];
        const auto expected = lead >= 0xf0 ? 3 : lead >= 0xe0 ? 2 : lead >= 0xc0 ? 1 : 0;
        if (expected != tail)
            size -= tail + (lead >= 0xc0 ? 1 : 0);
    }
    return juce::String::fromUTF8(static_cast<const char*>(body.getData()), size);
}

Response HttpClient::fetch(const Request& request)
{
    Response response;
    if (cancelled.load())
        return response;

    const auto post = request.formBody.isNotEmpty();
    auto url = juce::URL(request.url);
    if (post)
        url = url.withPOSTData(request.formBody);

    juce::String headers = "User-Agent: " + userAgent() + "\r\nAccept: */*";
    if (post)
        headers += "\r\nContent-Type: application/x-www-form-urlencoded";
    if (request.bearer.isNotEmpty())
        headers += "\r\nAuthorization: Bearer " + request.bearer;

    juce::WebInputStream stream(url, post);
    stream.withExtraHeaders(headers).withConnectionTimeout(15000).withNumRedirectsToFollow(5);
    {
        const juce::ScopedLock scope(lock);
        current = &stream;
    }
    if (stream.connect(nullptr) && ! stream.isError())
    {
        response.status = stream.getStatusCode();
        juce::HeapBlock<char> buffer(16384);
        while (! cancelled.load() && static_cast<int>(response.body.getSize()) < request.maxBytes && ! stream.isExhausted())
        {
            const auto read = stream.read(buffer, 16384);
            if (read <= 0)
                break;
            response.body.append(buffer, static_cast<size_t>(read));
        }
    }
    {
        const juce::ScopedLock scope(lock);
        current = nullptr;
    }
    if (cancelled.load())
        return {};
    return response;
}

void HttpClient::cancel()
{
    cancelled = true;
    const juce::ScopedLock scope(lock);
    if (current != nullptr)
        current->cancel();
}

//==============================================================================
bool isTonePageUrl(const juce::String& url)
{
    const auto prefix = juce::String(site) + "/tones/";
    if (! url.startsWith(prefix))
        return false;
    const auto name = url.substring(prefix.length());
    return name.isNotEmpty() && name.containsOnly("abcdefghijklmnopqrstuvwxyz0123456789-_");
}

std::optional<ToneImage> parseTonePage(const juce::String& html, const juce::String& pageUrl)
{
    ToneImage tone;
    tone.imageUrl = metaContent(html, "og:image");
    // Tones without a picture show the site's logo in previews: that is no picture of the amp.
    if (! tone.imageUrl.startsWith("https://") || tone.imageUrl.startsWith(site) || tone.imageUrl.contains("og-logo"))
        return {};

    tone.pageUrl = pageUrl;
    tone.title = metaContent(html, "og:title").trim();
    // "Fender Twin Reverb NAM Profiles by @gloo": the creator is named in short titles ...
    if (const auto by = tone.title.lastIndexOf(" by @"); by > 0)
    {
        tone.creator = tone.title.substring(by + 4).trim();
        tone.title = tone.title.substring(0, by).trim();
    }
    for (const auto* suffix : { " NAM Profiles", " NAM Captures", " IR's", " IRs" })
        if (tone.title.endsWithIgnoreCase(suffix))
            tone.title = tone.title.dropLastCharacters(static_cast<int>(juce::String(suffix).length())).trim();
    // ... and otherwise in the description: "Check out Mad Hatter Amp Lab's neural amp capture ...".
    if (tone.creator.isEmpty())
    {
        const auto description = metaContent(html, "og:description");
        if (description.startsWith("Check out "))
            if (const auto end = description.indexOf("'s "); end > 10 && end < 80)
                tone.creator = description.substring(10, end).trim();
    }
    return tone;
}

juce::StringArray searchQueries(const juce::String& modelName)
{
    // Bracketed parts are capture settings ("[Mesa 2x12]", "(48k)"), not the amp's name.
    juce::String plain;
    int depth = 0;
    for (const auto character : modelName)
    {
        if (character == '[' || character == '(')
            ++depth;
        else if (character == ']' || character == ')')
            depth = juce::jmax(0, depth - 1);
        else if (depth == 0)
            plain += juce::String::charToString(character == '_' ? ' ' : character);
    }

    juce::StringArray words;
    words.addTokens(plain, " \t-+&/|", {});
    words.removeEmptyStrings();
    for (int index = words.size(); --index >= 0;)
    {
        const auto word = words[index].toLowerCase();
        const auto digits = word.retainCharacters("0123456789").length();
        const auto technical = word.containsAnyOf("@=,#") || word.startsWith("esr") || word == "nam" || word == "normalized"
                            || word == "di" || word == "capture" || word == "std" || word == "lite" || word == "feather" || word == "nano"
                            || (word.endsWithChar('k') && digits == word.length() - 1 && digits > 0)   // 48k
                            || (word.endsWith("db") && digits > 0)                                     // 6dB
                            || (digits > 0 && word.containsChar('.'));                                 // 0.0146
        if (technical || word.length() < 2)
            words.remove(index);
    }
    while (words.size() > 5)
        words.remove(words.size() - 1);

    juce::StringArray queries;
    for (const auto count : { words.size(), 3, 2 })
        if (count >= 1 && count <= words.size())
        {
            juce::StringArray part(words);
            part.removeRange(count, part.size() - count);
            const auto query = part.joinIntoString(" ");
            // Two short words ("JZ 50") say too little to pick a picture by.
            if (query.length() >= 5)
                queries.addIfNotAlreadyThere(query);
        }
    return queries;
}

juce::String searchUrl(const juce::String& query)
{
    return juce::String(site) + "/api/v1/tones/search?query=" + juce::URL::addEscapeChars(query, true)
         + "&page=1&page_size=10&gears=amp_amp-cab";
}

std::optional<ToneImage> pickSearchResult(const juce::var& response)
{
    const auto* tones = response.getProperty("data", {}).getArray();
    if (tones == nullptr)
        return {};
    for (const auto& entry : *tones)
    {
        const auto* images = entry.getProperty("images", {}).getArray();
        if (images == nullptr)
            continue;
        for (const auto& image : *images)
        {
            const auto url = image.toString();
            if (! url.startsWith("https://"))
                continue;
            ToneImage tone;
            tone.imageUrl = url;
            tone.title = entry.getProperty("title", {}).toString();
            tone.pageUrl = entry.getProperty("url", {}).toString();
            if (! tone.pageUrl.startsWith("https://"))
                tone.pageUrl = {};
            if (const auto user = entry.getProperty("user", {}).getProperty("username", {}).toString(); user.isNotEmpty())
                tone.creator = "@" + user;
            return tone;
        }
    }
    return {};
}

//==============================================================================
juce::String clientId()
{
    if (const auto fromEnvironment = juce::SystemStats::getEnvironmentVariable("JAMFOUNDRY_TONE3000_CLIENT_ID", {}).trim(); fromEnvironment.isNotEmpty())
        return fromEnvironment;
   #ifdef JAMFOUNDRY_TONE3000_CLIENT_ID
    return juce::String(JAMFOUNDRY_TONE3000_CLIENT_ID).trim();
   #else
    return {};
   #endif
}

juce::var Session::toJson() const
{
    auto* object = new juce::DynamicObject();
    object->setProperty("access_token", accessToken);
    object->setProperty("refresh_token", refreshToken);
    object->setProperty("expires_at", expiresAt);
    return juce::var(object);
}

Session Session::fromJson(const juce::var& json)
{
    Session session;
    session.accessToken = json.getProperty("access_token", {}).toString();
    session.refreshToken = json.getProperty("refresh_token", {}).toString();
    session.expiresAt = static_cast<juce::int64>(json.getProperty("expires_at", 0));
    return session;
}

std::optional<DeviceCode> requestDeviceCode(const Transport& send, const juce::String& client, juce::String& error)
{
    Request request;
    request.url = deviceEndpoint;
    request.formBody = form({ { "client_id", client } });
    const auto response = send(request);
    const auto json = juce::JSON::parse(response.text());
    DeviceCode code;
    code.deviceCode = json.getProperty("device_code", {}).toString();
    code.userCode = json.getProperty("user_code", {}).toString();
    code.verificationUri = json.getProperty("verification_uri", {}).toString();
    code.verificationUriComplete = json.getProperty("verification_uri_complete", {}).toString();
    code.expiresIn = juce::jlimit(30, 3600, static_cast<int>(json.getProperty("expires_in", 600)));
    code.interval = juce::jlimit(1, 60, static_cast<int>(json.getProperty("interval", 5)));
    // Only TONE3000's own pages are opened in the browser.
    const auto trusted = [](const juce::String& address) { return address.startsWith(juce::String(site) + "/"); };
    if (! response.ok() || code.deviceCode.isEmpty() || code.userCode.isEmpty() || ! trusted(code.verificationUri))
    {
        error = errorText(response);
        return {};
    }
    if (! trusted(code.verificationUriComplete))
        code.verificationUriComplete = code.verificationUri;
    return code;
}

TokenResult pollDeviceToken(const Transport& send, const juce::String& client, const juce::String& deviceCode, Session& session, juce::String& error)
{
    Request request;
    request.url = tokenEndpoint;
    request.formBody = form({ { "grant_type", "urn:ietf:params:oauth:grant-type:device_code" }, { "device_code", deviceCode }, { "client_id", client } });
    const auto response = send(request);
    const auto json = juce::JSON::parse(response.text());
    if (response.ok() && fillSession(json, session))
        return TokenResult::granted;
    const auto code = json.getProperty("error", {}).toString();
    if (code == "authorization_pending") return TokenResult::pending;
    if (code == "slow_down") return TokenResult::slowDown;
    if (code == "access_denied") return TokenResult::denied;
    if (code == "expired_token") return TokenResult::expired;
    // A dropped connection while waiting is no reason to give up: the next poll may get through.
    if (! response.reached())
        return TokenResult::pending;
    error = errorText(response);
    return TokenResult::failed;
}

RefreshResult refresh(const Transport& send, const juce::String& client, Session& session)
{
    if (session.refreshToken.isEmpty() || client.isEmpty())
    {
        session = {};
        return RefreshResult::signedOut;
    }
    Request request;
    request.url = tokenEndpoint;
    request.formBody = form({ { "grant_type", "refresh_token" }, { "refresh_token", session.refreshToken }, { "client_id", client } });
    const auto response = send(request);
    const auto json = juce::JSON::parse(response.text());
    if (response.ok() && fillSession(json, session))
        return RefreshResult::refreshed;
    if (response.status == 400 || response.status == 401)
    {
        // The refresh token is no longer valid: the user has to sign in again.
        session = {};
        return RefreshResult::signedOut;
    }
    return RefreshResult::failed;
}
} // namespace tone3000
