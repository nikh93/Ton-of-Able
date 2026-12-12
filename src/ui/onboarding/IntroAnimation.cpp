#include "IntroAnimation.h"

#include <cmath>

#include "ui/components/AmberTheme.h"
#include "ui/components/BrandLogo.h"

namespace nam::ui
{
namespace
{
using Theme = AmberTheme;

// The timeline, in its own seconds: a style's pace says when each moment plays. What follows the
// blow runs in real seconds instead.
constexpr double outlineStart = 0.25, outlineTime = 0.95;
constexpr double barsStart = 0.75, barStagger = 0.07, barTime = 0.38;
constexpr double anvilStart = 1.0, anvilTime = 0.58;
constexpr double strike = 1.62;                        // the hammer blow
constexpr double nameStart = 1.72, nameTime = 0.55;
constexpr double flightStart = 2.6, flightTime = 0.8;  // the logo flies to the top bar
constexpr double landing = flightStart + flightTime;
constexpr double panelsStart = 0.42, panelStagger = 0.075, panelTime = 0.8;

float unit(double t, double start, double length)
{
    return static_cast<float>(juce::jlimit(0.0, 1.0, (t - start) / length));
}
float smooth(float x) { return x * x * (3.0f - 2.0f * x); }
float easeOut(float x) { const auto inverse = 1.0f - x; return 1.0f - inverse * inverse * inverse; }
float easeInOut(float x) { return x < 0.5f ? 4.0f * x * x * x : 1.0f - std::pow(-2.0f * x + 2.0f, 3.0f) / 2.0f; }
/** Overshoots a little before it settles. */
float easeOutBack(float x)
{
    constexpr float c1 = 1.70158f, c3 = c1 + 1.0f;
    return 1.0f + c3 * std::pow(x - 1.0f, 3.0f) + c1 * std::pow(x - 1.0f, 2.0f);
}

juce::Rectangle<float> between(juce::Rectangle<float> from, juce::Rectangle<float> to, float amount)
{
    return { from.getX() + (to.getX() - from.getX()) * amount, from.getY() + (to.getY() - from.getY()) * amount,
             from.getWidth() + (to.getWidth() - from.getWidth()) * amount, from.getHeight() + (to.getHeight() - from.getHeight()) * amount };
}
} // namespace

IntroAnimation::IntroAnimation(Scene sceneToPlay, Style style) : scene(std::move(sceneToPlay))
{
    if (style == Style::full)
        pace = { { 0.0, 0.0 }, { 7.5, duration } };
    else // forged in a moment, a breath for the sparks, then home
        pace = { { 0.0, 0.2 }, { 0.9, strike }, { 1.8, flightStart }, { 2.5, landing }, { 3.0, duration } };
    setOpaque(true);
    setWantsKeyboardFocus(true);
    // The same sparks every time. Scale bursts out sideways from under the hammer, low over the
    // anvil: many slow pieces, a few very fast ones, and the small ones burn out first.
    juce::Random random(20261211);
    constexpr auto pi = juce::MathConstants<float>::pi;
    for (int index = 0; index < 260; ++index)
    {
        const auto falling = index % 9 == 0; // drops over the anvil's edge
        const auto elevation = falling ? -random.nextFloat() * 0.3f : std::pow(random.nextFloat(), 1.7f) * 1.3f;
        const auto swiftness = std::pow(random.nextFloat(), 2.2f);
        const auto size = juce::jmap(random.nextFloat(), 0.8f, 2.1f) * (1.0f - 0.35f * swiftness);
        sparks.push_back({ Spark::Kind::scale, random.nextBool() ? -elevation : elevation - pi,
                           juce::jmap(swiftness, 240.0f, 1750.0f), juce::jmap(random.nextFloat(), 0.22f, 0.6f) + 0.22f * size,
                           size, random.nextFloat() * 0.045f, juce::jmap(random.nextFloat(), 1.7f, 3.3f),
                           random.nextFloat() * 2.0f * pi, index % 7 == 0 });
    }
    // Embers that rise a little, drift and take their time to go out.
    for (int index = 0; index < 22; ++index)
        sparks.push_back({ Spark::Kind::ember, juce::jmap(random.nextFloat(), -2.7f, -0.45f), juce::jmap(random.nextFloat(), 90.0f, 420.0f),
                           juce::jmap(random.nextFloat(), 1.1f, 2.3f), juce::jmap(random.nextFloat(), 1.3f, 2.3f), random.nextFloat() * 0.08f,
                           juce::jmap(random.nextFloat(), 3.0f, 4.5f), random.nextFloat() * 2.0f * pi, false });
    frames = std::make_unique<juce::VBlankAttachment>(this, [this] { tick(); });
}

IntroAnimation::~IntroAnimation() = default;

double IntroAnimation::timelineAt(double real) const
{
    for (size_t index = 1; index < pace.size(); ++index)
        if (real < pace[index].real)
            return juce::jmap(real, pace[index - 1].real, pace[index].real, pace[index - 1].timeline, pace[index].timeline);
    return pace.back().timeline;
}

double IntroAnimation::realAt(double timeline) const
{
    for (size_t index = 1; index < pace.size(); ++index)
        if (timeline < pace[index].timeline)
            return juce::jmap(timeline, pace[index - 1].timeline, pace[index].timeline, pace[index - 1].real, pace[index].real);
    return pace.back().real;
}

void IntroAnimation::showTime(double seconds)
{
    frozenAt = seconds;
    now = seconds;
    repaint();
}

void IntroAnimation::playFrom(double seconds)
{
    frozenAt = -1.0;
    now = seconds;
    startedAt = juce::Time::getMillisecondCounterHiRes() / 1000.0 - realAt(seconds);
    repaint();
}

void IntroAnimation::skip()
{
    if (frozenAt >= 0.0 || finished)
        return;
    // Straight to the landing, so the logo still arrives in its place.
    const auto clock = juce::Time::getMillisecondCounterHiRes() / 1000.0;
    if (now < flightStart)
        startedAt = clock - realAt(flightStart);
}

void IntroAnimation::tick()
{
    if (frozenAt >= 0.0 || finished)
        return;
    const auto clock = juce::Time::getMillisecondCounterHiRes() / 1000.0;
    if (startedAt < 0.0)
        startedAt = clock; // the clock starts with the first frame, not with the snapshots
    now = timelineAt(clock - startedAt);
    if (clock - startedAt >= length())
    {
        finished = true;
        if (onFinished)
            juce::MessageManager::callAsync([safe = juce::Component::SafePointer<IntroAnimation>(this)]
            {
                if (safe != nullptr && safe->onFinished)
                    safe->onFinished();
            });
        return;
    }
    repaint();
}

void IntroAnimation::drawApp(juce::Graphics& g, float opacity) const
{
    if (! scene.app.isValid() || opacity <= 0.0f)
        return;
    g.setOpacity(opacity);
    if (std::abs(scene.appScale - 1.0f) < 0.001f)
        g.drawImageAt(scene.app, 0, 0);
    else
        g.drawImageTransformed(scene.app, juce::AffineTransform::scale(1.0f / scene.appScale));
}

void IntroAnimation::paintApp(juce::Graphics& g, double t) const
{
    const auto bounds = getLocalBounds();
    Theme::fillBackdrop(g, bounds);

    // The assistant lets go: its page dims while its card stays as a glowing frame.
    const auto assistant = 1.0f - smooth(unit(t, 0.0, 0.6));
    if (scene.assistant.isValid() && assistant > 0.0f)
    {
        g.setOpacity(assistant);
        g.drawImage(scene.assistant, bounds.toFloat());
    }

    // The bars slide in from the edges of the window.
    const auto bars = easeOut(unit(t, 0.95, 0.6));
    if (bars > 0.0f)
    {
        const auto slide = [&](juce::Rectangle<int> bar, int direction)
        {
            juce::Graphics::ScopedSaveState state(g);
            const auto offset = juce::roundToInt(static_cast<float>(direction * bar.getHeight()) * (1.0f - bars));
            g.reduceClipRegion(bar.translated(0, offset));
            g.addTransform(juce::AffineTransform::translation(0.0f, static_cast<float>(offset)));
            drawApp(g, bars);
        };
        slide(scene.topBar, -1);
        slide(scene.statusBar, 1);
    }

    // The card pours into the panels of the app, one after the other.
    const auto source = scene.assistantCard.toFloat();
    for (size_t index = 0; index < scene.panels.size(); ++index)
    {
        const auto start = panelsStart + panelStagger * static_cast<double>(index);
        const auto raw = unit(t, start, panelTime);
        if (raw <= 0.0f)
            continue;
        const auto target = scene.panels[index].toFloat();
        const auto shape = between(source, target, easeInOut(raw));
        const auto arrived = raw >= 1.0f;
        const auto cooled = smooth(unit(t, start + panelTime * 0.7, 0.9));

        // The panel's surface, then the real interface inside it.
        g.setColour(Theme::surface().withAlpha(0.35f + 0.65f * smooth(raw)));
        AmberTheme::fillRounded(g, shape, Theme::cardRadius);
        const auto content = smooth(unit(t, start + panelTime - 0.05, 0.55));
        if (arrived && content > 0.0f)
        {
            juce::Graphics::ScopedSaveState state(g);
            juce::Path clip;
            clip.addPath(AmberTheme::roundedShape(target.expanded(1.0f), Theme::cardRadius));
            g.reduceClipRegion(clip);
            drawApp(g, content);
        }
        // Its frame glows like metal fresh from the mould and cools to a hairline.
        const auto hot = 1.0f - cooled;
        if (hot > 0.0f)
        {
            g.setColour(Theme::amber().withAlpha(0.12f * hot));
            AmberTheme::strokeRounded(g, shape.expanded(2.5f), Theme::cardRadius + 2.5f, 5.0f);
            g.setColour(Theme::amberBright().interpolatedWith(juce::Colours::white, 0.35f * (1.0f - raw)).withAlpha(0.95f * hot));
            AmberTheme::strokeRounded(g, shape, Theme::cardRadius, 1.6f);
        }
    }
    // The card itself, until its last part has left.
    const auto cardGlow = 1.0f - smooth(unit(t, panelsStart, panelTime * 0.8));
    if (cardGlow > 0.0f && ! source.isEmpty())
    {
        g.setColour(Theme::amberBright().withAlpha(0.9f * cardGlow * smooth(unit(t, 0.0, 0.35))));
        AmberTheme::strokeRounded(g, source, 14.0f, 1.8f);
    }

    // At the end the whole window is exactly the app.
    drawApp(g, smooth(unit(t, 2.05, 0.55)));
}

void IntroAnimation::paintSparks(juce::Graphics& g, double t, juce::Point<float> origin, float brightness) const
{
    if (t < strike || brightness <= 0.0f)
        return;
    // Sparks fall as fast as sparks fall, however slowly the rest plays.
    const auto since = static_cast<float>(realAt(t) - realAt(strike));
    constexpr float gravity = 980.0f, exposure = 0.028f, starTime = 0.2f;
    const auto scale = juce::jmax(0.7f, static_cast<float>(getHeight()) / 900.0f);
    // From white heat through yellow and orange to a dying red.
    const auto glow = [](float cooled)
    {
        const juce::Colour white(0xfffffbe8), yellow(0xffffd76a), orange(0xffff8a2a), red(0xffc4321a);
        return cooled < 0.15f ? white
             : cooled < 0.4f ? white.interpolatedWith(yellow, (cooled - 0.15f) / 0.25f)
             : cooled < 0.72f ? yellow.interpolatedWith(orange, (cooled - 0.4f) / 0.32f)
                              : orange.interpolatedWith(red, (cooled - 0.72f) / 0.28f);
    };
    for (const auto& spark : sparks)
    {
        const auto age = since - spark.delay;
        if (age <= 0.0f || age >= spark.life + (spark.bursts ? starTime : 0.0f))
            continue;
        const auto ember = spark.kind == Spark::Kind::ember;
        const auto weight = ember ? 0.2f : 1.0f;
        const auto position = [&](float time)
        {
            // Thrown, slowed by the air, pulled down into an arc.
            const auto slowed = (1.0f - std::exp(-spark.drag * time)) / spark.drag;
            auto point = origin + juce::Point<float>(std::cos(spark.angle) * spark.speed * scale * slowed,
                                                     std::sin(spark.angle) * spark.speed * scale * slowed
                                                         + gravity * weight * scale * (time - slowed) / spark.drag);
            if (ember)
                point.x += std::sin(time * 4.0f + spark.phase) * 7.0f * scale * juce::jmin(1.0f, time);
            return point;
        };
        if (age >= spark.life)
        {
            // It breaks apart: a small star of fragments, gone at once.
            const auto starAge = age - spark.life;
            const auto centre = position(spark.life);
            const auto fade = 1.0f - starAge / starTime;
            for (int ray = 0; ray < 3; ++ray)
            {
                const auto direction = spark.phase * (1.0f + 0.37f * static_cast<float>(ray)) + static_cast<float>(ray) * 2.3f;
                const auto reach = [&](float time) { return 16.0f * scale * (1.0f - std::exp(-9.0f * juce::jmax(0.0f, time))) * (0.45f + 0.4f * static_cast<float>(ray)); };
                const auto along = juce::Point<float>(std::cos(direction), std::sin(direction));
                const auto drop = juce::Point<float>(0.0f, 0.5f * gravity * scale * starAge * starAge);
                g.setColour(juce::Colour(0xffffe7a0).withAlpha(fade * fade * brightness));
                g.drawLine(juce::Line<float>(centre + along * reach(starAge - 0.03f) + drop, centre + along * reach(starAge) + drop), spark.size * 0.55f);
            }
            continue;
        }
        const auto fraction = age / spark.life;
        const auto flicker = ember ? 0.6f + 0.4f * std::sin(age * 23.0f + spark.phase) * std::sin(age * 7.3f + spark.phase * 2.0f)
                                   : 0.85f + 0.15f * std::sin(age * 55.0f + spark.phase);
        const auto alpha = juce::jlimit(0.0f, 1.0f, (1.0f - fraction * fraction * fraction) * flicker) * brightness;
        const auto colour = glow(ember ? 0.35f + 0.65f * fraction : fraction);
        const auto head = position(age);
        const auto tail = position(juce::jmax(0.0f, age - exposure));
        // The halo of its light, then the streak the eye sees: thin and dim behind, bright in front.
        g.setColour(colour.withAlpha(0.16f * alpha));
        g.drawLine(juce::Line<float>(tail, head), spark.size * 4.5f);
        auto from = tail;
        for (int part = 1; part <= 3; ++part)
        {
            const auto to = position(juce::jmax(0.0f, age - exposure * (1.0f - static_cast<float>(part) / 3.0f)));
            g.setColour(colour.withAlpha(alpha * (part == 1 ? 0.25f : part == 2 ? 0.6f : 1.0f)));
            g.drawLine(juce::Line<float>(from, to), spark.size * (0.4f + 0.2f * static_cast<float>(part)));
            from = to;
        }
        const auto core = spark.size * (ember ? 1.5f : 1.2f);
        g.setColour(colour.interpolatedWith(juce::Colours::white, 0.5f * (1.0f - fraction)).withAlpha(alpha));
        g.fillEllipse(juce::Rectangle<float>(core, core).withCentre(head));
    }
}

void IntroAnimation::paintLogo(juce::Graphics& g, double t) const
{
    const auto bounds = getLocalBounds().toFloat();
    const auto flight = easeInOut(unit(t, flightStart, flightTime));

    // The stage darkens around the forge and lights up again as the logo leaves.
    // The app stays in the half-dark behind it until then.
    const auto dim = smooth(unit(t, 0.05, 0.55)) * (1.0f - smooth(unit(t, flightStart + 0.05, flightTime * 0.85)));
    const auto stage = juce::Point<float>(bounds.getCentreX(), bounds.getHeight() * 0.43f);
    if (dim > 0.0f)
    {
        juce::ColourGradient shade(juce::Colour(0xff0a0807).withAlpha(0.9f * dim), stage.x, stage.y,
                                   juce::Colour(0xff0a0807).withAlpha(0.72f * dim), stage.x, stage.y + bounds.getWidth() * 0.62f, true);
        g.setGradientFill(shade);
        g.fillRect(bounds);
    }

    // Large in the middle, at home in the top bar.
    const auto markHeight = juce::jlimit(170.0f, 300.0f, bounds.getHeight() * 0.3f);
    const auto bigMark = juce::Rectangle<float>(markHeight * 32.0f / 37.0f, markHeight).withCentre(stage);
    const auto wordSize = BrandLogo::wordmarkSize();
    const auto wordScale = markHeight / 37.0f * 0.5f;
    const auto bigWord = juce::Rectangle<float>(wordSize.x * wordScale, wordSize.y * wordScale)
                             .withCentre({ stage.x, bigMark.getBottom() + 26.0f + wordSize.y * wordScale * 0.5f });
    const auto homeMark = BrandLogo::markBounds(scene.brandArea);
    const auto homeWord = BrandLogo::wordmarkBounds(scene.brandArea);

    // The blow: everything is white-hot for a moment and jolts.
    // The blow keeps its real speed (sinceBlow); the metal cools with the timeline (sinceStrike).
    const auto sinceStrike = static_cast<float>(t - strike);
    const auto sinceBlow = static_cast<float>(realAt(t) - realAt(strike));
    const auto struck = sinceStrike >= 0.0f;
    const auto jolt = struck ? std::exp(-sinceBlow * 9.0f) : 0.0f;
    // It locks into place with a small jolt of its own.
    const auto sinceLanding = static_cast<float>(realAt(t) - realAt(landing));
    const auto landed = t >= landing;
    const auto grow = 1.0f + 0.07f * jolt + (landed ? 0.16f * std::exp(-sinceLanding * 13.0f) : 0.0f);
    auto mark = between(bigMark, homeMark, flight);
    mark = mark.withSizeKeepingCentre(mark.getWidth() * grow, mark.getHeight() * grow);

    BrandLogo::Pose pose;
    pose.alpha = smooth(unit(t, 0.2, 0.3));
    pose.outline = easeInOut(unit(t, outlineStart, outlineTime));
    pose.anvil = easeOut(unit(t, anvilStart, anvilTime));
    // Once the pick is drawn, the light wanders around the metal: half a turn, done before the
    // logo leaves, so it flies as it always looks.
    const auto outlineEnd = outlineStart + outlineTime;
    pose.sheen = juce::MathConstants<float>::pi * easeInOut(unit(t, outlineEnd, flightStart - outlineEnd));
    // Molten while it fills, white at the blow, cold on arrival.
    const auto molten = 0.4f * smooth(unit(t, anvilStart, anvilTime));
    pose.heat = (struck ? juce::jmax(molten * std::exp(-sinceStrike * 1.3f), std::exp(-sinceStrike * 2.6f)) : molten) * (1.0f - flight);
    // The blow sets the bars going like a real level meter: fast and in green, yellow and red.
    // Then they slow down (the extra time is the integral of that speed) and turn to gold.
    const auto meterTime = static_cast<float>(realAt(strike + 0.9) - realAt(strike));
    const auto meterPast = struck ? juce::jmin(1.0f, sinceBlow / meterTime) : 0.0f;
    const auto rush = 8.0f * meterTime / 3.0f * (1.0f - std::pow(1.0f - meterPast, 3.0f));
    pose.meter = struck ? smooth(unit(sinceBlow, 0.03, 0.1)) * (1.0f - smooth(unit(meterPast, 0.5, 0.5))) * (1.0f - flight) : 0.0f;
    const auto lively = BrandLogo::livelyBars((realAt(t) + rush) * 1.5, struck ? 1.6f * std::exp(-sinceStrike * 1.2f) * (1.0f - flight) : 0.0f);
    for (int index = 0; index < BrandLogo::barCount; ++index)
    {
        const auto raw = unit(t, barsStart + barStagger * index, barTime);
        pose.bars[static_cast<size_t>(index)] = raw <= 0.0f ? 0.0f : easeOutBack(raw) * lively[static_cast<size_t>(index)];
    }

    const auto origin = BrandLogo::anvilTop(bigMark);
    if (struck)
    {
        // A flash, then two rings that run to the edges of the window.
        const auto flash = juce::jmax(0.0f, 1.0f - sinceBlow / 0.2f);
        if (flash > 0.0f)
        {
            juce::ColourGradient light(juce::Colour(0xfffff3c9).withAlpha(0.5f * flash), origin.x, origin.y,
                                       juce::Colour(0x00ffb03b), origin.x, origin.y + bounds.getWidth() * 0.55f, true);
            g.setGradientFill(light);
            g.fillRect(bounds);
        }
        for (int ring = 0; ring < 2; ++ring)
        {
            const auto progress = unit(sinceBlow, 0.11 * ring, 1.0 + 0.2 * ring);
            if (progress <= 0.0f || progress >= 1.0f)
                continue;
            const auto radius = easeOut(progress) * juce::jmax(bounds.getWidth(), bounds.getHeight()) * 0.78f;
            const auto fade = (1.0f - progress) * (1.0f - progress);
            g.setColour((ring == 0 ? Theme::amberBright() : Theme::amber()).withAlpha((ring == 0 ? 0.75f : 0.35f) * fade));
            g.drawEllipse(juce::Rectangle<float>(radius * 2.0f, radius * 2.0f).withCentre(origin), 1.5f + 9.0f * fade);
        }
    }

    BrandLogo::drawMark(g, mark, pose);
    // Whatever still glows goes out as the logo leaves.
    paintSparks(g, t, origin, 1.0f - flight);
    BrandLogo::drawWordmark(g, between(bigWord, homeWord, flight), easeOut(unit(t, nameStart, nameTime)), smooth(unit(t, nameStart + 0.3, 0.4)));

    // A light passes from left to right: it shows in the logo only, not on what lies behind it.
    const auto glint = landed ? unit(sinceLanding, 0.05, 0.42) : 0.0f;
    if (glint > 0.0f && glint < 1.0f)
    {
        const auto area = homeMark.getUnion(homeWord).expanded(3.0f).getSmallestIntegerContainer();
        const auto pixels = g.getInternalContext().getPhysicalPixelScaleFactor();
        if (logoMask.isNull() || std::abs(logoMaskScale - pixels) > 0.001f)
        {
            logoMaskScale = pixels;
            logoMask = juce::Image(juce::Image::ARGB, juce::jmax(1, juce::roundToInt(static_cast<float>(area.getWidth()) * pixels)),
                                   juce::jmax(1, juce::roundToInt(static_cast<float>(area.getHeight()) * pixels)), true);
            juce::Graphics mask(logoMask);
            mask.addTransform(juce::AffineTransform::translation(static_cast<float>(-area.getX()), static_cast<float>(-area.getY())).scaled(pixels));
            BrandLogo::drawMark(mask, homeMark);
            BrandLogo::drawWordmark(mask, homeWord);
        }
        juce::Graphics::ScopedSaveState state(g);
        g.reduceClipRegion(logoMask, juce::AffineTransform::scale(1.0f / pixels).translated(static_cast<float>(area.getX()), static_cast<float>(area.getY())));
        constexpr float reach = 24.0f; // half the width of the light, slanted like a reflection
        const auto centre = static_cast<float>(area.getX()) - reach + (static_cast<float>(area.getWidth()) + 2.0f * reach) * smooth(glint);
        const auto middle = static_cast<float>(area.getCentreY());
        juce::ColourGradient light(juce::Colour(0x00ffffff), centre - reach, middle - reach * 0.35f,
                                   juce::Colour(0x00ffffff), centre + reach, middle + reach * 0.35f, false);
        light.addColour(0.35, juce::Colour(0xfffff3c9).withAlpha(0.25f));
        light.addColour(0.5, juce::Colours::white.withAlpha(0.95f));
        light.addColour(0.65, juce::Colour(0xfffff3c9).withAlpha(0.25f));
        g.setGradientFill(light);
        g.fillRect(area);
    }
}

void IntroAnimation::paint(juce::Graphics& g)
{
    const auto t = frozenAt >= 0.0 ? frozenAt : now;
    paintApp(g, t);
    paintLogo(g, t);
}
} // namespace nam::ui
