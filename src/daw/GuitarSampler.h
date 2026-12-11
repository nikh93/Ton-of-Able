#pragma once

#include <array>
#include <memory>
#include <vector>

#include "Drums.h"

namespace daw
{
/** A sampled electric guitar or bass for MIDI tracks, played the way the
    instrument is: the guitar bank is a dry DI recording, meant to run through
    an amp model and a cabinet in the track's effect chain.

    - Notes between the sampled pitches are the nearest sample, re-pitched.
    - Velocity below palmMuteBelow is a palm-muted stroke (the highs die within
      milliseconds, the note within a tenth of a second), above it an open one.
    - Round robins: the same note never plays the same sample twice in a row;
      banks with one sample per pitch borrow the neighbouring semitones.
    - A note-on stops a sounding note of the same pitch (the string is struck
      again), a note-off damps it.

    The decoded samples are shared between all tracks using the same bank. */
class GuitarSampler final : public TrackInstrument
{
public:
    static constexpr int palmMuteBelow = 64;

    struct BankInfo
    {
        const char* id;
        const char* name;
        const char* sfzFile;
        float gain;            // level of a full stroke on one string
        float releaseSeconds;  // how fast a note-off damps the string
        bool pickupFilter;     // offer the humbucker voicing (guitar)
    };
    [[nodiscard]] static const std::vector<BankInfo>& bundledBanks();
    [[nodiscard]] static const BankInfo* findBank(const juce::String& id);
    [[nodiscard]] static juce::String guitarBankId() { return "fsbs-direct"; }
    [[nodiscard]] static juce::String bassBankId() { return "picked-bass-yr"; }
    /** Instrument settings for a bank. take: tracks that double each other use
        different takes and so never pick the same samples in the same order.
        humbucker: roll off the highs of the single-coil samples (guitar bank only). */
    [[nodiscard]] static juce::ValueTree settingsFor(const juce::String& bankId, int take = 0, bool humbucker = true);

    /** Loads the bank named in the settings; null (and error) if the SFZ or a sample is missing. */
    [[nodiscard]] static std::shared_ptr<GuitarSampler> load(const juce::File& banksDirectory, const juce::ValueTree& settings, juce::String& error);

    void prepare(double sampleRate, int maximumBlockSize) override;
    void render(const DrumEvent* events, int numEvents, float* left, float* right, int numSamples) noexcept override;
    [[nodiscard]] std::shared_ptr<TrackInstrument> createOfflineCopy() const override;
    [[nodiscard]] juce::String name() const override;

    struct Sample
    {
        std::vector<float> data; // mono
        double sampleRate = 48000.0;
    };
    /** One sampled pitch: its takes, struck hard and soft (soft may be empty). */
    struct Centre
    {
        int key = 60;
        std::vector<std::shared_ptr<const Sample>> hard, soft;
    };
    struct Data
    {
        std::vector<Centre> centres; // sorted by key
    };

private:
    GuitarSampler(const BankInfo&, juce::File sfz, std::shared_ptr<const Data>, int take, bool humbucker);

    struct Voice
    {
        const Sample* sample = nullptr;
        int note = -1;
        double position = 0.0, increment = 1.0;
        float gain = 0.0f;
        bool muted = false;
        int age = 0;                 // samples since the stroke
        float envelope = 1.0f;       // palm mute decay
        float low1 = 0.0f, low2 = 0.0f; // palm mute low-pass state
        float fade = 1.0f, fadeStep = 0.0f; // release
        juce::uint32 order = 0;
    };
    struct Biquad
    {
        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
        static Biquad lowPass(double frequency, double sampleRate) noexcept;
        float process(float in, float& z1, float& z2) const noexcept
        {
            const auto out = b0 * in + z1;
            z1 = b1 * in - a1 * out + z2;
            z2 = b2 * in - a2 * out;
            return out;
        }
    };

    void noteOn(int note, int velocity) noexcept;
    void noteOff(int note) noexcept;
    void release(Voice&, float seconds) noexcept;
    [[nodiscard]] float nextRandom() noexcept;

    const BankInfo& bank;
    juce::File sfzFile;
    std::shared_ptr<const Data> data;
    int take = 0;
    bool humbucker = true;
    double sampleRate = 48000.0;
    std::array<Voice, 24> voices;
    std::array<juce::int8, 128> lastChoice;
    juce::uint32 clock = 0;
    juce::uint32 random = 0;
    Biquad muteFilter, pickup;
    float pickup1 = 0.0f, pickup2 = 0.0f;
    float muteDecay = 0.999f;
};
} // namespace daw
