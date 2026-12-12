#include "AudioMeter.h"

#include <cmath>

#include "AmberTheme.h"

namespace nam::ui
{
AudioMeter::AudioMeter(const std::atomic<float>* peakSource)
{
    setPeakSource(peakSource);
    startTimerHz(30);
}

AudioMeter::~AudioMeter() { stopTimer(); }

void AudioMeter::setPeakSource(const std::atomic<float>* peakSource) noexcept
{
    source.store(peakSource, std::memory_order_release);
}

void AudioMeter::setLabel(juce::String newLabel)
{
    label = std::move(newLabel);
    repaint();
}

void AudioMeter::setDecayRate(const float decibelsPerSecond) noexcept
{
    const auto linearDecay = 1.0f - std::pow(10.0f, -juce::jmax(1.0f, decibelsPerSecond) / 20.0f);
    decayPerTick = juce::jlimit(0.001f, 1.0f, linearDecay / 30.0f);
}

void AudioMeter::clearClipIndicator() noexcept
{
    clipping = false;
    clipHoldTicks = 0;
    repaint();
}

void AudioMeter::paint(juce::Graphics& g)
{
    const auto toDb = [](float peak) { return 20.0f * std::log10(juce::jmax(0.000001f, peak)); };
    const auto toLevel = [&toDb](float peak) { return juce::jlimit(0.0f, 1.0f, (toDb(peak) + 60.0f) / 60.0f); };
    const auto level = toLevel(displayedPeak), held = toLevel(heldPeak);
    const auto heldDb = toDb(heldPeak);
    const auto readout = clipping ? juce::String("CLIP") : heldDb <= -59.5f ? juce::String(juce::CharPointer_UTF8("\xe2\x80\x93\xe2\x88\x9e")) : juce::String(heldDb, 1);
    // Amber up to the last quarter, brighter towards full scale, red at the top.
    const auto segmentColour = [](float fraction)
    {
        return fraction > 0.94f ? AmberTheme::danger() : fraction > 0.76f ? AmberTheme::amberBright() : AmberTheme::amber();
    };
    auto bounds = getLocalBounds();
    const auto vertical = getHeight() > getWidth();

    g.setFont(AmberTheme::captionFont(10.5f));
    if (vertical)
    {
        g.setColour(AmberTheme::subduedText());
        g.drawText(label, bounds.removeFromTop(16), juce::Justification::centred, false);
        g.setColour(clipping ? AmberTheme::danger() : AmberTheme::subduedText());
        g.setFont(AmberTheme::font(11.5f, clipping));
        g.drawText(readout, bounds.removeFromBottom(16), juce::Justification::centred, false);
        const auto column = bounds.reduced(0, 5).toFloat().withSizeKeepingCentre(std::min(16.0f, static_cast<float>(getWidth()) - 6.0f), static_cast<float>(bounds.getHeight() - 10));
        AmberTheme::drawWell(g, column, 5.0f);
        const auto inner = column.reduced(3.0f);
        const auto count = std::max(8, static_cast<int>(inner.getHeight() / 5.0f));
        const auto step = inner.getHeight() / static_cast<float>(count);
        const auto lit = juce::roundToInt(level * static_cast<float>(count));
        const auto peakSegment = juce::roundToInt(held * static_cast<float>(count)) - 1;
        for (int index = 0; index < count; ++index)
        {
            const auto fraction = static_cast<float>(index + 1) / static_cast<float>(count);
            const auto on = index < lit || (index == peakSegment && peakSegment > 0);
            g.setColour(on ? segmentColour(fraction).withAlpha(index < lit ? 1.0f : 0.7f) : juce::Colours::white.withAlpha(0.055f));
            AmberTheme::fillRounded(g, juce::Rectangle<float>(inner.getX(), inner.getBottom() - static_cast<float>(index + 1) * step + 1.0f, inner.getWidth(), step - 2.0f), 1.0f);
        }
        return;
    }

    g.setColour(AmberTheme::subduedText());
    g.drawText(label, bounds.removeFromLeft(52), juce::Justification::centredLeft, false);
    g.setColour(clipping ? AmberTheme::danger() : AmberTheme::subduedText());
    g.setFont(AmberTheme::font(11.5f, clipping));
    g.drawText(readout, bounds.removeFromRight(44), juce::Justification::centredRight, false);
    const auto row = bounds.reduced(4, 0).toFloat().withSizeKeepingCentre(static_cast<float>(bounds.getWidth() - 8), std::min(14.0f, static_cast<float>(getHeight())));
    AmberTheme::drawWell(g, row, 5.0f);
    const auto inner = row.reduced(3.0f);
    const auto count = std::max(8, static_cast<int>(inner.getWidth() / 6.0f));
    const auto step = inner.getWidth() / static_cast<float>(count);
    const auto lit = juce::roundToInt(level * static_cast<float>(count));
    const auto peakSegment = juce::roundToInt(held * static_cast<float>(count)) - 1;
    for (int index = 0; index < count; ++index)
    {
        const auto fraction = static_cast<float>(index + 1) / static_cast<float>(count);
        const auto on = index < lit || (index == peakSegment && peakSegment > 0);
        g.setColour(on ? segmentColour(fraction).withAlpha(index < lit ? 1.0f : 0.7f) : juce::Colours::white.withAlpha(0.055f));
        AmberTheme::fillRounded(g, juce::Rectangle<float>(inner.getX() + static_cast<float>(index) * step + 1.0f, inner.getY(), step - 2.0f, inner.getHeight()), 1.0f);
    }
}
void AudioMeter::resized() {}

void AudioMeter::timerCallback()
{
    const auto* peakSource = source.load(std::memory_order_acquire);
    const auto peak = peakSource != nullptr ? peakSource->load(std::memory_order_relaxed) : 0.0f;
    if (peak >= 1.0f)
    {
        clipping = true;
        clipHoldTicks = 45;
    }
    else if (clipHoldTicks > 0 && --clipHoldTicks == 0)
    {
        clipping = false;
    }
    heldPeak = juce::jmax(peak, heldPeak - decayPerTick * 0.18f);
    displayedPeak = juce::jmax(juce::jlimit(0.0f, 1.0f, peak), displayedPeak - decayPerTick);
    repaint();
}

//==============================================================================
LevelHistory::LevelHistory(const std::atomic<float>* inputPeak, const std::atomic<float>* outputPeak)
    : input(inputPeak), output(outputPeak)
{
    setInterceptsMouseClicks(false, false);
    // Always ticking; the callback does nothing while the graph is not on
    // screen. (visibilityChanged() does not fire when the window appears or
    // is restored, so starting the timer there would leave the graph flat.)
    startTimerHz(30);
}

LevelHistory::~LevelHistory() { stopTimer(); }

void LevelHistory::setLabels(juce::String inputName, juce::String outputName)
{
    inputLabel = std::move(inputName);
    outputLabel = std::move(outputName);
    repaint();
}

void LevelHistory::timerCallback()
{
    if (! isShowing())
        return;
    const auto toLevel = [](const std::atomic<float>* source)
    {
        const auto peak = source != nullptr ? source->load(std::memory_order_relaxed) : 0.0f;
        return juce::jlimit(0.0f, 1.0f, (20.0f * std::log10(juce::jmax(0.000001f, peak)) + 60.0f) / 60.0f);
    };
    // A short release, so single peaks stay visible as they scroll.
    inputNow = juce::jmax(toLevel(input), inputNow - 0.03f);
    outputNow = juce::jmax(toLevel(output), outputNow - 0.03f);
    inputLevels[static_cast<size_t>(head)] = inputNow;
    outputLevels[static_cast<size_t>(head)] = outputNow;
    head = (head + 1) % numPoints;
    repaint();
}

void LevelHistory::paint(juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    AmberTheme::drawWell(g, bounds, 8.0f);
    if (getHeight() < 36 || getWidth() < 120)
        return;
    auto plot = bounds.reduced(10.0f, 9.0f);
    const auto scale = plot.removeFromLeft(26.0f);

    // The scale: every 12 dB.
    g.setFont(AmberTheme::font(10.5f));
    for (const auto db : { 0, -12, -24, -36, -48 })
    {
        const auto y = plot.getY() + plot.getHeight() * static_cast<float>(-db) / 60.0f;
        g.setColour(juce::Colours::white.withAlpha(db == 0 ? 0.09f : 0.04f));
        g.drawHorizontalLine(juce::roundToInt(y), plot.getX(), plot.getRight());
        if (plot.getHeight() >= 80.0f || db == 0 || db == -24 || db == -48)
        {
            g.setColour(AmberTheme::faintText());
            g.drawText(juce::String(db), juce::Rectangle<float>(scale.getX(), y - 6.0f, scale.getWidth() - 6.0f, 12.0f), juce::Justification::centredRight, false);
        }
    }

    const auto curve = [this, plot](const std::array<float, numPoints>& levels)
    {
        juce::Path path;
        for (int index = 0; index < numPoints; ++index)
        {
            const auto level = levels[static_cast<size_t>((head + index) % numPoints)];
            const auto x = plot.getX() + plot.getWidth() * static_cast<float>(index) / static_cast<float>(numPoints - 1);
            const auto y = plot.getBottom() - plot.getHeight() * level;
            if (index == 0) path.startNewSubPath(x, y);
            else path.lineTo(x, y);
        }
        return path;
    };
    {
        juce::Graphics::ScopedSaveState state(g);
        g.reduceClipRegion(plot.toNearestInt());
        const auto out = curve(outputLevels);
        auto area = out;
        area.lineTo(plot.getRight(), plot.getBottom());
        area.lineTo(plot.getX(), plot.getBottom());
        area.closeSubPath();
        g.setGradientFill({ AmberTheme::amber().withAlpha(0.3f), 0.0f, plot.getY(), AmberTheme::amber().withAlpha(0.02f), 0.0f, plot.getBottom(), false });
        g.fillPath(area);
        g.setColour(AmberTheme::subduedText().withAlpha(0.75f));
        g.strokePath(curve(inputLevels), juce::PathStrokeType(1.2f, juce::PathStrokeType::curved));
        g.setColour(AmberTheme::amber());
        g.strokePath(out, juce::PathStrokeType(1.6f, juce::PathStrokeType::curved));
    }

    // Legend, top right.
    g.setFont(AmberTheme::font(12.0f));
    auto legend = plot.removeFromTop(16.0f).translated(0.0f, 2.0f);
    const auto entry = [&g, &legend](const juce::String& name, juce::Colour colour)
    {
        const auto width = juce::GlyphArrangement::getStringWidth(AmberTheme::font(12.0f), name) + 6.0f;
        g.setColour(AmberTheme::subduedText());
        g.drawText(name, legend.removeFromRight(width), juce::Justification::centredRight, false);
        g.setColour(colour);
        AmberTheme::fillRounded(g, legend.removeFromRight(12.0f).withSizeKeepingCentre(10.0f, 3.0f), 1.5f);
        legend.removeFromRight(14.0f);
    };
    entry(outputLabel, AmberTheme::amber());
    entry(inputLabel, AmberTheme::subduedText());
}
} // namespace nam::ui
