#pragma once

#include <array>
#include <atomic>
#include <memory>
#include <vector>

#include "Drums.h"

namespace daw
{
/** A tonewheel organ with rotary speaker for MIDI tracks: the sound core of
    setBfree (third_party/setBfree, GPL-2.0-or-later) - tone generator with
    nine drawbars, percussion and key click, scanner vibrato, tube overdrive
    and the rotary speaker.

    - Keys know no force. The velocity of a note is the organist's other hand
      and foot instead: a note softer than softBelowVelocity pulls the soft
      registration (Settings::soft, with the swell pedal eased off), a louder
      one the full registration (Settings::drawbars) - for all keys, as on the
      instrument. With Rotary::byVelocity a note of at least fastFromVelocity
      also turns the rotary speaker to fast, a softer one to slow; horn and
      drum then take their time to speed up and slow down.
    - Drawbars, percussion, vibrato and rotary speaker can be changed while
      the organ sounds (change); another overdrive needs a new instrument.
    - The 61 keys of the upper manual are the MIDI notes 36 ... 96; notes
      outside are played an octave (or more) nearer.
    - The core works in fragments of 128 samples: a note starts at the next
      fragment, at most 2.7 ms (48 kHz) after its time. */
class Organ final : public TrackInstrument
{
public:
    static constexpr int softBelowVelocity = 64, fastFromVelocity = 96;

    enum class Rotary { byVelocity, stop, slow, fast };
    struct Settings
    {
        // 16', 5 1/3', 8', 4', 2 2/3', 2', 1 3/5', 1 1/3', 1'; each 0 ... 8.
        std::array<int, 9> drawbars { 8, 8, 8, 8, 0, 0, 0, 0, 0 }; // the full registration: loud keys, the chorus
        std::array<int, 9> soft { 8, 8, 8, 0, 0, 0, 0, 0, 0 };     // the soft registration: soft keys, the verse
        int percussion = 0;           // 0 off, 2 second harmonic, 3 third harmonic
        bool percussionSoft = false;
        bool percussionFast = true;
        int vibrato = 0;              // 0 off, then V1, C1, V2, C2, V3, C3
        Rotary rotary = Rotary::byVelocity;
        int drive = 0;                // 0 clean, 1 overdriven, 2 hot
        bool operator==(const Settings&) const = default;
    };
    struct Preset
    {
        const char* id;
        const char* name;
        Settings settings;
    };
    [[nodiscard]] static const std::vector<Preset>& presets();
    [[nodiscard]] static juce::String rockPresetId() { return "rock"; }
    /** Instrument settings of a preset (the first one if the id is unknown). */
    [[nodiscard]] static juce::ValueTree settingsFor(const juce::String& presetId);
    [[nodiscard]] static juce::ValueTree settingsFor(const Settings&, const juce::String& presetId = {});
    [[nodiscard]] static Settings settingsFrom(const juce::ValueTree&);
    /** The preset with exactly these settings, or empty. */
    [[nodiscard]] static juce::String presetIdOf(const Settings&);
    /** "888000000". */
    [[nodiscard]] static juce::String drawbarText(const std::array<int, 9>& drawbars);
    /** "88 8000 000", as organists write it. */
    [[nodiscard]] static juce::String drawbarLabel(const std::array<int, 9>& drawbars);

    explicit Organ(const juce::ValueTree& settings);
    ~Organ() override;

    void prepare(double sampleRate, int maximumBlockSize) override;
    void render(const DrumEvent* events, int numEvents, float* left, float* right, int numSamples) noexcept override;
    [[nodiscard]] std::shared_ptr<TrackInstrument> createOfflineCopy() const override;
    [[nodiscard]] juce::String name() const override;
    [[nodiscard]] juce::ValueTree currentSettings() override { return tree.createCopy(); }

    [[nodiscard]] const Settings& currentRegistration() const noexcept { return settings; }
    /** Message thread: new drawbars, percussion, vibrato and rotary speaker for the sounding
        organ, from the next fragment on. False (and nothing changed) if the settings need a
        new instrument: another overdrive. */
    bool change(const Settings&);

private:
    struct Engine;
    void apply(const DrumEvent&) noexcept;
    void takeChanges() noexcept;
    void pullRegistration(bool full) noexcept;

    juce::ValueTree tree;
    Settings settings;               // message thread
    Settings live;                   // audio thread
    std::unique_ptr<Engine> engine;
    double sampleRate = 0.0;
    float gain = 1.0f;
    bool fast = false, fullRegistration = true;
    // Changes for the audio thread: two packed words behind a sequence counter (odd while written).
    std::atomic<juce::uint32> changeCount { 0 };
    std::atomic<juce::uint64> changeA { 0 }, changeB { 0 };
    juce::uint32 seenChange = 0;
};
} // namespace daw
