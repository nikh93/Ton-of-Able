#include "IntroAnimation.h"

#include <cmath>

#include "ui/components/AmberTheme.h"
#include "ui/components/BrandLogo.h"

namespace nam::ui
{
namespace
{
using Theme = AmberTheme;

// The timeline, in seconds.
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

IntroAnimation::IntroAnimation(Scene sceneToPlay) : scene(std::move(sceneToPlay))
{
    setOpaque(true);
    setWantsKeyboardFocus(true);
    // The same sparks every time: a fan upwards from the anvil, a few all round.
    juce::Random random(20261211);
    for (int index = 0; index < 150; ++index)
    {
        const auto upward = index % 5 != 0;
        sparks.push_back({ upward ? juce::jmap(random.nextFloat(), -2.75f, -0.4f) : random.nextFloat() * juce::MathConstants<float>::twoPi,
                           juce::jmap(std::pow(random.nextFloat(), 1.6f), 190.0f, 1050.0f),
                           juce::jmap(random.nextFloat(), 0.45f, 1.35f), juce::jmap(random.nextFloat(), 1.2f, 2.8f),
                           random.nextFloat() * 0.07f, false });
    }
    for (int index = 0; index < 26; ++index)
        sparks.push_back({ random.nextFloat() * juce::MathConstants<float>::twoPi, juce::jmap(random.nextFloat(), 60.0f, 260.0f),
                           juce::jmap(random.nextFloat(), 0.25f, 0.6f), juce::jmap(random.nextFloat(), 0.9f, 1.7f), random.nextFloat() * 0.04f, true });
    frames = std::make_unique<juce::VBlankAttachment>(this, [this] { tick(); });
}

IntroAnimation::~IntroAnimation() = default;

void IntroAnimation::showTime(double seconds)
{
    frozenAt = seconds;
    now = seconds;
    repaint();
}

void IntroAnimation::skip()
{
    if (frozenAt >= 0.0 || finished)
        return;
    // Straight to the landing, so the logo still arrives in its place.
    const auto clock = juce::Time::getMillisecondCounterHiRes() / 1000.0;
    if (now < flightStart)
        startedAt = clock - flightStart;
}

void IntroAnimation::tick()
{
    if (frozenAt >= 0.0 || finished)
        return;
    const auto clock = juce::Time::getMillisecondCounterHiRes() / 1000.0;
    if (startedAt < 0.0)
        startedAt = clock; // the clock starts with the first frame, not with the snapshots
    now = clock - startedAt;
    if (now >= duration)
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

void IntroAnimation::paintSparks(juce::Graphics& g, double t, juce::Point<float> origin, bool atLanding) const
{
    const auto base = atLanding ? landing - 0.03 : strike;
    if (t < base)
        return;
    constexpr float gravity = 1150.0f;
    const auto scale = atLanding ? 1.0f : juce::jmax(0.7f, static_cast<float>(getHeight()) / 900.0f);
    for (const auto& spark : sparks)
    {
        if (spark.landing != atLanding)
            continue;
        const auto age = static_cast<float>(t - base) - spark.delay;
        if (age <= 0.0f || age >= spark.life)
            continue;
        const auto position = [&](float time)
        {
            // Air slows a spark down, gravity pulls it into an arc.
            const auto travel = spark.speed * scale * (1.0f - std::exp(-2.4f * time)) / 2.4f;
            return origin + juce::Point<float>(std::cos(spark.angle) * travel, std::sin(spark.angle) * travel + 0.5f * gravity * scale * time * time * 0.45f);
        };
        const auto fraction = age / spark.life;
        const auto head = position(age);
        const auto tail = position(juce::jmax(0.0f, age - 0.035f));
        // White-hot, then yellow, orange and a dying red.
        const auto colour = fraction < 0.2f ? juce::Colour(0xfffff3c9)
                          : fraction < 0.55f ? juce::Colour(0xffffb03b).interpolatedWith(juce::Colour(0xfffff3c9), 1.0f - (fraction - 0.2f) / 0.35f)
                                             : juce::Colour(0xffe4572b).interpolatedWith(juce::Colour(0xffffb03b), 1.0f - (fraction - 0.55f) / 0.45f);
        const auto alpha = 1.0f - fraction * fraction;
        g.setColour(colour.withAlpha(0.25f * alpha));
        g.drawLine(juce::Line<float>(tail, head), spark.size * 3.2f);
        g.setColour(colour.withAlpha(alpha));
        g.drawLine(juce::Line<float>(tail, head), spark.size);
    }
}

void IntroAnimation::paintLogo(juce::Graphics& g, double t) const
{
    const auto bounds = getLocalBounds().toFloat();
    const auto flight = easeInOut(unit(t, flightStart, flightTime));

    // The stage darkens around the forge and lights up again as the logo leaves.
    const auto dim = smooth(unit(t, 0.05, 0.55)) * (1.0f - smooth(unit(t, flightStart - 0.15, 0.7)));
    const auto stage = juce::Point<float>(bounds.getCentreX(), bounds.getHeight() * 0.43f);
    if (dim > 0.0f)
    {
        juce::ColourGradient shade(juce::Colour(0xff0a0807).withAlpha(0.86f * dim), stage.x, stage.y,
                                   juce::Colour(0xff0a0807).withAlpha(0.42f * dim), stage.x, stage.y + bounds.getWidth() * 0.62f, true);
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
    const auto sinceStrike = static_cast<float>(t - strike);
    const auto struck = sinceStrike >= 0.0f;
    const auto jolt = struck ? std::exp(-sinceStrike * 9.0f) : 0.0f;
    auto mark = between(bigMark, homeMark, flight);
    mark = mark.withSizeKeepingCentre(mark.getWidth() * (1.0f + 0.07f * jolt), mark.getHeight() * (1.0f + 0.07f * jolt));

    BrandLogo::Pose pose;
    pose.alpha = smooth(unit(t, 0.2, 0.3));
    pose.outline = easeInOut(unit(t, outlineStart, outlineTime));
    pose.anvil = easeOut(unit(t, anvilStart, anvilTime));
    // Molten while it fills, white at the blow, cold on arrival.
    const auto molten = 0.4f * smooth(unit(t, anvilStart, anvilTime));
    pose.heat = (struck ? juce::jmax(molten * std::exp(-sinceStrike * 1.3f), std::exp(-sinceStrike * 2.6f)) : molten) * (1.0f - flight);
    const auto lively = BrandLogo::livelyBars(t * 1.5, struck ? 1.6f * std::exp(-sinceStrike * 1.5f) * (1.0f - flight) : 0.0f);
    for (int index = 0; index < BrandLogo::barCount; ++index)
    {
        const auto raw = unit(t, barsStart + barStagger * index, barTime);
        pose.bars[static_cast<size_t>(index)] = raw <= 0.0f ? 0.0f : easeOutBack(raw) * lively[static_cast<size_t>(index)];
    }

    const auto origin = BrandLogo::anvilTop(bigMark);
    if (struck)
    {
        // A flash, then two rings that run to the edges of the window.
        const auto flash = juce::jmax(0.0f, 1.0f - sinceStrike / 0.2f);
        if (flash > 0.0f)
        {
            juce::ColourGradient light(juce::Colour(0xfffff3c9).withAlpha(0.5f * flash), origin.x, origin.y,
                                       juce::Colour(0x00ffb03b), origin.x, origin.y + bounds.getWidth() * 0.55f, true);
            g.setGradientFill(light);
            g.fillRect(bounds);
        }
        for (int ring = 0; ring < 2; ++ring)
        {
            const auto progress = unit(t, strike + 0.11 * ring, 1.0 + 0.2 * ring);
            if (progress <= 0.0f || progress >= 1.0f)
                continue;
            const auto radius = easeOut(progress) * juce::jmax(bounds.getWidth(), bounds.getHeight()) * 0.78f;
            const auto fade = (1.0f - progress) * (1.0f - progress);
            g.setColour((ring == 0 ? Theme::amberBright() : Theme::amber()).withAlpha((ring == 0 ? 0.75f : 0.35f) * fade));
            g.drawEllipse(juce::Rectangle<float>(radius * 2.0f, radius * 2.0f).withCentre(origin), 1.5f + 9.0f * fade);
        }
    }

    // In flight the logo draws a short trail of itself.
    if (flight > 0.0f && flight < 1.0f)
        for (int ghost = 3; ghost >= 1; --ghost)
        {
            auto trail = pose;
            trail.alpha = 0.16f / static_cast<float>(ghost) * std::sin(flight * juce::MathConstants<float>::pi);
            trail.heat = 0.6f;
            BrandLogo::drawMark(g, between(bigMark, homeMark, easeInOut(unit(t - 0.04 * ghost, flightStart, flightTime))), trail);
        }
    BrandLogo::drawMark(g, mark, pose);
    paintSparks(g, t, origin, false);
    BrandLogo::drawWordmark(g, between(bigWord, homeWord, flight), easeOut(unit(t, nameStart, nameTime)), smooth(unit(t, nameStart + 0.3, 0.4)));
    paintSparks(g, t, homeMark.getCentre(), true);
}

void IntroAnimation::paint(juce::Graphics& g)
{
    const auto t = frozenAt >= 0.0 ? frozenAt : now;
    paintApp(g, t);
    paintLogo(g, t);
}
} // namespace nam::ui
