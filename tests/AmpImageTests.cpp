#include <map>

#include <juce_core/juce_core.h>
#include <juce_graphics/juce_graphics.h>

#include "library/AmpImageFetcher.h"
#include "library/AmpImageStore.h"
#include "library/CuratedAmpLibrary.h"
#include "library/Tone3000.h"

namespace
{
juce::String utf8(const char* text) { return juce::String(juce::CharPointer_UTF8(text)); }

/** The head of a tone page as TONE3000 serves it (shortened). */
juce::String tonePage(const juce::String& title, const juce::String& description, const juce::String& image)
{
    return "<!DOCTYPE html><html><head><meta charSet=\"utf-8\"/><title>" + title + "</title>"
           "<meta property=\"og:title\" content=\"" + title + "\"/>"
           "<meta property=\"og:description\" content=\"" + description + "\"/>"
           "<meta property=\"og:site_name\" content=\"TONE3000\"/>"
           "<meta property=\"og:image\" content=\"" + image + "\"/>"
           "<meta property=\"og:type\" content=\"music.playlist\"/></head><body></body></html>";
}

juce::MemoryBlock encodedPicture(int width, int height, bool png = true)
{
    juce::Image image(juce::Image::RGB, width, height, true);
    {
        juce::Graphics g(image);
        g.fillAll(juce::Colours::darkorange);
        g.setColour(juce::Colours::black);
        g.fillRect(width / 4, height / 4, width / 2, height / 2);
    }
    juce::MemoryBlock data;
    juce::MemoryOutputStream stream(data, false);
    if (png)
        juce::PNGImageFormat().writeImageToStream(image, stream);
    else
        juce::JPEGImageFormat().writeImageToStream(image, stream);
    stream.flush();
    return data;
}

tone3000::Response textResponse(int status, const juce::String& text)
{
    tone3000::Response response;
    response.status = status;
    response.body.append(text.toRawUTF8(), text.getNumBytesAsUTF8());
    return response;
}

/** Canned answers by address; everything asked is written down. */
struct FakeSite
{
    std::map<juce::String, std::vector<tone3000::Response>> answers; // several: one per call, the last one repeats
    juce::StringArray asked, bearers, bodies;

    tone3000::Transport transport()
    {
        return [this](const tone3000::Request& request)
        {
            asked.add(request.url);
            bearers.add(request.bearer);
            bodies.add(request.formBody);
            const auto found = answers.find(request.url);
            if (found == answers.end() || found->second.empty())
                return textResponse(404, "not found");
            auto response = found->second.front();
            if (found->second.size() > 1)
                found->second.erase(found->second.begin());
            return response;
        };
    }
};

const auto noPause = [](int) { return true; };

class AmpImageTests final : public juce::UnitTest
{
public:
    AmpImageTests() : UnitTest("Amp pictures", "JamFoundry") {}

