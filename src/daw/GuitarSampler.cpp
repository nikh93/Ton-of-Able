#include "GuitarSampler.h"

#include <cmath>
#include <map>
#include <mutex>

#include <juce_audio_formats/juce_audio_formats.h>

#include "SampleKit.h"

namespace daw
{
namespace
{
std::mutex cacheLock;
std::map<juce::String, std::weak_ptr<const GuitarSampler::Data>>& cache()
{
    static std::map<juce::String, std::weak_ptr<const GuitarSampler::Data>> instances;
    return instances;
}

// Palm mute: the dull string takes over from the pick attack within
// muteBlendSeconds, then the note dies with the time constant muteDecaySeconds.
constexpr double muteBlendStart = 0.003, muteBlendSeconds = 0.02;
constexpr double muteDecayStart = 0.008, muteDecaySeconds = 0.04;
constexpr double muteLowPassHz = 420.0;
constexpr float muteLowGain = 1.5f;
// A humbucker rolls off above its resonance; the samples are a bridge single coil.
constexpr double humbuckerHz = 2000.0;
constexpr float retriggerSeconds = 0.005f;

// Four-point Hermite interpolation: re-pitched samples keep their highs.
float interpolate(const std::vector<float>& data, double position) noexcept
{
    const auto index = static_cast<size_t>(position);
    const auto t = static_cast<float>(position - static_cast<double>(index));
    const auto y0 = data[index > 0 ? index - 1 : 0], y1 = data[index], y2 = data[index + 1], y3 = data[index + 2];
    const auto c1 = 0.5f * (y2 - y0);
    const auto c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    const auto c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * t + c2) * t + c1) * t + y1;
}
} // namespace

GuitarSampler::Biquad GuitarSampler::Biquad::lowPass(double frequency, double rate) noexcept
{
    const auto w = juce::MathConstants<double>::twoPi * std::min(frequency, rate * 0.45) / rate;
    const auto alpha = std::sin(w) / juce::MathConstants<double>::sqrt2; // Butterworth
    const auto a0 = 1.0 + alpha;
    Biquad result;
    result.b0 = static_cast<float>((1.0 - std::cos(w)) * 0.5 / a0);
    result.b1 = static_cast<float>((1.0 - std::cos(w)) / a0);
    result.b2 = result.b0;
    result.a1 = static_cast<float>(-2.0 * std::cos(w) / a0);
    result.a2 = static_cast<float>((1.0 - alpha) / a0);
    return result;
}

const std::vector<GuitarSampler::BankInfo>& GuitarSampler::bundledBanks()
{
    static const std::vector<BankInfo> banks {
        // The guitar level suits amp models: a full three-string stroke peaks around -18 dBFS.
        { "fsbs-direct", "E-Gitarre (DI)", "FSBS-Direct/FSBS_Direct.sfz", 0.065f, 0.015f, true },
        { "picked-bass-yr", "E-Bass (Plektrum)", "Picked-Bass-YR/Picked_Bass_YR.sfz", 0.4f, 0.04f, false },
    };
    return banks;
}

const GuitarSampler::BankInfo* GuitarSampler::findBank(const juce::String& id)
{
    for (const auto& bank : bundledBanks())
        if (id == bank.id)
            return &bank;
    return nullptr;
}

juce::ValueTree GuitarSampler::settingsFor(const juce::String& bankId, int take, bool humbucker)
{
    juce::ValueTree settings("Instrument");
    settings.setProperty("type", "guitar", nullptr);
    settings.setProperty("bank", bankId, nullptr);
    settings.setProperty("take", take, nullptr);
    settings.setProperty("humbucker", humbucker, nullptr);
    return settings;
}

