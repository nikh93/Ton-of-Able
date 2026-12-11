#include "Organ.h"

#include <mutex>

#include "DawText.h"
#include "organ/SetBfreeHost.h"

extern "C"
{
#include "overdrive.h"
#include "tonegen.h"
#include "vibrato.h"
#include "whirl.h"
}

namespace daw
{
namespace
{
constexpr int fragment = BUFFER_SIZE_SAMPLES;
constexpr int firstKeyNote = 36, keys = 61;

const char* const drawbarControls[9] { "upper.drawbar16", "upper.drawbar513", "upper.drawbar8", "upper.drawbar4", "upper.drawbar223",
                                       "upper.drawbar2", "upper.drawbar135", "upper.drawbar113", "upper.drawbar1" };

/** The tone generator and the vibrato read a global sample rate while they build their tables. */
std::mutex& buildLock()
{
    static std::mutex lock;
    return lock;
}

/** The swell pedal (0 ... 127) with the full and with the soft registration: about 2.5 dB apart,
    and in front of the tube stage - the soft registration is also the cleaner one. */
constexpr int fullSwell = 127, softSwell = 95;

juce::uint64 packBars(const std::array<int, 9>& bars) noexcept
{
    juce::uint64 word = 0;
    for (size_t bar = 0; bar < 9; ++bar)
        word |= static_cast<juce::uint64>(juce::jlimit(0, 8, bars[bar])) << (4 * bar);
    return word;
}

void unpackBars(juce::uint64 word, std::array<int, 9>& bars) noexcept
{
    for (size_t bar = 0; bar < 9; ++bar)
        bars[bar] = juce::jlimit(0, 8, static_cast<int>((word >> (4 * bar)) & 15));
}

int keyOf(int note) noexcept
{
    auto key = note - firstKeyNote;
    while (key < 0)
        key += 12;
    while (key >= keys)
        key -= 12;
    return key;
}
} // namespace

struct Organ::Engine
{
    Engine(const Settings& settings, double rate)
    {
        const std::lock_guard<std::mutex> guard(buildLock());
        controls = tobAllocControls();
        synth = allocTonegen();
        whirl = allocWhirl();
        preamp = allocPreamp();
        // Hot: more level into the tube stage, less out of it.
        if (settings.drive >= 1)
        {
            // The level into the tube stage decides how much it adds: at the engine's own 3.6 a chord
            // stays almost clean - nothing above 1 kHz to be heard next to distorted guitars.
            tobConfigure(nullptr, nullptr, preamp, "overdrive.inputgain", settings.drive >= 2 ? "8.0" : "5.5");
            tobConfigure(nullptr, nullptr, preamp, "overdrive.outputgain", "0.62");
        }
        tobSetSampleRate(rate);
        initToneGenerator(synth, controls);
        initVibrato(synth, controls);
        initPreamp(preamp, controls);
        initWhirl(whirl, controls, rate);

        setDrawbars(settings.drawbars);
        setSwitches(settings);
        tobSetControl(controls, "overdrive.enable", settings.drive > 0 ? 127 : 0);
        setRotary(settings.rotary == Rotary::fast ? 2 : settings.rotary == Rotary::stop ? 1 : 0);
    }

    void setDrawbars(const std::array<int, 9>& bars) noexcept
    {
        for (size_t bar = 0; bar < 9; ++bar)
            if (const auto value = juce::jlimit(0, 8, bars[bar]); value != pulled[bar])
            {
                pulled[bar] = value;
                tobSetControl(controls, drawbarControls[bar], 127 - value * 127 / 8);
            }
    }

    void setSwell(int value) noexcept
    {
        if (value != swell)
            tobSetControl(controls, "swellpedal1", swell = value);
    }

    /** Percussion and vibrato. */
    void setSwitches(const Settings& settings) noexcept
    {
        setPercussionFirst(synth, settings.percussion != 3);   // the second harmonic is the first choice
        setPercussionVolume(synth, settings.percussionSoft ? 1 : 0);
        setPercussionFast(synth, settings.percussionFast ? 1 : 0);
        setPercussionEnabled(synth, settings.percussion != 0 ? 1 : 0);
        if (settings.vibrato > 0)
            tobSetControl(controls, "vibrato.knob", (juce::jlimit(1, 6, settings.vibrato) - 1) * 23);
        tobSetControl(controls, "vibrato.upper", settings.vibrato > 0 ? 127 : 0);
    }

