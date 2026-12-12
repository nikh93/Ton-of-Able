#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <vector>

#include "SetupLogic.h"

namespace setup
{
/**
    The setup assistant's part of the audio callback: a test signal that loads
    the rig while the output stays silent, the loopback measurement (bursts out,
    recording in), a muted mode, raw input levels per channel and a count of
    late callbacks.

    setMode(), startLoopback() and the readers belong to the message thread;
    prepare() runs while no callback does; everything else is called from the
    audio callback and neither allocates nor blocks.
*/
class Probe final
{
public:
    enum class Mode { off, mute, load };
    static constexpr int channels = 2;
    static constexpr int maxBursts = 3;

    void prepare(double rate)
    {
        sampleRate = rate > 0.0 ? rate : 48000.0;
        burst = probeBurst(sampleRate);
        const auto size = static_cast<size_t>(loopbackTiming(sampleRate, maxBursts).total);
        for (auto& channel : recording)
            channel.assign(size, 0.0f);
        loopPosition.store(-1);
        tonePhase = wobblePhase = 0.0;
        lastCallback = {};
        // The output opens silent and fades in, whatever the mode.
        fade = 0.0f;
    }

    void setMode(Mode next) noexcept { mode.store(next, std::memory_order_release); }
    [[nodiscard]] Mode currentMode() const noexcept { return mode.load(std::memory_order_acquire); }

    /** Plays the bursts once and records the inputs. */
    void startLoopback(int bursts, float gain) noexcept
    {
        loopTiming = loopbackTiming(sampleRate, juce::jlimit(1, maxBursts, bursts));
        loopGain = gain;
        loopDone.store(false);
        loopPosition.store(0, std::memory_order_release);
    }
    [[nodiscard]] bool loopbackFinished() const noexcept { return loopDone.load(std::memory_order_acquire); }
    [[nodiscard]] bool loopbackRunning() const noexcept { return loopPosition.load(std::memory_order_acquire) >= 0; }

    /** After loopbackFinished(): the delay on the input that heard the bursts best. */
    [[nodiscard]] LoopbackResult loopbackResult() const
    {
        LoopbackResult best;
        double loudestIdle = -120.0;
        for (const auto& channel : recording)
        {
            const auto result = findLoopbackDelay(channel.data(), static_cast<int>(channel.size()), sampleRate, loopTiming.bursts);
            if (result.detected && (! best.detected || result.confidence > best.confidence))
                best = result;
            else if (! best.detected && result.confidence > best.confidence)
                best = result;
            loudestIdle = std::max(loudestIdle, result.idleDb);
        }
        // Without a find, a howl on either input explains it.
        if (! best.detected)
            best.idleDb = loudestIdle;
        return best;
    }

    /** After loopbackFinished(): the loudest sample an input recorded, in dBFS. */
    [[nodiscard]] double loopbackPeakDb(int channel) const
    {
        if (! juce::isPositiveAndBelow(channel, channels))
            return -120.0;
        float peak = 0.0f;
        const auto& samples = recording[static_cast<size_t>(channel)];
        const auto total = std::min(loopTiming.total, static_cast<int>(samples.size()));
        for (int i = 0; i < total; ++i)
            peak = std::max(peak, std::abs(samples[static_cast<size_t>(i)]));
        return 20.0 * std::log10(std::max(1.0e-6, static_cast<double>(peak)));
    }

    /** Loudest raw sample on an input since the last call. */
    [[nodiscard]] float takeInputPeak(int channel) noexcept
    {
        return juce::isPositiveAndBelow(channel, channels) ? inputPeaks[static_cast<size_t>(channel)].exchange(0.0f) : 0.0f;
    }

    void resetLateCallbacks() noexcept { late.store(0); }
    [[nodiscard]] int lateCallbacks() const noexcept { return late.load(); }

    //==============================================================================
    // Audio callback.

    /** Start of a callback: notes one that came much later than a block lasts. */
    void beginCallback(int numSamples) noexcept
    {
        const auto now = std::chrono::steady_clock::now();
        if (lastCallback.time_since_epoch().count() != 0 && lastSamples > 0)
        {
            const auto gap = std::chrono::duration<double>(now - lastCallback).count();
            const auto block = lastSamples / sampleRate;
            if (gap > block * 3.0 + 0.004)
                late.fetch_add(1, std::memory_order_relaxed);
        }
        lastCallback = now;
        lastSamples = numSamples;
    }

    void measureInputs(const float* const* inputs, int numInputs, int numSamples) noexcept
    {
        for (int channel = 0; channel < std::min(numInputs, channels); ++channel)
        {
            if (inputs[channel] == nullptr)
                continue;
            float peak = 0.0f;
            for (int i = 0; i < numSamples; ++i)
                peak = std::max(peak, std::abs(inputs[channel][i]));
            auto& stored = inputPeaks[static_cast<size_t>(channel)];
            if (peak > stored.load(std::memory_order_relaxed))
                stored.store(peak, std::memory_order_relaxed);
        }
    }