std::shared_ptr<GuitarSampler> GuitarSampler::load(const juce::File& banksDirectory, const juce::ValueTree& settings, juce::String& error)
{
    const auto* info = findBank(settings.getProperty("bank").toString());
    if (info == nullptr)
    {
        error = "Unbekannte Sample-Bank: " + settings.getProperty("bank").toString();
        return nullptr;
    }
    const auto sfz = banksDirectory.getChildFile(info->sfzFile);
    const auto key = sfz.getFullPathName();
    std::shared_ptr<const Data> shared;
    {
        std::lock_guard<std::mutex> lock(cacheLock);
        shared = cache()[key].lock();
    }
    if (shared == nullptr)
    {
        if (! sfz.existsAsFile())
        {
            error = "Sample-Bank fehlt: " + sfz.getFullPathName();
            return nullptr;
        }
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::map<int, Centre> centres;
        for (const auto& region : SampleKit::parseSfz(sfz.loadFileAsString()))
        {
            const auto file = sfz.getParentDirectory().getChildFile(region.sample);
            std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
            if (reader == nullptr || reader->lengthInSamples < 8)
            {
                error = "Sample fehlt oder ist nicht lesbar: " + file.getFullPathName();
                return nullptr;
            }
            const auto length = static_cast<int>(reader->lengthInSamples);
            juce::AudioBuffer<float> buffer(static_cast<int>(reader->numChannels), length);
            reader->read(&buffer, 0, length, 0, true, true);
            auto sample = std::make_shared<Sample>();
            sample->sampleRate = reader->sampleRate;
            sample->data.assign(static_cast<size_t>(length), 0.0f);
            for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
                for (int index = 0; index < length; ++index)
                    sample->data[static_cast<size_t>(index)] += buffer.getSample(channel, index) / static_cast<float>(buffer.getNumChannels());
            const auto centreKey = region.pitchKeycenter >= 0 ? region.pitchKeycenter : region.loKey;
            auto& centre = centres[centreKey];
            centre.key = centreKey;
            // A layer that stops below full velocity is the soft one.
            (region.hiVel < 127 ? centre.soft : centre.hard).push_back(sample);
        }
        auto loaded = std::make_shared<Data>();
        for (auto& [note, centre] : centres)
        {
            if (centre.hard.empty())
                centre.hard = centre.soft;
            loaded->centres.push_back(std::move(centre));
        }
        if (loaded->centres.empty())
        {
            error = "Sample-Bank ist leer: " + sfz.getFullPathName();
            return nullptr;
        }
        std::lock_guard<std::mutex> lock(cacheLock);
        cache()[key] = loaded;
        shared = loaded;
    }
    return std::shared_ptr<GuitarSampler>(new GuitarSampler(*info, sfz, shared, static_cast<int>(settings.getProperty("take", 0)),
                                                            static_cast<bool>(settings.getProperty("humbucker", true))));
}

GuitarSampler::GuitarSampler(const BankInfo& info, juce::File sfz, std::shared_ptr<const Data> source, int takeIndex, bool humbuckerVoicing)
    : bank(info), sfzFile(std::move(sfz)), data(std::move(source)), take(takeIndex), humbucker(humbuckerVoicing)
{
    lastChoice.fill(-1);
    random = 0x2545f491u + static_cast<juce::uint32>(take) * 0x9e3779b9u;
}

std::shared_ptr<TrackInstrument> GuitarSampler::createOfflineCopy() const
{
    return std::shared_ptr<GuitarSampler>(new GuitarSampler(bank, sfzFile, data, take, humbucker));
}

juce::String GuitarSampler::name() const
{
    return bank.name;
}

void GuitarSampler::prepare(double rate, int)
{
    sampleRate = rate > 0.0 ? rate : 48000.0;
    muteFilter = Biquad::lowPass(muteLowPassHz, sampleRate);
    pickup = Biquad::lowPass(humbuckerHz, sampleRate);
    muteDecay = static_cast<float>(std::exp(-1.0 / (muteDecaySeconds * sampleRate)));
    pickup1 = pickup2 = 0.0f;
    for (auto& voice : voices)
        voice = {};
}

float GuitarSampler::nextRandom() noexcept
{
    random = random * 1664525u + 1013904223u;
    return static_cast<float>(random >> 8) / static_cast<float>(1u << 24);
}

void GuitarSampler::release(Voice& voice, float seconds) noexcept
{
    if (voice.sample == nullptr)
        return;
    const auto step = 1.0f / std::max(1.0f, seconds * static_cast<float>(sampleRate));
    voice.fadeStep = std::max(voice.fadeStep, step);
}

