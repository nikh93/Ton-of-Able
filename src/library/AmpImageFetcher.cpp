#include "AmpImageFetcher.h"

namespace
{
// A human clicking through pages, not a crawler: one request, then a breath.
constexpr int pauseBetweenRequestsMs = 700;
constexpr int pageBytes = 160 * 1024; // the preview tags sit in the first few kilobytes of a tone page

/** The server did not answer usefully, but that says nothing about the amp. */
bool temporary(const tone3000::Response& response)
{
    return ! response.reached() || response.status == 429 || response.status >= 500;
}
} // namespace

AmpImageFetcher::AmpImageFetcher() : juce::Thread("Amp pictures") {}

AmpImageFetcher::~AmpImageFetcher()
{
    cancelPendingUpdate();
    signalThreadShouldExit();
    http.cancel();
    notify();
    stopThread(20000);
}

void AmpImageFetcher::setAccount(const juce::String& clientId, const tone3000::Session& signedIn)
{
    const juce::ScopedLock scope(lock);
    client = clientId;
    session = signedIn;
    sessionChanged = false;
}

void AmpImageFetcher::add(const std::vector<Job>& added)
{
    {
        const juce::ScopedLock scope(lock);
        for (const auto& job : added)
        {
            const auto queued = job.key == activeKey
                             || std::any_of(jobs.begin(), jobs.end(), [&job](const Job& other) { return other.key == job.key; });
            if (job.key.isNotEmpty() && ! queued)
                jobs.push_back(job);
        }
        if (jobs.empty())
            return;
    }
    if (! isThreadRunning())
        startThread(juce::Thread::Priority::background);
    notify();
}

bool AmpImageFetcher::isPending(const juce::String& key) const
{
    const juce::ScopedLock scope(lock);
    return key == activeKey || std::any_of(jobs.begin(), jobs.end(), [&key](const Job& job) { return job.key == key; });
}

int AmpImageFetcher::pendingCount() const
{
    const juce::ScopedLock scope(lock);
    return static_cast<int>(jobs.size()) + (activeKey.isNotEmpty() ? 1 : 0);
}

void AmpImageFetcher::run()
{
    const auto pause = [this](int milliseconds) { wait(milliseconds); return ! threadShouldExit(); };
    while (! threadShouldExit())
    {
        Job job;
        juce::String clientId;
        tone3000::Session signedIn;
        auto idle = false;
        {
            const juce::ScopedLock scope(lock);
            idle = jobs.empty();
            if (! idle)
            {
                job = jobs.front();
                jobs.pop_front();
                activeKey = job.key;
                clientId = client;
                signedIn = session;
            }
        }
        if (idle)
        {
            wait(-1); // until add() or the destructor
            continue;
        }
        const auto before = signedIn;
        auto result = lookUp(job, http.transport(), clientId, signedIn, pause);
        if (threadShouldExit())
            break;
        {
            const juce::ScopedLock scope(lock);
            if (! (signedIn == before))
            {
                session = signedIn;
                sessionChanged = true;
            }
            const auto offline = result.outcome == Outcome::unreachable;
            finished.push_back(std::move(result));
            // Without a connection the remaining amps wait for the next start instead of timing out one by one.
            if (offline)
                for (; ! jobs.empty(); jobs.pop_front())
                    finished.push_back({ jobs.front().key, Outcome::unreachable, {}, {} });
            activeKey.clear();
        }
        triggerAsyncUpdate();
        if (! pause(pauseBetweenRequestsMs))
            break;
    }
    const juce::ScopedLock scope(lock);
    activeKey.clear();
}

void AmpImageFetcher::handleAsyncUpdate()
{
    std::vector<Result> results;
    std::optional<tone3000::Session> changed;
    {
        const juce::ScopedLock scope(lock);
        results.swap(finished);
        if (std::exchange(sessionChanged, false))
            changed = session;
    }
    if (changed && onSessionChanged)
        onSessionChanged(*changed);
    if (onResult)
        for (const auto& result : results)
            onResult(result);
}

AmpImageFetcher::Result AmpImageFetcher::lookUp(const Job& job, const tone3000::Transport& send, const juce::String& clientId,
                                                tone3000::Session& session, const std::function<bool(int)>& pause)
{
    Result result;
    result.key = job.key;
    const auto give = [&result](Outcome outcome) { result.outcome = outcome; return result; };

    std::optional<tone3000::ToneImage> tone;
    const auto pageKnown = tone3000::isTonePageUrl(job.pageUrl);
    if (pageKnown)
    {
        tone3000::Request request;
        request.url = job.pageUrl;
        request.maxBytes = pageBytes;
        const auto page = send(request);
        if (temporary(page))
            return give(Outcome::unreachable);
        if (page.ok())
            tone = tone3000::parseTonePage(page.text(), job.pageUrl);
        if (! pause(pauseBetweenRequestsMs))
            return give(Outcome::unreachable);
    }

    if (! tone)
    {
        // Everything else needs the search, and the search needs a signed-in user.
        if (clientId.isEmpty() || ! session.signedIn())
            return give(pageKnown ? Outcome::notFound : Outcome::needsAccount);

        for (const auto& query : tone3000::searchQueries(job.name))
        {
            tone3000::Response answer;
            for (int attempt = 0; attempt < 2; ++attempt)
            {
                if (session.expired() || attempt == 1)
                    switch (tone3000::refresh(send, clientId, session))
                    {
                        case tone3000::RefreshResult::refreshed: break;
                        case tone3000::RefreshResult::signedOut: return give(Outcome::needsAccount);
                        case tone3000::RefreshResult::failed: return give(Outcome::unreachable);
                    }
                tone3000::Request request;
                request.url = tone3000::searchUrl(query);
                request.bearer = session.accessToken;
                request.maxBytes = 1024 * 1024;
                answer = send(request);
                if (answer.status != 401)
                    break;
            }
            if (answer.status == 401)
                return give(Outcome::needsAccount);
            if (temporary(answer))
                return give(Outcome::unreachable);
            if (answer.ok())
                tone = tone3000::pickSearchResult(juce::JSON::parse(answer.text()));
            if (! pause(pauseBetweenRequestsMs))
                return give(Outcome::unreachable);
            if (tone)
                break;
        }
        if (! tone)
            return give(Outcome::notFound);
    }

    tone3000::Request request;
    request.url = tone->imageUrl;
    const auto picture = send(request);
    if (temporary(picture))
        return give(Outcome::unreachable);
    if (picture.ok())
        if (auto prepared = prepareImage(picture.body))
        {
            result.jpeg = std::move(*prepared);
            result.tone = *tone;
            return give(Outcome::found);
        }
    return give(Outcome::notFound);
}