    /** True while the rig hears the probe instead of the guitar. */
    [[nodiscard]] bool replacesInput() const noexcept
    {
        return mode.load(std::memory_order_relaxed) == Mode::load || loopPosition.load(std::memory_order_relaxed) >= 0;
    }

    /** The rig's input while replacesInput(): a guitar-like tone under load, else silence. */
    void fillInput(float* mono, int numSamples) noexcept
    {
        if (loopPosition.load(std::memory_order_relaxed) >= 0)
        {
            std::fill(mono, mono + numSamples, 0.0f);
            return;
        }
        // A low E with harmonics whose level swells like repeated strokes.
        const auto step = 82.41 / sampleRate;
        const auto wobble = 2.0 / sampleRate;
        for (int i = 0; i < numSamples; ++i)
        {
            const auto saw = 2.0 * tonePhase - 1.0;
            const auto swell = 0.55 + 0.45 * std::sin(juce::MathConstants<double>::twoPi * wobblePhase);
            mono[i] = static_cast<float>(0.25 * saw * swell);
            tonePhase += step;
            if (tonePhase >= 1.0) tonePhase -= 1.0;
            wobblePhase += wobble;
            if (wobblePhase >= 1.0) wobblePhase -= 1.0;
        }
    }

    /** End of a callback: silences or fades the finished output, adds the bursts and records. */
    void finishOutput(const float* const* inputs, int numInputs, float* const* outputs, int numOutputs, int numSamples) noexcept
    {
        const auto position = loopPosition.load(std::memory_order_relaxed);
        const auto silent = position >= 0 || mode.load(std::memory_order_relaxed) != Mode::off;
        const auto target = silent ? 0.0f : 1.0f;
        if (fade != target || silent)
        {
            // Fast down, slowly up: nothing jumps at the listener.
            const auto rise = static_cast<float>(1.0 / (0.7 * sampleRate));
            const auto fall = static_cast<float>(1.0 / (0.03 * sampleRate));
            auto gain = fade;
            for (int i = 0; i < numSamples; ++i)
            {
                gain = target > gain ? std::min(target, gain + rise) : std::max(target, gain - fall);
                for (int channel = 0; channel < numOutputs; ++channel)
                    if (outputs[channel] != nullptr)
                        outputs[channel][i] *= gain;
            }
            fade = gain;
        }
        if (position < 0)
            return;

        const auto length = static_cast<int>(burst.size());
        const auto total = std::min(loopTiming.total, static_cast<int>(recording[0].size()));
        for (int i = 0; i < numSamples && position + i < total; ++i)
        {
            // Some interfaces mute their output on digital silence and wake too slowly
            // for a 12 ms burst (measured on an iRig HD X: the bursts never arrived).
            // Noise at -74 dBFS, far below hearing, keeps the output open.
            noiseState = noiseState * 1664525u + 1013904223u;
            const auto keepAwake = (static_cast<float>(noiseState >> 8) * (1.0f / 8388608.0f) - 1.0f) * keepAwakeGain;
            for (int channel = 0; channel < numOutputs; ++channel)
                if (outputs[channel] != nullptr)
                    outputs[channel][i] += keepAwake;
            const auto offset = position + i - loopTiming.firstBurst;
            if (offset >= 0 && offset / loopTiming.interval < loopTiming.bursts && offset % loopTiming.interval < length)
            {
                const auto sample = burst[static_cast<size_t>(offset % loopTiming.interval)] * loopGain;
                for (int channel = 0; channel < numOutputs; ++channel)
                    if (outputs[channel] != nullptr)
                        outputs[channel][i] += sample;
            }
            for (int channel = 0; channel < channels; ++channel)
                recording[static_cast<size_t>(channel)][static_cast<size_t>(position + i)]
                    = channel < numInputs && inputs[channel] != nullptr ? inputs[channel][i] : 0.0f;
        }
        if (position + numSamples >= total)
        {
            loopPosition.store(-1, std::memory_order_release);
            loopDone.store(true, std::memory_order_release);
        }
        else
            loopPosition.store(position + numSamples, std::memory_order_release);
    }

private:
    double sampleRate = 48000.0;
    std::atomic<Mode> mode { Mode::off };
    std::vector<float> burst;
    std::array<std::vector<float>, channels> recording;
    LoopbackTiming loopTiming;
    float loopGain = 0.25f;
    static constexpr float keepAwakeGain = 0.0002f;
    juce::uint32 noiseState = 0x2545f491u;
    std::atomic<int> loopPosition { -1 };
    std::atomic<bool> loopDone { false };
    std::array<std::atomic<float>, channels> inputPeaks { 0.0f, 0.0f };
    std::atomic<int> late { 0 };
    std::chrono::steady_clock::time_point lastCallback {};
    int lastSamples = 0;
    double tonePhase = 0.0, wobblePhase = 0.0;
    float fade = 0.0f;
};
} // namespace setup
