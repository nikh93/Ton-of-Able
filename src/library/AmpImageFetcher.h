#pragma once

#include <deque>
#include <vector>

#include <juce_events/juce_events.h>
#include <juce_graphics/juce_graphics.h>

#include "Tone3000.h"

/** Looks up amp pictures on TONE3000 in the background, one amp after the
    other with a pause between requests. Results arrive on the message thread.

    Create, use and destroy it on the message thread. */
class AmpImageFetcher final : private juce::Thread, private juce::AsyncUpdater
{
public:
    struct Job
    {
        juce::String key;      // AmpImageStore key
        juce::String name;     // the amp's name, searched for when no page is known
        juce::String pageUrl;  // the tone's page on TONE3000, if known
    };

    enum class Outcome
    {
        found,
        notFound,       // TONE3000 answered and has no picture: remembered, not asked again
        needsAccount,   // only a search could find it, and nobody is signed in
        unreachable     // no connection, or TONE3000 asked to slow down: tried again on the next start
    };

    struct Result
    {
        juce::String key;
        Outcome outcome = Outcome::notFound;
        juce::MemoryBlock jpeg;     // found: the picture, ready to store
        tone3000::ToneImage tone;   // found: title, creator and page
    };

    std::function<void(const Result&)> onResult;
    /** The access token was renewed (or the sign-in has ended). */
    std::function<void(const tone3000::Session&)> onSessionChanged;

    AmpImageFetcher();
    ~AmpImageFetcher() override;

    /** The publishable key and the signed-in user, for the search. */
    void setAccount(const juce::String& clientId, const tone3000::Session&);
    /** Queues lookups; amps that are already waiting are not queued twice. */
    void add(const std::vector<Job>&);
    [[nodiscard]] bool isPending(const juce::String& key) const;
    [[nodiscard]] int pendingCount() const;

    /** One complete lookup. `pause` waits between requests and returns false to give up. */
    [[nodiscard]] static Result lookUp(const Job&, const tone3000::Transport&, const juce::String& clientId, tone3000::Session&,
                                       const std::function<bool(int milliseconds)>& pause);

    /** Decodes a downloaded or chosen picture and encodes it for the store:
        a JPEG of at most 1400 pixels. No value if it is not a picture. */
    [[nodiscard]] static std::optional<juce::MemoryBlock> prepareImage(const juce::MemoryBlock& encoded);

private:
    void run() override;
    void handleAsyncUpdate() override;

    tone3000::HttpClient http;
    mutable juce::CriticalSection lock;
    std::deque<Job> jobs;
    juce::String activeKey;
    std::vector<Result> finished;
    juce::String client;
    tone3000::Session session;
    bool sessionChanged = false;
};

/** Signs the user in to TONE3000 without a redirect: the app shows a short
    code, the user confirms it on tone3000.com, and the app polls until then. */
class Tone3000SignIn final : private juce::Thread, private juce::AsyncUpdater
{
public:
    enum class State { idle, starting, waitingForUser, signedIn, failed };

    /** Called on the message thread whenever state() changes. */
    std::function<void()> onChange;

    Tone3000SignIn();
    ~Tone3000SignIn() override;

    void start(const juce::String& clientId);
    void cancel();

    [[nodiscard]] State state() const;
    [[nodiscard]] tone3000::DeviceCode code() const;
    [[nodiscard]] tone3000::Session session() const;
    [[nodiscard]] juce::String error() const;

private:
    void run() override;
    void handleAsyncUpdate() override;
    void set(State);

    tone3000::HttpClient http;
    mutable juce::CriticalSection lock;
    juce::String client;
    State current = State::idle;
    tone3000::DeviceCode deviceCode;
    tone3000::Session granted;
    juce::String problem;
};