    void runTest() override
    {
        store();
        pages();
        search();
        lookups();
        pictures();
        signIn();
        catalog();
    }

private:
    void store()
    {
        const auto folder = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("jamfoundry-amp-images-" + juce::Uuid().toString());
        const auto picture = encodedPicture(64, 48, false);

        beginTest("A found picture and a miss survive a restart");
        {
            AmpImageStore images(folder);
            images.load();
            expect(images.find("amp/fender-twin-reverb") == nullptr);
            AmpImageRecord details;
            details.title = "FENDER TWIN REVERB 1965";
            details.creator = "@analog";
            details.pageUrl = "https://www.tone3000.com/tones/fender-twin-reverb-1965-71910";
            expect(images.setFound("amp/fender-twin-reverb", picture, "jpg", details));
            images.setNotFound("amp/ksr-ceres");
            expectEquals(images.count(AmpImageRecord::State::found), 1);
            expectEquals(images.count(AmpImageRecord::State::notFound), 1);
        }
        {
            AmpImageStore images(folder);
            images.load();
            const auto* found = images.find("amp/fender-twin-reverb");
            expect(found != nullptr && found->state == AmpImageRecord::State::found);
            if (found != nullptr)
            {
                expectEquals(found->creator, juce::String("@analog"));
                expectEquals(found->pageUrl, juce::String("https://www.tone3000.com/tones/fender-twin-reverb-1965-71910"));
                expect(! found->fromUser);
            }
            expect(images.imageFile("amp/fender-twin-reverb").existsAsFile());
            expectEquals(images.imageFile("amp/fender-twin-reverb").getSize(), static_cast<juce::int64>(picture.getSize()));
            const auto* missing = images.find("amp/ksr-ceres");
            expect(missing != nullptr && missing->state == AmpImageRecord::State::notFound, "the miss is remembered");
            expect(! images.imageFile("amp/ksr-ceres").existsAsFile());

            beginTest("Searching again forgets only the misses");
            expectEquals(images.forgetNotFound(), 1);
            expect(images.find("amp/ksr-ceres") == nullptr);
            expect(images.find("amp/fender-twin-reverb") != nullptr);
            expectEquals(images.forgetNotFound(), 0);

            beginTest("A picture deleted by hand counts as never looked up");
            images.imageFile("amp/fender-twin-reverb").deleteFile();
            expect(images.find("amp/fender-twin-reverb") == nullptr);
            expectEquals(images.count(AmpImageRecord::State::found), 0);

            beginTest("A new picture replaces the old file; removing deletes it");
            AmpImageRecord own;
            own.fromUser = true;
            expect(images.setFound("model/my amp", picture, "jpg", own));
            const auto first = images.imageFile("model/my amp");
            expect(images.setFound("model/my amp", encodedPicture(32, 32), "png", own));
            const auto second = images.imageFile("model/my amp");
            expect(second.existsAsFile() && ! first.existsAsFile());
            expect(images.find("model/my amp")->fromUser);
            images.setNotFound("model/my amp");
            expect(! second.existsAsFile());
            images.remove("model/my amp");
            expect(images.find("model/my amp") == nullptr);
        }

        beginTest("Keys");
        expectEquals(AmpImageStore::keyForAmp("vox-ac15"), juce::String("amp/vox-ac15"));
        expectEquals(AmpImageStore::keyForModelFile(juce::File::getCurrentWorkingDirectory().getChildFile("My JCM800 Lead.nam")), juce::String("model/my jcm800 lead"));
        {
            // Keys that differ only in characters a file name cannot hold must not share a file.
            AmpImageStore images(folder);
            expect(images.setFound("model/amp?", picture, "jpg", {}));
            expect(images.setFound("model/amp*", picture, "jpg", {}));
            expect(images.imageFile("model/amp?") != images.imageFile("model/amp*"));
        }
        folder.deleteRecursively();
    }