void GuitarSampler::noteOn(int note, int velocity) noexcept
{
    if (! juce::isPositiveAndBelow(note, 128) || data == nullptr)
        return;
    const auto muted = velocity < palmMuteBelow;
    const auto level = 0.4f + 0.6f * static_cast<float>(muted ? velocity : velocity - palmMuteBelow) / 63.0f;
    const auto hard = level >= 0.72f;

    // The nearest sampled pitch; a bank with few takes borrows the semitones next to the note.
    struct Candidate { const Sample* sample; int centre; };
    std::array<Candidate, 16> candidates {};
    int count = 0;
    const Centre* nearest = nullptr;
    for (const auto& centre : data->centres)
        if (nearest == nullptr || std::abs(centre.key - note) < std::abs(nearest->key - note))
            nearest = &centre;
    const auto add = [&](const Centre& centre)
    {
        const auto& takes = hard || centre.soft.empty() ? centre.hard : centre.soft;
        for (const auto& sample : takes)
            if (count < static_cast<int>(candidates.size()))
                candidates[static_cast<size_t>(count++)] = { sample.get(), centre.key };
    };
    add(*nearest);
    if (count < 3)
        for (const auto& centre : data->centres)
            if (&centre != nearest && std::abs(centre.key - note) <= 1)
                add(centre);
    if (count == 0)
        return;
    auto choice = std::min(count - 1, static_cast<int>(nextRandom() * static_cast<float>(count)));
    if (count > 1 && choice == lastChoice[static_cast<size_t>(note)])
        choice = (choice + 1 + static_cast<int>(nextRandom() * static_cast<float>(count - 1))) % count;
    lastChoice[static_cast<size_t>(note)] = static_cast<juce::int8>(choice);
    const auto& chosen = candidates[static_cast<size_t>(choice)];

    // The string is struck again: what it played stops.
    Voice* target = nullptr;
    for (auto& voice : voices)
    {
        if (voice.sample != nullptr && voice.note == note)
            release(voice, retriggerSeconds);
        if (voice.sample == nullptr && target == nullptr)
            target = &voice;
    }
    if (target == nullptr)
    {
        target = &voices[0];
        for (auto& voice : voices)
            if (voice.order < target->order)
                target = &voice;
    }
    // Nobody frets or picks exactly alike twice: a few cents, a little level.
    const auto cents = (nextRandom() - 0.5f) * 6.0f + (muted ? 6.0f : 0.0f);
    *target = {};
    target->sample = chosen.sample;
    target->note = note;
    target->increment = std::pow(2.0, (static_cast<double>(note - chosen.centre) + cents / 100.0) / 12.0) * chosen.sample->sampleRate / sampleRate;
    target->gain = bank.gain * level * (1.0f + (nextRandom() - 0.5f) * 0.08f);
    target->muted = muted;
    target->order = ++clock;
}

void GuitarSampler::noteOff(int note) noexcept
{
    for (auto& voice : voices)
        if (voice.sample != nullptr && voice.note == note)
            release(voice, bank.releaseSeconds);
}

void GuitarSampler::render(const DrumEvent* events, int numEvents, float* left, float* right, int numSamples) noexcept
{
    DrumEvent previews[16];
    const auto previewCount = takePreviews(previews, 16);
    const auto apply = [this](const DrumEvent& event)
    {
        if (event.note == allNotesOffNote)
        {
            for (auto& voice : voices)
                release(voice, bank.releaseSeconds);
        }
        else if (event.velocity > 0)
            noteOn(event.note, event.velocity);
        else
            noteOff(event.note);
    };
    for (int index = 0; index < previewCount; ++index)
        apply(previews[index]);

    const auto blendStart = static_cast<int>(muteBlendStart * sampleRate);
    const auto blendStep = static_cast<float>(1.0 / (muteBlendSeconds * sampleRate));
    const auto decayStart = static_cast<int>(muteDecayStart * sampleRate);
    const auto filtered = humbucker && bank.pickupFilter;
    int next = 0;
    for (int sample = 0; sample < numSamples; ++sample)
    {
        for (; next < numEvents && events[next].offset <= sample; ++next)
            apply(events[next]);
        float sum = 0.0f;
        bool sounding = false;
        for (auto& voice : voices)
        {
            if (voice.sample == nullptr)
                continue;
            const auto& source = voice.sample->data;
            if (voice.position + 3.0 >= static_cast<double>(source.size()))
            {
                voice.sample = nullptr;
                continue;
            }
            sounding = true;
            auto value = interpolate(source, voice.position);
            voice.position += voice.increment;
            if (voice.muted)
            {
                const auto dull = muteFilter.process(value, voice.low1, voice.low2);
                const auto blend = juce::jlimit(0.0f, 1.0f, static_cast<float>(voice.age - blendStart) * blendStep);
                value = value * (1.0f - blend) + dull * blend * muteLowGain;
                if (voice.age > decayStart)
                    voice.envelope *= muteDecay;
                value *= voice.envelope;
            }
            ++voice.age;
            sum += value * voice.gain * voice.fade;
            voice.fade -= voice.fadeStep;
            if (voice.fade <= 0.0f || voice.envelope < 1.0e-4f)
                voice.sample = nullptr;
        }
        if (filtered)
        {
            sum = pickup.process(sum, pickup1, pickup2);
            // After the last note the filter rings out into subnormal numbers and would
            // stay there for good: an amp model behind it then costs several times as much.
            if (! sounding && std::abs(sum) < 1.0e-12f)
                sum = pickup1 = pickup2 = 0.0f;
        }
        left[sample] = sum;
        right[sample] = sum;
    }
}
} // namespace daw
