#pragma once

#include <functional>
#include <optional>

#include <juce_core/juce_core.h>

/** Looking up the picture of an amp on TONE3000 (www.tone3000.com).

    Two ways lead to a picture:
    - a tone's public page, when it is known (the bundled catalogs name one per
      amp): its Open Graph preview picture, as any link preview would show it;
    - the TONE3000 API's tone search for everything else. The API only answers
      for a signed-in TONE3000 user, and signing in needs the app's publishable
      key (JAMFOUNDRY_TONE3000_CLIENT_ID, see clientId()).

    Everything here blocks on the network: worker threads only. */
namespace tone3000
{
struct Request
{
    juce::String url;
    juce::String formBody;   // not empty: POST as application/x-www-form-urlencoded
    juce::String bearer;     // not empty: Authorization header
    int maxBytes = 8 * 1024 * 1024;
};

struct Response
{
    int status = 0;          // 0: the server was not reached
    juce::MemoryBlock body;

    [[nodiscard]] bool reached() const noexcept { return status > 0; }
    [[nodiscard]] bool ok() const noexcept { return status >= 200 && status < 300; }
    /** The body as text; a multi-byte character cut off by maxBytes is dropped. */
    [[nodiscard]] juce::String text() const;
};

/** How requests are sent: the real client, or canned answers in tests. */
using Transport = std::function<Response(const Request&)>;

/** Sends requests one at a time; cancel() (any thread) aborts the one in flight. */
class HttpClient final
{
public:
    Response fetch(const Request&);
    void cancel();
    /** Makes a cancelled client usable again. */
    void reset() { cancelled = false; }
    [[nodiscard]] Transport transport() { return [this](const Request& request) { return fetch(request); }; }

private:
    juce::CriticalSection lock;
    juce::WebInputStream* current = nullptr;
    std::atomic<bool> cancelled { false };
};

/** A tone's picture and whom to credit for it. */
struct ToneImage
{
    juce::String imageUrl, title, creator, pageUrl;
};

/** True for the address of a tone's page: https://www.tone3000.com/tones/<name>-<number>. */
[[nodiscard]] bool isTonePageUrl(const juce::String& url);

/** Reads title, creator and preview picture from a tone page. No value when
    the page shows no picture of its own (TONE3000 then substitutes its logo). */
[[nodiscard]] std::optional<ToneImage> parseTonePage(const juce::String& html, const juce::String& pageUrl);

/** Search terms for a model name, most specific first: capture details such
    as "ESR0,007", "48k" or bracketed settings are dropped, then words from the end. */
[[nodiscard]] juce::StringArray searchQueries(const juce::String& modelName);

/** The API request for a tone search restricted to amps (with or without cabinet). */
[[nodiscard]] juce::String searchUrl(const juce::String& query);

/** The first search result with a picture; `response` is the API's JSON answer. */
[[nodiscard]] std::optional<ToneImage> pickSearchResult(const juce::var& response);

//==============================================================================
// Signing in (OAuth 2.0 device authorization, RFC 8628).

/** The app's TONE3000 publishable key: the environment variable
    JAMFOUNDRY_TONE3000_CLIENT_ID, else the value compiled in under the same
    name. Empty: signing in is not offered. */
[[nodiscard]] juce::String clientId();

struct Session
{
    juce::String accessToken, refreshToken;
    juce::int64 expiresAt = 0; // milliseconds since the epoch

    [[nodiscard]] bool signedIn() const noexcept { return refreshToken.isNotEmpty() || accessToken.isNotEmpty(); }
    [[nodiscard]] bool expired() const { return juce::Time::currentTimeMillis() > expiresAt - 30000; }
    [[nodiscard]] juce::var toJson() const;
    [[nodiscard]] static Session fromJson(const juce::var&);
    bool operator==(const Session&) const = default;
};

struct DeviceCode
{
    juce::String deviceCode, userCode, verificationUri, verificationUriComplete;
    int expiresIn = 600, interval = 5; // seconds
};

[[nodiscard]] std::optional<DeviceCode> requestDeviceCode(const Transport&, const juce::String& client, juce::String& error);

enum class TokenResult { granted, pending, slowDown, denied, expired, failed };
/** One poll of the token endpoint; on `granted` the session is filled in. */
[[nodiscard]] TokenResult pollDeviceToken(const Transport&, const juce::String& client, const juce::String& deviceCode, Session&, juce::String& error);

enum class RefreshResult { refreshed, signedOut, failed };
/** Exchanges the refresh token for a new access token; `signedOut` clears the session. */
[[nodiscard]] RefreshResult refresh(const Transport&, const juce::String& client, Session&);
} // namespace tone3000
