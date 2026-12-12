#include <cmath>
#include <deque>

#include <juce_core/juce_core.h>

#include "audio/setup/SetupLogic.h"
#include "audio/setup/SetupProbe.h"

namespace
{
using namespace setup;

std::vector<DriverDevices> windowsMachine(bool withAsio4All, bool withInterfaceDriver = true)
{
    const juce::StringArray outputs { "Lautsprecher (Realtek(R) Audio)", "Lautsprecher (2- Scarlett 2i2 USB)", "Kopfhoerer (WH-1000XM4 Hands-Free)" };
    const juce::StringArray inputs { "Mikrofon (Realtek(R) Audio)", "Analogue 1 + 2 (2- Scarlett 2i2 USB)" };
    std::vector<DriverDevices> drivers;
    for (const auto* type : { "Windows Audio", "Windows Audio (Exclusive Mode)", "Windows Audio (Low Latency Mode)" })
        drivers.push_back({ type, outputs, inputs, 0, 0 });
    juce::StringArray asio;
    if (withInterfaceDriver) asio.add("Focusrite USB ASIO");
    if (withAsio4All) asio.add("ASIO4ALL v2");
    if (! asio.isEmpty())
        drivers.push_back({ "ASIO", asio, asio, 0, 0 });
    return drivers;
}

const Interface* named(const std::vector<Interface>& interfaces, const juce::String& part)
{
    for (const auto& entry : interfaces)
        if (entry.name.containsIgnoreCase(part))
            return &entry;
    return nullptr;
}

Trial trial(const juce::String& type, int buffer, double ms, double load, int dropouts = 0)
{
    Trial t;
    t.candidate.type = type;
    t.candidate.output = "device";
    t.bufferSize = buffer;
    t.latencyMs = ms;
    t.peakLoad = load;
    t.dropouts = dropouts;
    t.opened = t.running = true;
    return t;
}

class SetupTests final : public juce::UnitTest
{
public:
    SetupTests() : UnitTest("Setup assistant", "Setup") {}