    ~Engine()
    {
        freeToneGenerator(synth);
        freeWhirl(whirl);
        freePreamp(preamp);
        tobFreeControls(controls);
    }

    /** 0 slow, 1 stop, 2 fast. */
    void setRotary(int speed) noexcept { tobSetControl(controls, "rotary.speed-preset", speed * 43 + 20); }

    void generate() noexcept
    {
        oscGenerateFragment(synth, dry, fragment);
        ::preamp(preamp, dry, driven, fragment);
        whirlProc3(whirl, driven, left, right, scratchLeft, scratchRight, fragment);
        readOffset = 0;
    }

    void* controls = nullptr;
    b_tonegen* synth = nullptr;
    b_whirl* whirl = nullptr;
    void* preamp = nullptr;
    std::array<int, 9> pulled { -1, -1, -1, -1, -1, -1, -1, -1, -1 };
    int swell = fullSwell;
    float dry[fragment] {}, driven[fragment] {}, left[fragment] {}, right[fragment] {}, scratchLeft[fragment] {}, scratchRight[fragment] {};
    int readOffset = fragment;
};

const std::vector<Organ::Preset>& Organ::presets()
{
    using Bars = std::array<int, 9>;
    const auto make = [](Bars soft, Bars full, int percussion, bool softPercussion, int vibrato, int drive)
    {
        Settings settings;
        settings.soft = soft;
        settings.drawbars = full;
        settings.percussion = percussion;
        settings.percussionSoft = softPercussion;
        settings.percussionFast = true;
        settings.vibrato = vibrato;
        settings.drive = drive;
        return settings;
    };
    // Registrations as rock, blues and gospel organists describe them: the first three drawbars
    // as the basic sound, the fourth as the "power" drawbar next to distorted guitars, the high
    // ones to cut through; fewer drawbars under the singer, more for the chorus.
    static const std::vector<Preset> list {
        { "rock", "Rock – 88 8000 000 / 88 8800 000, heiße Zerre", make({ 8, 8, 8, 0, 0, 0, 0, 0, 0 }, { 8, 8, 8, 8, 0, 0, 0, 0, 0 }, 0, false, 0, 2) },
        { "rock-full", "Hard Rock – 88 8800 000 / volles Werk, Percussion, heiße Zerre", make({ 8, 8, 8, 8, 0, 0, 0, 0, 0 }, { 8, 8, 8, 8, 8, 8, 8, 8, 8 }, 2, false, 0, 2) },
        { "rock-bright", "Rock, schneidend – 88 8000 000 / 88 8000 008, heiße Zerre", make({ 8, 8, 8, 0, 0, 0, 0, 0, 0 }, { 8, 8, 8, 0, 0, 0, 0, 0, 8 }, 0, false, 0, 2) },
        { "ballad", "Rockballade – 68 8000 000 / 68 8600 000, clean", make({ 6, 8, 8, 0, 0, 0, 0, 0, 0 }, { 6, 8, 8, 6, 0, 0, 0, 0, 0 }, 0, false, 0, 0) },
        { "blues", "Blues / R&B – 80 3600 000 / 88 8800 000, Chorus C3, Röhrenzerre", make({ 8, 0, 3, 6, 0, 0, 0, 0, 0 }, { 8, 8, 8, 8, 0, 0, 0, 0, 0 }, 0, false, 6, 1) },
        { "soul", "Soul, erdig – 88 0000 220 / 88 8000 220, Chorus C3", make({ 8, 8, 0, 0, 0, 0, 2, 2, 0 }, { 8, 8, 8, 0, 0, 0, 2, 2, 0 }, 0, false, 6, 1) },
        { "gospel", "Gospel – 80 8800 600 / 66 8848 588, Chorus C3", make({ 8, 0, 8, 8, 0, 0, 6, 0, 0 }, { 6, 6, 8, 8, 4, 8, 5, 8, 8 }, 0, false, 6, 1) },
        { "jazz", "Jazz – 88 8000 000 / 88 8800 000, Percussion, Chorus C3, clean", make({ 8, 8, 8, 0, 0, 0, 0, 0, 0 }, { 8, 8, 8, 8, 0, 0, 0, 0, 0 }, 3, true, 6, 0) },
    };
    return list;
}

juce::String Organ::drawbarText(const std::array<int, 9>& drawbars)
{
    juce::String text;
    for (const auto bar : drawbars)
        text << juce::jlimit(0, 8, bar);
    return text;
}

juce::String Organ::drawbarLabel(const std::array<int, 9>& drawbars)
{
    const auto digits = drawbarText(drawbars);
    return digits.substring(0, 2) + " " + digits.substring(2, 6) + " " + digits.substring(6);
}

juce::String Organ::presetIdOf(const Settings& settings)
{
    for (const auto& preset : presets())
        if (preset.settings == settings)
            return preset.id;
    return {};
}

juce::ValueTree Organ::settingsFor(const Settings& settings, const juce::String& presetId)
{
    juce::ValueTree tree("Instrument");
    tree.setProperty("type", "organ", nullptr);
    if (presetId.isNotEmpty())
        tree.setProperty("preset", presetId, nullptr);
    tree.setProperty("drawbars", drawbarText(settings.drawbars), nullptr);
    tree.setProperty("soft", drawbarText(settings.soft), nullptr);
    tree.setProperty("percussion", settings.percussion, nullptr);
    tree.setProperty("percussionSoft", settings.percussionSoft, nullptr);
    tree.setProperty("percussionFast", settings.percussionFast, nullptr);
    tree.setProperty("vibrato", settings.vibrato, nullptr);
    tree.setProperty("rotary", static_cast<int>(settings.rotary), nullptr);
    tree.setProperty("drive", settings.drive, nullptr);
    return tree;
}

juce::ValueTree Organ::settingsFor(const juce::String& presetId)
{
    for (const auto& preset : presets())
        if (presetId == preset.id)
            return settingsFor(preset.settings, preset.id);
    return settingsFor(presets().front().settings, presets().front().id);
}

Organ::Settings Organ::settingsFrom(const juce::ValueTree& tree)
{
    Settings settings;
    const auto read = [](const juce::String& digits, std::array<int, 9>& bars)
    {
        for (int bar = 0; bar < 9; ++bar)
            bars[static_cast<size_t>(bar)] = bar < digits.length() ? juce::jlimit(0, 8, static_cast<int>(digits[bar] - '0')) : 0;
    };
    const auto drawbars = tree.getProperty("drawbars", "888800000").toString();
    read(drawbars, settings.drawbars);
    read(tree.getProperty("soft", drawbars).toString(), settings.soft); // one registration only: the same for soft keys
    const auto percussion = static_cast<int>(tree.getProperty("percussion", 0));
    settings.percussion = percussion == 2 || percussion == 3 ? percussion : 0;
    settings.percussionSoft = tree.getProperty("percussionSoft", false);
    settings.percussionFast = tree.getProperty("percussionFast", true);
    settings.vibrato = juce::jlimit(0, 6, static_cast<int>(tree.getProperty("vibrato", 0)));
    settings.rotary = static_cast<Rotary>(juce::jlimit(0, 3, static_cast<int>(tree.getProperty("rotary", 0))));
    settings.drive = juce::jlimit(0, 2, static_cast<int>(tree.getProperty("drive", 0)));
    return settings;
}

Organ::Organ(const juce::ValueTree& instrumentSettings) : tree(instrumentSettings.createCopy()), settings(settingsFrom(instrumentSettings))
{
    // The clean organ leaves the rotary speaker far louder than the overdriven one.
    // So that the three sound about equally loud: a chord of the rock registration at about -20 dBFS (RMS).
    gain = settings.drive == 0 ? 0.42f : settings.drive == 1 ? 1.4f : 1.3f;
}

Organ::~Organ() = default;

std::shared_ptr<TrackInstrument> Organ::createOfflineCopy() const
{
    return std::make_shared<Organ>(tree);
}

juce::String Organ::name() const
{
    const auto id = tree.getProperty("preset").toString();
    for (const auto& preset : presets())
        if (id == preset.id)
            return text("Hammond-Orgel: ") + text(preset.name).upToFirstOccurrenceOf(juce::String::fromUTF8(" \xe2\x80\x93 "), false, false);
    return text("Hammond-Orgel ") + drawbarLabel(settings.drawbars);
}

bool Organ::change(const Settings& wanted)
{
    if (wanted.drive != settings.drive)
        return false;
    settings = wanted;
    tree = settingsFor(settings, presetIdOf(settings));
    const auto percussion = static_cast<juce::uint64>(settings.percussion == 2 ? 1 : settings.percussion == 3 ? 2 : 0);
    const auto word = packBars(settings.drawbars) | percussion << 36 | static_cast<juce::uint64>(settings.percussionSoft) << 38
                    | static_cast<juce::uint64>(settings.percussionFast) << 39 | static_cast<juce::uint64>(juce::jlimit(0, 6, settings.vibrato)) << 40
                    | static_cast<juce::uint64>(settings.rotary) << 43;
    changeCount.fetch_add(1);
    changeA.store(word);
    changeB.store(packBars(settings.soft));
    changeCount.fetch_add(1);
    return true;
}

void Organ::takeChanges() noexcept
{
    const auto count = changeCount.load();
    if (count == seenChange || (count & 1u) != 0)
        return;
    const auto a = changeA.load(), b = changeB.load();
    if (changeCount.load() != count)
        return; // written just now: with the next fragment
    seenChange = count;
    const auto rotaryBefore = live.rotary;
    unpackBars(a, live.drawbars);
    unpackBars(b, live.soft);
    const auto percussion = static_cast<int>((a >> 36) & 3);
    live.percussion = percussion == 1 ? 2 : percussion == 2 ? 3 : 0;
    live.percussionSoft = ((a >> 38) & 1) != 0;
    live.percussionFast = ((a >> 39) & 1) != 0;
    live.vibrato = static_cast<int>((a >> 40) & 7);
    live.rotary = static_cast<Rotary>(juce::jlimit(0, 3, static_cast<int>((a >> 43) & 3)));
    engine->setDrawbars(fullRegistration ? live.drawbars : live.soft);
    engine->setSwitches(live);
    if (live.rotary != rotaryBefore && live.rotary != Rotary::byVelocity)
    {
        fast = live.rotary == Rotary::fast;
        engine->setRotary(fast ? 2 : live.rotary == Rotary::stop ? 1 : 0);
    }
    else if (live.rotary != rotaryBefore)
        engine->setRotary(fast ? 2 : 0);
}

void Organ::pullRegistration(bool full) noexcept
{
    fullRegistration = full;
    engine->setDrawbars(full ? live.drawbars : live.soft);
    engine->setSwell(full ? fullSwell : softSwell);
}

void Organ::prepare(double rate, int)
{
    if (engine != nullptr && rate == sampleRate)
        return;
    sampleRate = rate;
    engine = std::make_unique<Engine>(settings, rate);
    live = settings;
    seenChange = changeCount.load();
    fast = settings.rotary == Rotary::fast;
    fullRegistration = true;
}

void Organ::apply(const DrumEvent& event) noexcept
{
    if (event.note == allNotesOffNote)
    {
        for (int key = 0; key < keys; ++key)
            oscKeyOff(engine->synth, static_cast<unsigned char>(key), static_cast<unsigned char>(key));
        return;
    }
    const auto key = static_cast<unsigned char>(keyOf(event.note));
    if (event.velocity == 0)
    {
        oscKeyOff(engine->synth, key, key);
        return;
    }
    if (const auto full = event.velocity >= softBelowVelocity; full != fullRegistration)
        pullRegistration(full);
    if (live.rotary == Rotary::byVelocity)
        if (const auto wanted = event.velocity >= fastFromVelocity; wanted != fast)
        {
            fast = wanted;
            engine->setRotary(fast ? 2 : 0);
        }
    oscKeyOn(engine->synth, key, key);
}

void Organ::render(const DrumEvent* events, int numEvents, float* left, float* right, int numSamples) noexcept
{
    if (engine == nullptr)
    {
        std::fill(left, left + numSamples, 0.0f);
        std::fill(right, right + numSamples, 0.0f);
        return;
    }
    DrumEvent previews[16];
    const auto previewCount = takePreviews(previews, 16);
    for (int index = 0; index < previewCount; ++index)
        apply(previews[index]);

    int next = 0;
    for (int sample = 0; sample < numSamples;)
    {
        if (engine->readOffset >= fragment)
        {
            // Keys and drawbars change between two fragments of the tone generator.
            takeChanges();
            for (; next < numEvents && events[next].offset <= sample; ++next)
                apply(events[next]);
            engine->generate();
        }
        const auto count = std::min(numSamples - sample, fragment - engine->readOffset);
        for (int index = 0; index < count; ++index)
        {
            left[sample + index] = gain * engine->left[engine->readOffset + index];
            right[sample + index] = gain * engine->right[engine->readOffset + index];
        }
        sample += count;
        engine->readOffset += count;
    }
    for (; next < numEvents; ++next)
        apply(events[next]); // sounds with the next fragment
}
} // namespace daw
