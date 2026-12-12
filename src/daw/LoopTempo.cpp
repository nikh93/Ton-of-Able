#include "LoopTempo.h"

#include <algorithm>
#include <cmath>

namespace daw::looptempo
{
namespace
{
constexpr double lowestBpm = 50.0, highestBpm = 200.0, usualBpm = 105.0;
constexpr double framesPerSecond = 200.0;

bool isPowerOfTwo(int value) noexcept { return value > 0 && (value & (value - 1)) == 0; }

double tempoOfBar(double barSeconds, int beatsPerBar, int beatUnit) noexcept
{
    return 60.0 * beatsPerBar * 4.0 / beatUnit / barSeconds;
}

/** Loudness per frame and how strongly a note starts in it. */
struct Envelope
{
    std::vector<float> level, onset;
    int hop = 1;
    float peak = 0.0f;
};

Envelope envelopeOf(const AudioData& audio, juce::int64 from, juce::int64 to)
{
    Envelope result;
    result.hop = std::max(1, static_cast<int>(std::lround(audio.sampleRate / framesPerSecond)));
    const auto frames = static_cast<int>((to - from) / result.hop);
    if (frames <= 0)
        return result;
    result.level.assign(static_cast<size_t>(frames), 0.0f);
    std::vector<float> bright(static_cast<size_t>(frames), 0.0f); // of the differentiated signal: pick attacks stand out
    const auto channels = audio.numChannels();
    for (int frame = 0; frame < frames; ++frame)
    {
        double sum = 0.0, sumBright = 0.0;
        const auto begin = static_cast<int>(from) + frame * result.hop;
        for (int channel = 0; channel < channels; ++channel)
        {
            const auto* data = audio.samples.getReadPointer(channel);
            auto previous = begin > 0 ? data[begin - 1] : 0.0f;
            for (int i = begin; i < begin + result.hop; ++i)
            {
                sum += static_cast<double>(data[i]) * data[i];
                const auto difference = data[i] - previous;
                sumBright += static_cast<double>(difference) * difference;
                previous = data[i];
            }
        }
        const auto count = static_cast<double>(result.hop * std::max(1, channels));
        result.level[static_cast<size_t>(frame)] = static_cast<float>(std::sqrt(sum / count));
        bright[static_cast<size_t>(frame)] = static_cast<float>(std::sqrt(sumBright / count));
    }
    result.peak = *std::max_element(result.level.begin(), result.level.end());
    const auto brightPeak = *std::max_element(bright.begin(), bright.end());

    // Rise of the (compressed) loudness over 10 ms, of the signal and of its bright part.
    result.onset.assign(static_cast<size_t>(frames), 0.0f);
    const auto rise = [frames](const std::vector<float>& values, float floor, int frame)
    {
        if (frame < 2 || frame >= frames || floor <= 0.0f)
            return 0.0f;
        return std::max(0.0f, std::log((values[static_cast<size_t>(frame)] + floor) / (values[static_cast<size_t>(frame - 2)] + floor)));
    };
    for (int frame = 0; frame < frames; ++frame)
        result.onset[static_cast<size_t>(frame)] = rise(result.level, result.peak * 0.02f, frame) + rise(bright, brightPeak * 0.02f, frame);
    return result;
}

/** The pulse of the playing in frames (0: none found): the period at which the
    note starts repeat most clearly, refined on the notes themselves. */
double pulseOf(const std::vector<float>& noteStarts, int firstNote, int lastNote)
{
    const auto frames = static_cast<int>(noteStarts.size());
    // Nobody plays to the millisecond: for the search the note starts are spread over +-20 ms.
    std::vector<float> onset(noteStarts.size(), 0.0f);
    for (int i = 0; i < frames; ++i)
        for (int j = std::max(0, i - 4); j <= std::min(frames - 1, i + 4); ++j)
            onset[static_cast<size_t>(i)] += noteStarts[static_cast<size_t>(j)] * static_cast<float>(5 - std::abs(i - j));
    const auto shortest = static_cast<int>(0.3 * framesPerSecond), longest = static_cast<int>(1.0 * framesPerSecond);
    if (lastNote - firstNote < longest * 3)
        return 0.0; // too little played to speak of a pulse
    double energy = 0.0;
    for (const auto value : onset)
        energy += static_cast<double>(value) * value;
    if (energy <= 0.0)
        return 0.0;
    const auto correlation = [&](int lag)
    {
        if (lag >= frames)
            return 0.0;
        double sum = 0.0;
        for (int i = 0; i + lag < frames; ++i)
            sum += static_cast<double>(onset[static_cast<size_t>(i)]) * onset[static_cast<size_t>(i + lag)];
        return sum / energy * frames / (frames - lag);
    };
    std::vector<double> table(static_cast<size_t>(longest * 4 + 1), 0.0);
    for (int lag = shortest; lag < static_cast<int>(table.size()); ++lag)
        table[static_cast<size_t>(lag)] = correlation(lag);
    int best = 0;
    double bestScore = 0.0;
    for (int lag = shortest; lag <= longest; ++lag)
    {
        // A pulse also repeats at twice, three and four times its period.
        const auto score = table[static_cast<size_t>(lag)] + 0.5 * table[static_cast<size_t>(lag * 2)]
                         + 0.33 * table[static_cast<size_t>(lag * 3)] + 0.25 * table[static_cast<size_t>(lag * 4)];
        if (score > bestScore)
        {
            bestScore = score;
            best = lag;
        }
    }
    if (best == 0 || table[static_cast<size_t>(best)] < 0.2)
        return 0.0;

    // Refine: the period whose beats, counted from the first note, meet the most note starts.
    // Notes come a little early or late: each beat takes the strongest start within 25 ms.
    std::vector<float> near(onset.size(), 0.0f);
    for (int i = 0; i < frames; ++i)
        for (int j = std::max(0, i - 5); j <= std::min(frames - 1, i + 5); ++j)
            near[static_cast<size_t>(i)] = std::max(near[static_cast<size_t>(i)], noteStarts[static_cast<size_t>(j)]);
    const auto fit = [&](double period)
    {
        double sum = 0.0;
        int beats = 0;
        for (auto at = static_cast<double>(firstNote) + period; at <= static_cast<double>(lastNote) + 2.0; at += period, ++beats)
            sum += near[static_cast<size_t>(juce::jlimit(0, frames - 1, static_cast<int>(std::lround(at))))];
        return beats > 0 ? sum / beats : 0.0;
    };
    double bestFit = -1.0;
    std::vector<std::pair<double, double>> fits;
    for (auto period = best * 0.95; period <= best * 1.05; period += best * 0.0005)
    {
        fits.emplace_back(period, fit(period));
        bestFit = std::max(bestFit, fits.back().second);
    }
    // The middle of the periods that fit about as well as the best one.
    double lowest = 0.0, highest = 0.0;
    for (const auto& [period, value] : fits)
        if (value >= bestFit * 0.98)
        {
            if (lowest == 0.0)
                lowest = period;
            highest = period;
        }
    return (lowest + highest) * 0.5;
}
} // namespace

double tempoFor(juce::int64 length, double sampleRate, int bars, int beatsPerBar, int beatUnit)
{
    if (length <= 0 || bars <= 0 || sampleRate <= 0.0)
        return 0.0;
    return tempoOfBar(static_cast<double>(length) / sampleRate / bars, beatsPerBar, beatUnit);
}

std::vector<Count> counts(double seconds, int beatsPerBar, int beatUnit, double pulseSeconds)
{
    std::vector<Count> result;
    if (seconds <= 0.0)
        return result;
    std::vector<std::pair<double, Count>> scored;
    std::pair<double, Count> nearest { 1.0e9, {} };
    for (const auto bars : { 1, 2, 3, 4, 6, 8, 12, 16, 24, 32, 48, 64 })
    {
        const auto bpm = tempoOfBar(seconds / bars, beatsPerBar, beatUnit);
        const auto distance = std::abs(std::log2(bpm / usualBpm));
        if (isPowerOfTwo(bars) && distance < nearest.first)
            nearest = { distance, { bars, bpm } };
        if (bpm < lowestBpm || bpm > highestBpm)
            continue;
        auto score = -distance - (isPowerOfTwo(bars) ? 0.0 : 0.6);
        if (pulseSeconds > 0.0)
        {
            // The beat (or half or twice it) is the pulse heard in the playing.
            const auto beat = seconds / bars / beatsPerBar;
            for (const auto factor : { 0.5, 1.0, 2.0 })
                if (std::abs(beat / (pulseSeconds * factor) - 1.0) < 0.04)
                    score += factor == 1.0 ? 0.7 : 0.4;
        }
        scored.push_back({ score, { bars, bpm } });
    }
    std::stable_sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (const auto& entry : scored)
        result.push_back(entry.second);
    if (result.empty())
        result.push_back(nearest.second);
    return result;
}

FreeLoop analyse(const AudioData& audio, juce::int64 from, juce::int64 to, int beatsPerBar, int beatUnit)
{
    from = juce::jlimit<juce::int64>(0, audio.length(), from);
    to = juce::jlimit<juce::int64>(from, audio.length(), to);
    FreeLoop loop;
    loop.start = from;
    loop.length = to - from;
    const auto rate = audio.sampleRate;
    const auto finish = [&](double pulseSeconds)
    {
        loop.counts = counts(static_cast<double>(std::max<juce::int64>(1, loop.length)) / rate, beatsPerBar, beatUnit, pulseSeconds);
        return loop;
    };
    const auto envelope = envelopeOf(audio, from, to);
    const auto frames = static_cast<int>(envelope.level.size());
    if (frames < 20 || envelope.peak < 1.0e-4f)
        return finish(0.0); // silence: from the press to the stop

    // The playing: from the first to the last frame that is clearly louder than the noise.
    const auto threshold = envelope.peak * 0.06f;
    int first = 0, last = frames - 1;
    while (first + 1 < frames && ! (envelope.level[static_cast<size_t>(first)] > threshold && envelope.level[static_cast<size_t>(first + 1)] > threshold))
        ++first;
    while (last > first && envelope.level[static_cast<size_t>(last)] <= threshold)
        --last;
    const auto seconds = [&](int frameCount) { return frameCount * envelope.hop / rate; };
    // Played right away (a foot switch): the press is the start. Else a few milliseconds before the first note.
    const auto startFrame = seconds(first) < 0.08 ? 0 : std::max(0, first - 3);
    loop.start = from + static_cast<juce::int64>(startFrame) * envelope.hop;
    const auto toStop = to - loop.start;
    loop.length = toStop;
    const auto silenceAtEnd = seconds(frames - 1 - last);

    // The last note start, for the pulse and the shortest possible loop.
    float strongest = 0.0f;
    for (const auto value : envelope.onset)
        strongest = std::max(strongest, value);
    int lastNote = first;
    for (int frame = first; frame <= last; ++frame)
        if (envelope.onset[static_cast<size_t>(frame)] > strongest * 0.3f)
            lastNote = frame;
    const auto pulseFrames = pulseOf(envelope.onset, first, lastNote);
    const auto pulseSeconds = pulseFrames / framesPerSecond;

    if (silenceAtEnd < 0.12)
        return finish(pulseSeconds); // played into the stop: the loop is what was pressed, as on a looper pedal

    if (pulseSeconds <= 0.0)
    {
        // Nothing to count by. After a long silence the loop ends with the sound.
        if (silenceAtEnd > 1.0)
            loop.length = static_cast<juce::int64>(last + 1 - startFrame) * envelope.hop;
        return finish(0.0);
    }

    // The player stopped and pressed later (or while the last note still rang): whole bars of the pulse.
    // The bar: so many beats of the pulse, its half or its double, whichever gives the most usual tempo.
    std::vector<double> barChoices;
    for (const auto factor : { 0.5, 1.0, 2.0 })
    {
        barChoices.push_back(pulseSeconds * factor * beatsPerBar);
        if (beatUnit == 8 && beatsPerBar % 3 == 0)
            barChoices.push_back(pulseSeconds * factor * beatsPerBar / 3.0); // the pulse of 6/8 is the dotted quarter
    }
    auto bar = barChoices.front();
    for (const auto choice : barChoices)
        if (std::abs(std::log2(tempoOfBar(choice, beatsPerBar, beatUnit) / usualBpm)) < std::abs(std::log2(tempoOfBar(bar, beatsPerBar, beatUnit) / usualBpm)))
            bar = choice;
    // The last note lies inside the loop - or is the "one" of the next round, played to finish the phrase.
    const auto played = seconds(lastNote - startFrame);
    const auto pressed = static_cast<double>(toStop) / rate;
    const auto tolerance = bar / beatsPerBar * 0.3;
    const auto fewest = std::max(1, static_cast<int>(std::ceil((played - tolerance) / bar)));
    const auto most = static_cast<int>(std::floor((pressed + tolerance * 2.0) / bar));
    auto bars = fewest;
    for (int candidate = fewest; candidate <= most; ++candidate)
        if (isPowerOfTwo(candidate))
            bars = candidate; // the longest of 1, 2, 4, 8 ... bars that was waited for
    loop.length = static_cast<juce::int64>(std::llround(bars * bar * rate));
    loop.pulse = true;
    return finish(pulseSeconds);
}
} // namespace daw::looptempo