    void pages()
    {
        beginTest("Tone page addresses");
        expect(tone3000::isTonePageUrl("https://www.tone3000.com/tones/fender-twin-reverb-1965-71910"));
        expect(! tone3000::isTonePageUrl("https://www.tone3000.com/search?q=twin"));
        expect(! tone3000::isTonePageUrl("https://www.tone3000.com/tones/"));
        expect(! tone3000::isTonePageUrl("https://example.com/tones/fender-twin-reverb-1965-71910"));
        expect(! tone3000::isTonePageUrl("https://www.tone3000.com/tones/x?redirect=https://example.com"));
        expect(! tone3000::isTonePageUrl({}));

        beginTest("A tone page gives picture, title and creator");
        {
            const auto url = juce::String("https://www.tone3000.com/tones/fender-twin-reverb-94676");
            const auto tone = tone3000::parseTonePage(tonePage("Fender Twin Reverb NAM Profiles by @gloo", "Check out gloo&#x27;s neural amp capture",
                                                               "https://assets.tone3000.com/zp9f7ndmzfh.jpg"), url);
            expect(tone.has_value());
            if (tone)
            {
                expectEquals(tone->imageUrl, juce::String("https://assets.tone3000.com/zp9f7ndmzfh.jpg"));
                expectEquals(tone->title, juce::String("Fender Twin Reverb"));
                expectEquals(tone->creator, juce::String("@gloo"));
                expectEquals(tone->pageUrl, url);
            }
        }
        beginTest("Long titles name the creator in the description");
        {
            const auto tone = tone3000::parseTonePage(tonePage("Mesa 90s Dual Rectifier RI - Red Modern FULL RIG NAM Profiles",
                                                               "Check out Mad Hatter Amp Lab&#x27;s neural amp + cab capture for guitar: A full rig &amp; more",
                                                               "https://assets.tone3000.com/vb3z2gtyav.jpg"), "https://www.tone3000.com/tones/x-1");
            expect(tone.has_value());
            if (tone)
            {
                expectEquals(tone->title, juce::String("Mesa 90s Dual Rectifier RI - Red Modern FULL RIG"));
                expectEquals(tone->creator, juce::String("Mad Hatter Amp Lab"));
            }
        }
        beginTest("The site's logo is no picture of the amp");
        expect(! tone3000::parseTonePage(tonePage("KSR CERES NAM Profiles by @jz", "Check out jz&#x27;s capture", "https://www.tone3000.com/og-logo-ham.jpg"),
                                         "https://www.tone3000.com/tones/ksr-ceres-97"));
        expect(! tone3000::parseTonePage("<html><head><title>Nothing</title></head></html>", "https://www.tone3000.com/tones/x-1"));
        expect(! tone3000::parseTonePage(tonePage("T", "D", "http://assets.tone3000.com/plain-http.jpg"), "https://www.tone3000.com/tones/x-1"));

        beginTest("A page cut in the middle of a character still reads");
        {
            auto response = textResponse(200, utf8("Vox AC30 – Top Boost ä"));
            response.body.setSize(response.body.getSize() - 1); // half of the "ä"
            expectEquals(response.text(), utf8("Vox AC30 – Top Boost "));
            expectEquals(textResponse(200, utf8("größer")).text(), utf8("größer"));
            expectEquals(textResponse(200, {}).text(), juce::String());
        }
    }