std::optional<juce::MemoryBlock> AmpImageFetcher::prepareImage(const juce::MemoryBlock& encoded)
{
    auto image = juce::ImageFileFormat::loadFrom(encoded.getData(), encoded.getSize());
    if (! image.isValid() || image.getWidth() < 16 || image.getHeight() < 16)
        return {};

    constexpr int longestSide = 1400;
    const auto scale = juce::jmin(1.0, static_cast<double>(longestSide) / juce::jmax(image.getWidth(), image.getHeight()));
    const auto width = juce::jmax(1, juce::roundToInt(image.getWidth() * scale));
    const auto height = juce::jmax(1, juce::roundToInt(image.getHeight() * scale));

    // JPEG has no transparency: logos with a clear background go onto black.
    juce::Image flat(juce::Image::RGB, width, height, false);
    {
        juce::Graphics g(flat);
        g.fillAll(juce::Colours::black);
        g.setImageResamplingQuality(juce::Graphics::highResamplingQuality);
        g.drawImage(image, juce::Rectangle<float>(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height)));
    }
    juce::MemoryBlock jpeg;
    {
        juce::MemoryOutputStream stream(jpeg, false);
        juce::JPEGImageFormat format;
        format.setQuality(0.88f);
        if (! format.writeImageToStream(flat, stream))
            return {};
    }
    return jpeg;
}

//==============================================================================
Tone3000SignIn::Tone3000SignIn() : juce::Thread("TONE3000 sign-in") {}

Tone3000SignIn::~Tone3000SignIn()
{
    cancelPendingUpdate();
    cancel();
}

void Tone3000SignIn::start(const juce::String& clientId)
{
    cancel();
    {
        const juce::ScopedLock scope(lock);
        client = clientId;
        current = State::starting;
        deviceCode = {};
        granted = {};
        problem.clear();
    }
    http.reset();
    startThread(juce::Thread::Priority::low);
}

void Tone3000SignIn::cancel()
{
    signalThreadShouldExit();
    http.cancel();
    notify();
    stopThread(20000);
    const juce::ScopedLock scope(lock);
    if (current == State::starting || current == State::waitingForUser)
        current = State::idle;
}

Tone3000SignIn::State Tone3000SignIn::state() const { const juce::ScopedLock scope(lock); return current; }
tone3000::DeviceCode Tone3000SignIn::code() const { const juce::ScopedLock scope(lock); return deviceCode; }
tone3000::Session Tone3000SignIn::session() const { const juce::ScopedLock scope(lock); return granted; }
juce::String Tone3000SignIn::error() const { const juce::ScopedLock scope(lock); return problem; }

void Tone3000SignIn::set(State next)
{
    {
        const juce::ScopedLock scope(lock);
        current = next;
    }
    triggerAsyncUpdate();
}

void Tone3000SignIn::handleAsyncUpdate()
{
    if (onChange)
        onChange();
}

void Tone3000SignIn::run()
{
    juce::String clientId;
    {
        const juce::ScopedLock scope(lock);
        clientId = client;
    }
    juce::String error;
    const auto code = tone3000::requestDeviceCode(http.transport(), clientId, error);
    if (threadShouldExit())
        return;
    if (! code)
    {
        const juce::ScopedLock scope(lock);
        problem = error;
        current = State::failed;
        triggerAsyncUpdate();
        return;
    }
    {
        const juce::ScopedLock scope(lock);
        deviceCode = *code;
    }
    set(State::waitingForUser);

    auto interval = code->interval;
    const auto deadline = juce::Time::getMillisecondCounter() + static_cast<juce::uint32>(code->expiresIn) * 1000u;
    while (! threadShouldExit())
    {
        wait(interval * 1000);
        if (threadShouldExit())
            return;
        tone3000::Session session;
        const auto result = tone3000::pollDeviceToken(http.transport(), clientId, code->deviceCode, session, error);
        if (threadShouldExit())
            return;
        if (result == tone3000::TokenResult::pending && juce::Time::getMillisecondCounter() < deadline)
            continue;
        if (result == tone3000::TokenResult::slowDown)
        {
            interval += 5;
            continue;
        }
        const juce::ScopedLock scope(lock);
        if (result == tone3000::TokenResult::granted)
        {
            granted = session;
            current = State::signedIn;
        }
        else
        {
            problem = result == tone3000::TokenResult::denied ? "denied"
                    : result == tone3000::TokenResult::failed ? error : "expired";
            current = State::failed;
        }
        triggerAsyncUpdate();
        return;
    }
}
