#include "BrandLogo.h"

#include <cmath>

#include "AmberTheme.h"

namespace nam::ui
{
namespace
{
using Theme = AmberTheme;

// All shapes in the 1024-unit grid of the icon.
juce::Path pickShape()
{
    juce::Path pick;
    pick.startNewSubPath(512.0f, 954.0f);
    pick.cubicTo(407.6f, 954.0f, 132.0f, 506.1f, 132.0f, 317.5f);
    pick.cubicTo(132.0f, 128.9f, 320.5f, 70.0f, 512.0f, 70.0f);
    pick.cubicTo(703.5f, 70.0f, 892.0f, 128.9f, 892.0f, 317.5f);
    pick.cubicTo(892.0f, 506.1f, 616.4f, 954.0f, 512.0f, 954.0f);
    pick.closeSubPath();
    return pick;
}

// The anvil and its bars sit in the upper, wide part of the pick.
juce::AffineTransform anvilPlacement()
{
    return juce::AffineTransform::translation(-496.0f, 65.0f).scaled(0.67f).translated(512.0f, 172.0f);
}

juce::Path anvilShape()
{
    juce::Path anvil;
    const juce::Point<float> outline[] = { { 168, 330 }, { 800, 330 }, { 800, 450 }, { 660, 450 }, { 610, 510 }, { 610, 590 }, { 710, 650 },
                                           { 710, 730 }, { 330, 730 }, { 330, 650 }, { 430, 590 }, { 430, 510 }, { 370, 450 }, { 330, 450 } };
    anvil.startNewSubPath(outline[0]);
    for (size_t i = 1; i < std::size(outline); ++i)
        anvil.lineTo(outline[i]);
    anvil.closeSubPath();
    anvil.applyTransform(anvilPlacement());
    return anvil;
}

constexpr float barHeights[BrandLogo::barCount] = { 130, 250, 340, 210, 300, 170, 100 };

juce::Path barShapes(const std::array<float, BrandLogo::barCount>& amounts)
{
    juce::Path bars;
    for (size_t i = 0; i < std::size(barHeights); ++i)
    {
        const auto height = barHeights[i] * juce::jmax(0.0f, amounts[i]);
        if (height > 1.0f)
            bars.addPath(AmberTheme::roundedShape(juce::Rectangle<float>(338.0f + 66.0f * static_cast<float>(i), 275.0f - height, 46.0f, height), juce::jmin(15.0f, height * 0.5f)));
    }
    bars.applyTransform(anvilPlacement());
    return bars;
}

/** The first part of a path, by length. */
juce::Path leadingPart(const juce::Path& path, float fraction)
{
    if (fraction >= 0.999f)
        return path;
    juce::Path part;
    if (fraction <= 0.0f)
        return part;
    const auto wanted = path.getLength() * fraction;
    juce::PathFlatteningIterator points(path, {}, 0.6f);
    float travelled = 0.0f;
    bool started = false;
    while (points.next())
    {
        if (! started)
        {
            part.startNewSubPath(points.x1, points.y1);
            started = true;
        }
        const auto length = juce::Point<float>(points.x1, points.y1).getDistanceFrom({ points.x2, points.y2 });
        if (travelled + length >= wanted)
        {
            const auto t = length > 0.0f ? (wanted - travelled) / length : 0.0f;
            part.lineTo(points.x1 + (points.x2 - points.x1) * t, points.y1 + (points.y2 - points.y1) * t);
            break;
        }
        part.lineTo(points.x2, points.y2);
        travelled += length;
    }
    return part;
}

// Dark at the sides, almost white in the middle: glowing metal for the anvil, steel for the frame.
// The angle turns that reflection around the middle of the area.
juce::ColourGradient across(juce::Rectangle<float> area, juce::Colour edge, juce::Colour quarter, juce::Colour near, juce::Colour middle, float angle)
{
    const auto reach = juce::Point<float>(std::cos(angle), std::sin(angle)) * (area.getWidth() * 0.5f);
    const auto from = area.getCentre() - reach, to = area.getCentre() + reach;
    juce::ColourGradient gradient(edge, from.x, from.y, edge, to.x, to.y, false);
    gradient.addColour(0.25, quarter);
    gradient.addColour(0.42, near);
    gradient.addColour(0.5, middle);
    gradient.addColour(0.58, near);
    gradient.addColour(0.75, quarter);
    return gradient;
}

juce::Font nameFont() { return Theme::font(18.5f, true); }
juce::Font taglineFont() { return Theme::font(8.5f, true).withExtraKerningFactor(0.22f); }
juce::String tagline() { return juce::String::fromUTF8("AMP \xc2\xb7 JAM \xc2\xb7 RECORD"); }
} // namespace

void BrandLogo::drawMark(juce::Graphics& g, juce::Rectangle<float> bounds, const Pose& pose)
{
    if (pose.alpha <= 0.0f || bounds.isEmpty())
        return;
    auto pick = pickShape();
    const auto toBounds = pick.getTransformToScaleToFit(bounds.reduced(bounds.getWidth() / 32.0f), true);
    pick.applyTransform(toBounds);
    auto anvil = anvilShape();
    anvil.applyTransform(toBounds);
    auto bars = barShapes(pose.bars);
    bars.applyTransform(toBounds);
    const auto unit = bounds.getWidth() / 32.0f; // 1 at the size of the top bar

    juce::Graphics::ScopedSaveState state(g);
    if (pose.alpha < 1.0f)
        g.beginTransparencyLayer(pose.alpha);

    // The glow of hot metal behind everything.
    if (pose.heat > 0.0f)
    {
        const auto centre = anvil.getBounds().getCentre();
        const auto radius = bounds.getWidth() * (0.55f + 0.35f * pose.heat);
        juce::ColourGradient glow(juce::Colour(0xffffb03b).withAlpha(0.55f * pose.heat), centre.x, centre.y,
                                  juce::Colour(0x00e4572b), centre.x + radius, centre.y, true);
        glow.addColour(0.45, juce::Colour(0xffe4572b).withAlpha(0.2f * pose.heat));
        g.setGradientFill(glow);
        g.fillEllipse(juce::Rectangle<float>(radius * 2.0f, radius * 2.0f).withCentre(centre));
    }

    g.setColour(juce::Colour(0x8c1a0f0c).withMultipliedAlpha(juce::jlimit(0.0f, 1.0f, pose.outline * 1.5f)));
    g.fillPath(pick);
    if (pose.outline > 0.0f)
    {
        g.setGradientFill(across(bounds, juce::Colour(0xff3a2c28), juce::Colour(0xff6f625c), juce::Colour(0xffb9aea6), juce::Colour(0xfffff6ea), pose.sheen));
        g.strokePath(leadingPart(pick, pose.outline), juce::PathStrokeType(1.7f * unit, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    const auto metal = across(bounds, juce::Colour(0xffa32a1c), juce::Colour(0xffe4572b), juce::Colour(0xffffb03b), juce::Colour(0xfffff3c9), pose.sheen);
    g.setGradientFill(metal);
    g.fillPath(bars);
    if (pose.anvil > 0.0f)
    {
        juce::Graphics::ScopedSaveState clip(g);
        if (pose.anvil < 1.0f)
        {
            // The mould fills from the foot.
            const auto area = anvil.getBounds().expanded(2.0f);
            g.reduceClipRegion(area.withTop(area.getBottom() - area.getHeight() * pose.anvil).getSmallestIntegerContainer());
        }
        g.fillPath(anvil);
    }
    if (pose.heat > 0.0f)
    {
        // White-hot: the metal itself brightens.
        g.setColour(juce::Colour(0xfffff3c9).withAlpha(0.75f * pose.heat));
        g.fillPath(bars);
        if (pose.anvil >= 1.0f)
            g.fillPath(anvil);
    }
    if (pose.meter > 0.0f)
    {
        // A classic level meter: each bar green at its foot, yellow above, red only at its peaks.
        const auto placement = anvilPlacement().followedBy(toBounds);
        for (size_t i = 0; i < std::size(barHeights); ++i)
        {
            const auto height = barHeights[i] * juce::jmax(0.0f, pose.bars[i]);
            if (height <= 1.0f)
                continue;
            const auto x = 338.0f + 66.0f * static_cast<float>(i);
            auto bar = AmberTheme::roundedShape(juce::Rectangle<float>(x, 275.0f - height, 46.0f, height), juce::jmin(15.0f, height * 0.5f));
            bar.applyTransform(placement);
            const auto foot = juce::Point<float>(x, 275.0f).transformedBy(placement);
            const auto peak = juce::Point<float>(x, 275.0f - barHeights[i] * 1.35f).transformedBy(placement);
            juce::ColourGradient scale(juce::Colour(0xff2fbf4f).withAlpha(pose.meter), foot.x, foot.y,
                                       juce::Colour(0xffe8291c).withAlpha(pose.meter), foot.x, peak.y, false);
            scale.addColour(0.5, juce::Colour(0xff58d23c).withAlpha(pose.meter));
            scale.addColour(0.74, juce::Colour(0xfff2d12e).withAlpha(pose.meter));
            scale.addColour(0.9, juce::Colour(0xffff7a1c).withAlpha(pose.meter));
            g.setGradientFill(scale);
            g.fillPath(bar);
        }
    }
    if (pose.alpha < 1.0f)
        g.endTransparencyLayer();
}

juce::Point<float> BrandLogo::wordmarkSize()
{
    // The tagline is spaced out and a little wider than the name.
    return { std::ceil(juce::jmax(juce::GlyphArrangement::getStringWidth(nameFont(), "JamFoundry"),
                                  juce::GlyphArrangement::getStringWidth(taglineFont(), tagline()))) + 6.0f, 34.0f };
}

void BrandLogo::drawWordmark(juce::Graphics& g, juce::Rectangle<float> bounds, float reveal, float taglineAlpha)
{
    if (bounds.isEmpty() || (reveal <= 0.0f && taglineAlpha <= 0.0f))
        return;
    const auto size = wordmarkSize();
    juce::Graphics::ScopedSaveState state(g);
    g.addTransform(juce::AffineTransform::scale(bounds.getWidth() / size.x, bounds.getHeight() / size.y).translated(bounds.getX(), bounds.getY()));

    // "Jam" in light steel, "Foundry" glowing, the tagline underneath.
    const auto font = nameFont();
    const auto jamWidth = juce::GlyphArrangement::getStringWidth(font, "Jam");
    const auto foundryWidth = juce::GlyphArrangement::getStringWidth(font, "Foundry");
    auto name = juce::Rectangle<float>(0.0f, 0.0f, size.x, 22.0f);
    if (reveal > 0.0f)
    {
        juce::Graphics::ScopedSaveState clip(g);
        if (reveal < 1.0f)
            g.reduceClipRegion(name.withWidth((jamWidth + foundryWidth + 2.0f) * reveal).expanded(0.0f, 4.0f).getSmallestIntegerContainer());
        g.setFont(font);
        g.setColour(juce::Colour(0xffefe6da));
        g.drawText("Jam", name.removeFromLeft(jamWidth), juce::Justification::centredLeft, false);
        juce::ColourGradient glow(juce::Colour(0xffffd27a), name.getX(), 0.0f, juce::Colour(0xffd8452a), name.getX() + foundryWidth, 0.0f, false);
        glow.addColour(0.55, juce::Colour(0xffff8a2e));
        g.setGradientFill(glow);
        g.drawText("Foundry", name, juce::Justification::centredLeft, false);
    }
    if (taglineAlpha > 0.0f)
    {
        g.setColour(juce::Colour(0xfff0843a).withMultipliedAlpha(juce::jlimit(0.0f, 1.0f, taglineAlpha)));
        g.setFont(taglineFont());
        g.drawText(tagline(), juce::Rectangle<float>(1.0f, 22.0f, size.x, 12.0f),
                   juce::Justification::centredLeft, false);
    }
}

juce::Rectangle<float> BrandLogo::markBounds(juce::Rectangle<int> brandArea)
{
    return brandArea.removeFromLeft(34).toFloat().withSizeKeepingCentre(32.0f, 37.0f);
}

juce::Rectangle<float> BrandLogo::wordmarkBounds(juce::Rectangle<int> brandArea)
{
    brandArea.removeFromLeft(34 + 9);
    const auto size = wordmarkSize();
    return juce::Rectangle<float>(static_cast<float>(brandArea.getX()), static_cast<float>(brandArea.getCentreY()) - size.y * 0.5f, size.x, size.y);
}

void BrandLogo::draw(juce::Graphics& g, juce::Rectangle<int> brandArea)
{
    drawMark(g, markBounds(brandArea));
    drawWordmark(g, wordmarkBounds(brandArea));
}

std::array<float, BrandLogo::barCount> BrandLogo::livelyBars(double time, float amount)
{
    std::array<float, barCount> bars {};
    for (int i = 0; i < barCount; ++i)
    {
        // Two slow waves per bar, out of step with its neighbours.
        const auto wave = 0.5 * std::sin(time * (2.1 + 0.37 * i) + 1.7 * i) + 0.5 * std::sin(time * (3.3 + 0.21 * i) + 0.9 * i);
        bars[static_cast<size_t>(i)] = 1.0f + amount * 0.28f * static_cast<float>(wave);
    }
    return bars;
}

juce::Point<float> BrandLogo::anvilTop(juce::Rectangle<float> bounds)
{
    auto pick = pickShape();
    const auto toBounds = pick.getTransformToScaleToFit(bounds.reduced(bounds.getWidth() / 32.0f), true);
    auto anvil = anvilShape();
    anvil.applyTransform(toBounds);
    return { anvil.getBounds().getCentreX(), anvil.getBounds().getY() };
}
} // namespace nam::ui