    void runTest() override
    {
        beginTest("Driver lists are grouped by hardware");
        {
            const auto interfaces = groupInterfaces(windowsMachine(true));
            expectEquals(static_cast<int>(interfaces.size()), 3);
            const auto* scarlett = named(interfaces, "Scarlett");
            const auto* onboard = named(interfaces, "Realtek");
            const auto* headset = named(interfaces, "WH-1000");
            expect(scarlett != nullptr && onboard != nullptr && headset != nullptr);
            if (scarlett == nullptr || onboard == nullptr || headset == nullptr)
                return;

            // The interface: its own ASIO driver first, then exclusive, low latency, shared.
            expectEquals(scarlett->name, juce::String("Scarlett 2i2 USB"));
            expect(scarlett->ownAsio);
            expectEquals(static_cast<int>(scarlett->candidates.size()), 4);
            expectEquals(scarlett->candidates[0].type, juce::String("ASIO"));
            expectEquals(scarlett->candidates[0].output, juce::String("Focusrite USB ASIO"));
            expect(! scarlett->candidates[0].generic);
            expectEquals(scarlett->candidates[1].type, juce::String("Windows Audio (Exclusive Mode)"));
            expectEquals(scarlett->candidates[1].input, juce::String("Analogue 1 + 2 (2- Scarlett 2i2 USB)"));
            expectEquals(scarlett->candidates[3].type, juce::String("Windows Audio"));
            expectEquals(scarlett->vendor.vendor, juce::String("Focusrite"));

            // Onboard sound has no driver of its own: the wrapper may drive it.
            expect(! onboard->ownAsio);
            expect(onboard->systemDefault);
            expectEquals(onboard->candidates[0].type, juce::String("ASIO"));
            expect(onboard->candidates[0].generic);
            expectEquals(onboard->candidates[1].input, juce::String("Mikrofon (Realtek(R) Audio)"));

            // Bluetooth is flagged, gets no wrapper and is never the first choice.
            expect(headset->bluetooth);
            expect(! headset->hasInput);
            for (const auto& candidate : headset->candidates)
                expect(candidate.type != "ASIO");
            expectEquals(interfaces[static_cast<size_t>(preferredIndex(interfaces))].name, juce::String("Scarlett 2i2 USB"));
        }

        beginTest("Without the maker's driver the interface is still preferred, wrappers are recognised");
        {
            const auto interfaces = groupInterfaces(windowsMachine(false, false));
            const auto* scarlett = named(interfaces, "Scarlett");
            expect(scarlett != nullptr && ! scarlett->ownAsio);
            expectEquals(interfaces[static_cast<size_t>(preferredIndex(interfaces))].name, juce::String("Scarlett 2i2 USB"));
            expect(isGenericAsio("ASIO4ALL v2"));
            expect(isGenericAsio("FlexASIO"));
            expect(isGenericAsio("Generic Low Latency ASIO Driver"));
            expect(! isGenericAsio("Focusrite USB ASIO"));
            expect(! isGenericAsio("Yamaha Steinberg USB ASIO"));
            expect(! vendorDriverPage("Lautsprecher (Realtek(R) Audio)").found());
            expectEquals(vendorDriverPage("UMC204HD 192k").vendor, juce::String("Behringer"));
        }

        beginTest("A wrapper driver's channel names tell which hardware it drives");
        {
            const juce::StringArray others { "Realtek(R) Audio", "NVIDIA High Definition Audio" };
            const juce::StringArray irig { "iRig HD X 1", "iRig HD X 2" }, onboard { "Realtek(R) Audio 1", "Realtek(R) Audio 2" };
            expect(wrapperRouting("iRig HD X", others, irig, irig, true) == WrapperRouting::target);
            // ASIO4ALL as installed: the onboard sound is switched on, the interface is not.
            expect(wrapperRouting("iRig HD X", others, onboard, onboard, true) == WrapperRouting::elsewhere);
            expect(wrapperRouting("iRig HD X", others, { "Realtek HD Audio output 1" }, { "Realtek HD Audio Mic input 1" }, true) == WrapperRouting::elsewhere);
            // Both switched on: the first channels are the onboard sound's.
            juce::StringArray both = onboard;
            both.addArray(irig);
            expect(wrapperRouting("iRig HD X", others, both, both, true) == WrapperRouting::elsewhere);
            // The interface plays, but its input is off.
            expect(wrapperRouting("iRig HD X", others, irig, onboard, true) == WrapperRouting::elsewhere);
            expect(wrapperRouting("iRig HD X", others, irig, {}, true) == WrapperRouting::elsewhere);
            expect(wrapperRouting("iRig HD X", others, irig, {}, false) == WrapperRouting::target);
            // Names that say nothing (FlexASIO) are no reason to leave the driver out.
            expect(wrapperRouting("iRig HD X", others, { "Output 0", "Output 1" }, { "Input 0", "Input 1" }, true) == WrapperRouting::unknown);
            expect(wrapperRouting("Scarlett 2i2 USB", others, irig, irig, true) == WrapperRouting::unknown);
        }

        beginTest("An ASIO driver without a matching endpoint is its own entry; Linux devices are listed as they are");
        {
            auto drivers = windowsMachine(false, false);
            drivers.push_back({ "ASIO", { "RME Fireface USB" }, { "RME Fireface USB" }, 0, 0 });
            const auto interfaces = groupInterfaces(drivers);
            const auto* rme = named(interfaces, "Fireface");
            expect(rme != nullptr && rme->ownAsio && rme->candidates.size() == 1);

            const auto linux = groupInterfaces({ { "ALSA", { "Scarlett 2i2 USB, USB Audio; Direct hardware device" }, { "Scarlett 2i2 USB, USB Audio; Direct hardware device" }, 0, 0 },
                                                 { "JACK", { "system" }, { "system" }, 0, 0 } });
            expectEquals(static_cast<int>(linux.size()), 2);
            expectEquals(linux[0].candidates[0].type, juce::String("ALSA"));
        }

        beginTest("Buffer sizes to try: 64 to 256, largest first, at most four");
        {
            const auto many = bufferSizesToTry({ 32, 64, 96, 128, 192, 256, 512, 1024 });
            expectEquals(static_cast<int>(many.size()), 4);
            expectEquals(many.front(), 256);
            expectEquals(many.back(), 64);
            expect(std::is_sorted(many.begin(), many.end(), std::greater<>()));
            expect(bufferSizesToTry({ 144, 192, 240, 480 }) == std::vector<int> { 240, 192, 144 });
            expect(bufferSizesToTry({ 480, 960 }) == std::vector<int> { 480 });
            expect(bufferSizesToTry({ 16, 32 }) == std::vector<int> { 32 });
            expect(bufferSizesToTry({}).empty());
        }

        beginTest("The fastest stable trial wins; little reserve moves one size up");
        {
            expectEquals(pickBest({}), -1);
            // 64 samples drop out: 128 is the fastest that holds.
            expectEquals(pickBest({ trial("ASIO", 256, 12.0, 0.2), trial("ASIO", 128, 7.0, 0.3), trial("ASIO", 64, 4.5, 0.5, 3) }), 1);
            // 64 holds, but with 70 % load: 128 keeps a reserve.
            expectEquals(pickBest({ trial("ASIO", 256, 12.0, 0.2), trial("ASIO", 128, 7.0, 0.35), trial("ASIO", 64, 4.5, 0.7) }), 1);
            // Relaxed load: the smallest stays.
            expectEquals(pickBest({ trial("ASIO", 128, 7.0, 0.2), trial("ASIO", 64, 4.5, 0.4) }), 1);
            // A faster driver of another kind beats a slower one.
            expectEquals(pickBest({ trial("Windows Audio (Exclusive Mode)", 144, 9.0, 0.2), trial("ASIO", 64, 4.5, 0.3) }), 1);
            // Nothing is clean: the one that drops out least.
            expectEquals(pickBest({ trial("ASIO", 256, 12.0, 0.9, 4), trial("ASIO", 128, 7.0, 0.95, 9) }), 0);
            Trial closed;
            closed.error = "busy";
            expectEquals(pickBest({ closed }), -1);
            expect(rate(6.0) == Rating::great && rate(14.0) == Rating::playable && rate(27.0) == Rating::slow);
        }

        beginTest("Known interfaces");
        expect(knownInterface("iRig HD X") == KnownInterface::irigHdX);
        expect(knownInterface("Lautsprecher (2- iRig HD X)") == KnownInterface::irigHdX);
        expect(knownInterface("IK Multimedia iRig HDX ASIO") == KnownInterface::irigHdX);
        expect(knownInterface("iRig HD 2") == KnownInterface::generic);
        expectEquals(vendorDriverPage("Lautsprecher (iRig HD X)").driver, juce::String("iRig ASIO Driver"));
        expect(vendorDriverPage("Lautsprecher (iRig HD X)").url.contains("faq/?id=1340"));
        expect(vendorDriverPage("iRig HD 2").driver.isEmpty() && vendorDriverPage("iRig HD 2").found());
        expect(knownInterface("Scarlett 2i2 USB") == KnownInterface::generic);

        beginTest("Loopback: the delay is found to the sample, quiet, inverted and noisy");
        for (const auto sampleRate : { 44100.0, 48000.0, 96000.0 })
        {
            const auto timing = loopbackTiming(sampleRate, 3);
            const auto burst = probeBurst(sampleRate);
            juce::Random random(7);
            for (const auto delay : { 0, 37, 278, 1203, 9000 })
            {
                std::vector<float> recording(static_cast<size_t>(timing.total));
                for (auto& sample : recording)
                    sample = 0.002f * (random.nextFloat() - 0.5f);
                for (int index = 0; index < timing.bursts; ++index)
                    for (size_t i = 0; i < burst.size(); ++i)
                        if (const auto at = static_cast<size_t>(timing.firstBurst + index * timing.interval + delay) + i; at < recording.size())
                            recording[at] -= 0.05f * burst[i];
                const auto result = findLoopbackDelay(recording.data(), timing.total, sampleRate, 3);
                expect(result.detected, "delay " + juce::String(delay) + " at " + juce::String(sampleRate));
                expectEquals(result.delaySamples, delay);
                expect(! result.disturbed(), "a quiet input is not a howl");

                // A feedback tone under the bursts: flagged, and the measurement still runs.
                auto howling = recording;
                for (size_t i = 0; i < howling.size(); ++i)
                    howling[i] += 0.03f * static_cast<float>(std::sin(juce::MathConstants<double>::twoPi * 2300.0 * static_cast<double>(i) / sampleRate));
                const auto flagged = findLoopbackDelay(howling.data(), timing.total, sampleRate, 3);
                expect(flagged.disturbed(), "howl flagged");
                expect(flagged.idleDb > -36.0 && flagged.idleDb < -30.0, "howl level " + juce::String(flagged.idleDb));
            }
            std::vector<float> noise(static_cast<size_t>(timing.total));
            for (auto& sample : noise)
                sample = 0.01f * (random.nextFloat() - 0.5f);
            expect(! findLoopbackDelay(noise.data(), timing.total, sampleRate, 3).detected, "noise only");
            std::vector<float> silence(static_cast<size_t>(timing.total), 0.0f);
            expect(! findLoopbackDelay(silence.data(), timing.total, sampleRate, 3).detected, "silence");
        }

        beginTest("The probe measures a cable through the audio callback at any block size");
        for (const auto block : { 64, 144, 480 })
        {
            constexpr int delay = 1331; // longer than a block: the input is read before the output is written
            Probe probe;
            probe.prepare(48000.0);
            probe.setMode(Probe::Mode::mute);
            std::deque<float> cable(static_cast<size_t>(delay), 0.0f);
            std::vector<float> in(static_cast<size_t>(block)), outLeft(static_cast<size_t>(block)), outRight(static_cast<size_t>(block)), mono(static_cast<size_t>(block));
            probe.startLoopback(3, 0.25f);
            float loudestWhileIdle = 0.0f;
            for (int callback = 0; callback < 2000 && ! probe.loopbackFinished(); ++callback)
            {
                for (int i = 0; i < block; ++i)
                {
                    in[static_cast<size_t>(i)] = cable.front();
                    cable.pop_front();
                }
                expect(probe.replacesInput());
                probe.fillInput(mono.data(), block);
                for (const auto sample : mono)
                    loudestWhileIdle = std::max(loudestWhileIdle, std::abs(sample));
                // The rig's own output must not reach the speakers during the measurement.
                std::fill(outLeft.begin(), outLeft.end(), 0.8f);
                std::fill(outRight.begin(), outRight.end(), 0.8f);
                const float* inputs[] { in.data() };
                float* outputs[] { outLeft.data(), outRight.data() };
                probe.finishOutput(inputs, 1, outputs, 2, block);
                for (int i = 0; i < block; ++i)
                {
                    expect(std::abs(outLeft[static_cast<size_t>(i)]) <= 0.26f);
                    cable.push_back(outLeft[static_cast<size_t>(i)]);
                }
            }
            expect(probe.loopbackFinished());
            expectEquals(loudestWhileIdle, 0.0f);
            const auto result = probe.loopbackResult();
            expect(result.detected, "block " + juce::String(block));
            expectEquals(result.delaySamples, delay);
        }

        beginTest("Muted modes silence the output, leaving them fades back in");
        {
            Probe probe;
            probe.prepare(48000.0);
            std::vector<float> out(480, 1.0f);
            float* outputs[] { out.data() };
            probe.setMode(Probe::Mode::load);
            probe.finishOutput(nullptr, 0, outputs, 1, 480);
            for (const auto sample : out)
                expectEquals(sample, 0.0f);
            probe.setMode(Probe::Mode::off);
            std::fill(out.begin(), out.end(), 1.0f);
            probe.finishOutput(nullptr, 0, outputs, 1, 480);
            expect(out.front() < 0.01f && out.back() > out.front() && out.back() < 0.1f, "a slow fade, not a jump");
            for (int block = 0; block < 100; ++block)
            {
                std::fill(out.begin(), out.end(), 1.0f);
                probe.finishOutput(nullptr, 0, outputs, 1, 480);
            }
            expectEquals(out.back(), 1.0f);
        }

        beginTest("Input level advice");
        {
            expect(judgeLevel(-80.0f) == Level::silent);
            expect(judgeLevel(-30.0f) == Level::low);
            expect(judgeLevel(-12.0f) == Level::good);
            expect(judgeLevel(-3.0f) == Level::hot);
            expect(judgeLevel(-0.2f) == Level::clipping);
        }
    }
};

SetupTests setupTests;
} // namespace