    void search()
    {
        beginTest("Search terms leave out capture details");
        expectEquals(tone3000::searchQueries("Phillipe P Bug333-Crunch-DT-ESR0,0133").joinIntoString("|"),
                     juce::String("Phillipe Bug333 Crunch DT|Phillipe Bug333 Crunch|Phillipe Bug333"));
        expectEquals(tone3000::searchQueries("Tudor N [Mesa 2x12] Input@HI_Dep@6 ESR_0.0146_normalized-6dB").joinIntoString("|"), juce::String("Tudor"));
        expectEquals(tone3000::searchQueries("JCM800 2203 (48k) Gain 7").joinIntoString("|"), juce::String("JCM800 2203 Gain|JCM800 2203"));
        expectEquals(tone3000::searchQueries("HIWATT DR103").joinIntoString("|"), juce::String("HIWATT DR103"));
        expect(tone3000::searchQueries("A1").isEmpty(), "too little to search for");
        expect(tone3000::searchQueries({}).isEmpty());

        beginTest("The search asks for amps only and escapes the terms");
        expectEquals(tone3000::searchUrl("Vox AC30 & Top/Boost"),
                     juce::String("https://www.tone3000.com/api/v1/tones/search?query=Vox%20AC30%20%26%20Top%2FBoost&page=1&page_size=10&gears=amp_amp-cab"));

        beginTest("The first result with a picture is taken");
        {
            const auto answer = juce::JSON::parse(R"({"data":[
                {"id":1,"title":"No picture","images":null,"url":"https://www.tone3000.com/tones/a-1","user":{"username":"one"}},
                {"id":2,"title":"Empty","images":[],"url":"https://www.tone3000.com/tones/b-2","user":{"username":"two"}},
                {"id":3,"title":"JCM800 2203","images":["https://assets.tone3000.com/abc.jpg","https://assets.tone3000.com/def.jpg"],
                 "url":"https://www.tone3000.com/tones/jcm800-2203-3","user":{"username":"three","display_name":null}},
                {"id":4,"title":"Later","images":["https://assets.tone3000.com/zzz.jpg"],"url":"https://www.tone3000.com/tones/d-4","user":{"username":"four"}}
              ],"page":1,"page_size":10,"total":4,"total_pages":1})");
            const auto tone = tone3000::pickSearchResult(answer);
            expect(tone.has_value());
            if (tone)
            {
                expectEquals(tone->imageUrl, juce::String("https://assets.tone3000.com/abc.jpg"));
                expectEquals(tone->title, juce::String("JCM800 2203"));
                expectEquals(tone->creator, juce::String("@three"));
                expectEquals(tone->pageUrl, juce::String("https://www.tone3000.com/tones/jcm800-2203-3"));
            }
            expect(! tone3000::pickSearchResult(juce::JSON::parse(R"({"data":[],"total":0})")));
            expect(! tone3000::pickSearchResult(juce::JSON::parse(R"({"error":"Missing or invalid Authorization header"})")));
            expect(! tone3000::pickSearchResult({}));
        }
    }

    void lookups()
    {
        using Outcome = AmpImageFetcher::Outcome;
        const juce::String page = "https://www.tone3000.com/tones/vox-ac15c1-96602", image = "https://assets.tone3000.com/mlvb5yb294d.jpg";
        const AmpImageFetcher::Job known { "amp/vox-ac15", "Vox AC15", page };
        const AmpImageFetcher::Job unknown { "model/my jcm800", "My JCM800 2203", {} };
        tone3000::Session nobody;

        beginTest("A known page leads to the picture without signing in");
        {
            FakeSite site;
            site.answers[page] = { textResponse(200, tonePage("Vox AC15C1 NAM Profiles by @metalforge", "Check out metalforge&#x27;s capture", image)) };
            tone3000::Response picture;
            picture.status = 200;
            picture.body = encodedPicture(2000, 1000);
            site.answers[image] = { picture };
            const auto result = AmpImageFetcher::lookUp(known, site.transport(), {}, nobody, noPause);
            expect(result.outcome == Outcome::found);
            expectEquals(result.key, juce::String("amp/vox-ac15"));
            expectEquals(result.tone.creator, juce::String("@metalforge"));
            expectEquals(result.tone.pageUrl, page);
            expectEquals(site.asked.joinIntoString("|"), page + "|" + image);
            const auto stored = juce::ImageFileFormat::loadFrom(result.jpeg.getData(), result.jpeg.getSize());
            expect(stored.isValid());
            expectEquals(stored.getWidth(), 1400);
            expectEquals(stored.getHeight(), 700);
        }

        beginTest("A page without a picture is a miss; nothing known needs the account");
        {
            FakeSite site;
            site.answers[page] = { textResponse(200, tonePage("Vox AC15 NAM Profiles by @x", "Check out x&#x27;s capture", "https://www.tone3000.com/og-logo-ham.jpg")) };
            expect(AmpImageFetcher::lookUp(known, site.transport(), {}, nobody, noPause).outcome == Outcome::notFound);
            expectEquals(site.asked.size(), 1);
            FakeSite untouched;
            expect(AmpImageFetcher::lookUp(unknown, untouched.transport(), {}, nobody, noPause).outcome == Outcome::needsAccount);
            expect(AmpImageFetcher::lookUp(unknown, untouched.transport(), "key", nobody, noPause).outcome == Outcome::needsAccount);
            expectEquals(untouched.asked.size(), 0, "no request without a page or an account");
        }

        beginTest("No connection and \"slow down\" are not misses");
        {
            FakeSite offline;
            offline.answers[page] = { tone3000::Response {} };
            expect(AmpImageFetcher::lookUp(known, offline.transport(), {}, nobody, noPause).outcome == Outcome::unreachable);
            FakeSite busy;
            busy.answers[page] = { textResponse(429, "slow down") };
            expect(AmpImageFetcher::lookUp(known, busy.transport(), {}, nobody, noPause).outcome == Outcome::unreachable);
            FakeSite broken;
            broken.answers[page] = { textResponse(200, tonePage("Vox AC15", "Check out x&#x27;s capture", image)) };
            broken.answers[image] = { textResponse(503, "unavailable") };
            expect(AmpImageFetcher::lookUp(known, broken.transport(), {}, nobody, noPause).outcome == Outcome::unreachable);
            FakeSite gone;
            gone.answers[page] = { textResponse(200, tonePage("Vox AC15", "Check out x&#x27;s capture", image)) };
            gone.answers[image] = { textResponse(200, "<html>not a picture</html>") };
            expect(AmpImageFetcher::lookUp(known, gone.transport(), {}, nobody, noPause).outcome == Outcome::notFound);
            // Giving up in a pause (the app closes) leaves the amp open as well.
            FakeSite stopped;
            stopped.answers[page] = { textResponse(200, tonePage("Vox AC15", "Check out x&#x27;s capture", image)) };
            expect(AmpImageFetcher::lookUp(known, stopped.transport(), {}, nobody, [](int) { return false; }).outcome == Outcome::unreachable);
        }

        const juce::String first = tone3000::searchUrl("My JCM800 2203"), second = tone3000::searchUrl("My JCM800");
        const juce::String token = "https://www.tone3000.com/api/v1/oauth/token";
        const auto hit = juce::String(R"({"data":[{"title":"Marshall JCM800","images":[")") + image + R"("],"url":"https://www.tone3000.com/tones/jcm800-9","user":{"username":"amp"}}]})";
        tone3000::Response picture;
        picture.status = 200;
        picture.body = encodedPicture(200, 100, false);

        beginTest("Signed in, the search finds a model, with shorter terms if needed");
        {
            FakeSite site;
            site.answers[first] = { textResponse(200, R"({"data":[]})") };
            site.answers[second] = { textResponse(200, hit) };
            site.answers[image] = { picture };
            tone3000::Session session { "access", "refresh", juce::Time::currentTimeMillis() + 3600000 };
            const auto result = AmpImageFetcher::lookUp(unknown, site.transport(), "key", session, noPause);
            expect(result.outcome == Outcome::found);
            expectEquals(result.tone.creator, juce::String("@amp"));
            expectEquals(site.asked.joinIntoString("|"), first + "|" + second + "|" + image);
            expectEquals(site.bearers[0], juce::String("access"));
            expectEquals(site.bearers[2], juce::String(), "the picture is fetched without the token");

            FakeSite nothing;
            nothing.answers[first] = { textResponse(200, R"({"data":[]})") };
            nothing.answers[second] = { textResponse(200, R"({"data":[]})") };
            expect(AmpImageFetcher::lookUp(unknown, nothing.transport(), "key", session, noPause).outcome == Outcome::notFound);
        }

        beginTest("An expired or rejected token is renewed once");
        {
            FakeSite site;
            site.answers[token] = { textResponse(200, R"({"access_token":"fresh","refresh_token":"next","token_type":"bearer","expires_in":3600})") };
            site.answers[first] = { textResponse(200, hit) };
            site.answers[image] = { picture };
            tone3000::Session session { "old", "refresh", 1 };
            expect(AmpImageFetcher::lookUp(unknown, site.transport(), "key", session, noPause).outcome == Outcome::found);
            expectEquals(site.asked[0], token);
            expect(site.bodies[0].contains("grant_type=refresh_token") && site.bodies[0].contains("refresh_token=refresh") && site.bodies[0].contains("client_id=key"));
            expectEquals(site.bearers[1], juce::String("fresh"));
            expectEquals(session.accessToken, juce::String("fresh"));
            expectEquals(session.refreshToken, juce::String("next"));
            expect(! session.expired());

            FakeSite rejected;
            rejected.answers[first] = { textResponse(401, R"({"error":"invalid token"})"), textResponse(200, hit) };
            rejected.answers[token] = { textResponse(200, R"({"access_token":"fresh","expires_in":3600})") };
            rejected.answers[image] = { picture };
            tone3000::Session valid { "revoked", "refresh", juce::Time::currentTimeMillis() + 3600000 };
            expect(AmpImageFetcher::lookUp(unknown, rejected.transport(), "key", valid, noPause).outcome == Outcome::found);
            expectEquals(rejected.asked.joinIntoString("|"), first + "|" + token + "|" + first + "|" + image);
            expectEquals(valid.refreshToken, juce::String("refresh"), "kept when the answer brings no new one");
        }

        beginTest("A dead sign-in ends the session; a rate limit does not count as a miss");
        {
            FakeSite site;
            site.answers[token] = { textResponse(400, R"({"error":"invalid_grant"})") };
            tone3000::Session session { "old", "refresh", 1 };
            expect(AmpImageFetcher::lookUp(unknown, site.transport(), "key", session, noPause).outcome == Outcome::needsAccount);
            expect(! session.signedIn());

            FakeSite limited;
            limited.answers[first] = { textResponse(429, R"({"error":"rate limited"})") };
            tone3000::Session valid { "access", "refresh", juce::Time::currentTimeMillis() + 3600000 };
            expect(AmpImageFetcher::lookUp(unknown, limited.transport(), "key", valid, noPause).outcome == Outcome::unreachable);
            expect(valid.signedIn());
        }

        beginTest("With an account, a page without a picture falls back to the search");
        {
            FakeSite site;
            site.answers[page] = { textResponse(200, tonePage("Vox AC15", "Check out x&#x27;s capture", "https://www.tone3000.com/og-logo-ham.jpg")) };
            site.answers[tone3000::searchUrl("Vox AC15")] = { textResponse(200, hit) };
            site.answers[image] = { picture };
            tone3000::Session session { "access", "refresh", juce::Time::currentTimeMillis() + 3600000 };
            expect(AmpImageFetcher::lookUp(known, site.transport(), "key", session, noPause).outcome == Outcome::found);
        }
    }

    void pictures()
    {
        beginTest("Pictures are stored as JPEG of at most 1400 pixels");
        {
            const auto tall = AmpImageFetcher::prepareImage(encodedPicture(1000, 3000));
            expect(tall.has_value());
            if (tall)
            {
                const auto image = juce::ImageFileFormat::loadFrom(tall->getData(), tall->getSize());
                expectEquals(image.getWidth(), 467);
                expectEquals(image.getHeight(), 1400);
                expect(juce::JPEGImageFormat().canUnderstand(*std::make_unique<juce::MemoryInputStream>(*tall, false)));
            }
            const auto small = AmpImageFetcher::prepareImage(encodedPicture(400, 300, false));
            expect(small.has_value());
            if (small)
                expectEquals(juce::ImageFileFormat::loadFrom(small->getData(), small->getSize()).getWidth(), 400, "never enlarged");
        }
        beginTest("What is no picture is refused");
        {
            juce::MemoryBlock text("<html>error</html>", 18);
            expect(! AmpImageFetcher::prepareImage(text));
            expect(! AmpImageFetcher::prepareImage({}));
            expect(! AmpImageFetcher::prepareImage(encodedPicture(4, 4)), "a tracking pixel is no amp");
        }
    }

    void signIn()
    {
        const juce::String device = "https://www.tone3000.com/api/v1/oauth/device_authorization", token = "https://www.tone3000.com/api/v1/oauth/token";
        juce::String error;

        beginTest("The device code comes with TONE3000's own activation page");
        {
            FakeSite site;
            site.answers[device] = { textResponse(200, R"({"device_code":"secret","user_code":"BCDF-GHJK","verification_uri":"https://www.tone3000.com/activate",
                "verification_uri_complete":"https://www.tone3000.com/activate?user_code=BCDF-GHJK","expires_in":600,"interval":5})") };
            const auto code = tone3000::requestDeviceCode(site.transport(), "pk_test", error);
            expect(code.has_value());
            if (code)
            {
                expectEquals(code->userCode, juce::String("BCDF-GHJK"));
                expectEquals(code->deviceCode, juce::String("secret"));
                expectEquals(code->verificationUriComplete, juce::String("https://www.tone3000.com/activate?user_code=BCDF-GHJK"));
                expectEquals(code->interval, 5);
            }
            expectEquals(site.bodies[0], juce::String("client_id=pk_test"));

            FakeSite foreign;
            foreign.answers[device] = { textResponse(200, R"({"device_code":"secret","user_code":"BCDF-GHJK","verification_uri":"https://evil.example/activate","expires_in":600,"interval":5})") };
            expect(! tone3000::requestDeviceCode(foreign.transport(), "pk_test", error), "only tone3000.com is opened in the browser");

            FakeSite unknownKey;
            unknownKey.answers[device] = { textResponse(400, R"({"error":"invalid_client","error_description":"client_id is not a known publishable key"})") };
            expect(! tone3000::requestDeviceCode(unknownKey.transport(), "wrong", error));
            expectEquals(error, juce::String("client_id is not a known publishable key"));
        }

        beginTest("Polling: waiting, slowing down, granted, refused");
        {
            FakeSite site;
            site.answers[token] = { textResponse(400, R"({"error":"authorization_pending"})"), textResponse(400, R"({"error":"slow_down"})"),
                                    textResponse(200, R"({"access_token":"a","refresh_token":"r","token_type":"bearer","expires_in":3600,"scope":"read"})") };
            tone3000::Session session;
            expect(tone3000::pollDeviceToken(site.transport(), "pk_test", "secret", session, error) == tone3000::TokenResult::pending);
            expect(tone3000::pollDeviceToken(site.transport(), "pk_test", "secret", session, error) == tone3000::TokenResult::slowDown);
            expect(! session.signedIn());
            expect(tone3000::pollDeviceToken(site.transport(), "pk_test", "secret", session, error) == tone3000::TokenResult::granted);
            expect(session.signedIn() && ! session.expired());
            expectEquals(session.refreshToken, juce::String("r"));
            expect(site.bodies[0].contains("grant_type=urn%3Aietf%3Aparams%3Aoauth%3Agrant-type%3Adevice_code") && site.bodies[0].contains("device_code=secret"));

            FakeSite refused;
            refused.answers[token] = { textResponse(400, R"({"error":"access_denied"})") };
            expect(tone3000::pollDeviceToken(refused.transport(), "pk_test", "secret", session, error) == tone3000::TokenResult::denied);
            FakeSite late;
            late.answers[token] = { textResponse(400, R"({"error":"expired_token"})") };
            expect(tone3000::pollDeviceToken(late.transport(), "pk_test", "secret", session, error) == tone3000::TokenResult::expired);
            FakeSite offline;
            offline.answers[token] = { tone3000::Response {} };
            expect(tone3000::pollDeviceToken(offline.transport(), "pk_test", "secret", session, error) == tone3000::TokenResult::pending, "a dropped poll is tried again");
        }

        beginTest("The session survives being written to disk");
        {
            const tone3000::Session session { "access", "refresh", 1234567890123 };
            expect(tone3000::Session::fromJson(juce::JSON::parse(juce::JSON::toString(session.toJson()))) == session);
            expect(! tone3000::Session::fromJson({}).signedIn());
            tone3000::Session offline { "access", "refresh", 1 };
            FakeSite nobody;
            nobody.answers["https://www.tone3000.com/api/v1/oauth/token"] = { tone3000::Response {} };
            expect(tone3000::refresh(nobody.transport(), "pk_test", offline) == tone3000::RefreshResult::failed);
            expect(offline.signedIn(), "no connection does not sign anyone out");
        }
    }

    void catalog()
    {
        beginTest("The bundled catalog names tone pages for its amps");
        const auto resources = juce::File(JAMFOUNDRY_RESOURCES_DIR);
        CuratedAmpLibrary library;
        juce::String error;
        expect(library.load(resources.getChildFile("defaults/curated_catalog.json"), &error), error);
        int withPage = 0;
        juce::StringArray amps;
        for (const auto& model : library.models())
            amps.addIfNotAlreadyThere(model.ampId);
        for (const auto& amp : amps)
            if (const auto page = library.imagePage(amp); page.isNotEmpty())
            {
                expect(tone3000::isTonePageUrl(page), amp + ": " + page);
                ++withPage;
            }
        expect(withPage >= 15, juce::String(withPage) + " of " + juce::String(amps.size()) + " amps have a page");
        // An entry of "ampImages" wins; otherwise the page the capture itself comes from.
        expectEquals(library.imagePage("fender-twin-reverb"), juce::String("https://www.tone3000.com/tones/fender-twin-reverb-1965-71910"));
        expectEquals(library.imagePage("vox-ac30-1964"), juce::String("https://www.tone3000.com/tones/1964-vox-ac30-top-boost-super-twin-edge-of-breakup-a2-82521"));
        expectEquals(library.imagePage("no-such-amp"), juce::String());
    }
};

AmpImageTests ampImageTests;
} // namespace
