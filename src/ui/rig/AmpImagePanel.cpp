#include "AmpImagePanel.h"

#include "ui/components/AmberTheme.h"
#include "ui/components/Icons.h"

namespace nam::ui
{
namespace
{
using Theme = AmberTheme;

juce::String utf8(const char* text) { return juce::String(juce::CharPointer_UTF8(text)); }

/** Shrinks in halves first: one big step would skip pixels and shimmer. */
juce::Image downscaled(const juce::Image& source, int width, int height)
{
    width = juce::jmax(1, width);
    height = juce::jmax(1, height);
    auto image = source;
    while (image.getWidth() >= width * 2 && image.getHeight() >= height * 2)
        image = image.rescaled(image.getWidth() / 2, image.getHeight() / 2, juce::Graphics::mediumResamplingQuality);
    if (image.getWidth() != width || image.getHeight() != height)
        image = image.rescaled(width, height, juce::Graphics::highResamplingQuality);
    return image;
}

juce::Image withLongestSide(const juce::Image& source, int longest)
{
    const auto scale = static_cast<double>(longest) / juce::jmax(source.getWidth(), source.getHeight());
    if (scale >= 1.0)
        return source;
    return downscaled(source, juce::roundToInt(source.getWidth() * scale), juce::roundToInt(source.getHeight() * scale));
}

float smooth(float x)
{
    x = juce::jlimit(0.0f, 1.0f, x);
    return x * x * (3.0f - 2.0f * x);
}

constexpr float collapseButtonSize = 26.0f;
} // namespace

AmpImagePanel::AmpImagePanel() : frames(this, [this] { tick(); })
{
    setMouseCursor(juce::MouseCursor::PointingHandCursor);
    setRepaintsOnMouseActivity(false);
}

void AmpImagePanel::prepare(Slot& slot)
{
    slot.medium = slot.thumb = slot.backdrop = slot.fitted = {};
    const auto& image = slot.content.image;
    if (! image.isValid())
        return;
    slot.medium = withLongestSide(image, 640);
    slot.thumb = withLongestSide(slot.medium, 128);
    slot.backdrop = withLongestSide(slot.thumb, 40).createCopy();
    juce::ImageConvolutionKernel blur(5);
    blur.createGaussianBlur(1.8f);
    blur.applyToImage(slot.backdrop, slot.backdrop, slot.backdrop.getBounds());
}

void AmpImagePanel::setContent(Content next)
{
    const auto sameAmp = next.key == current.content.key;
    const auto samePicture = sameAmp && next.image == current.content.image;
    if (samePicture)
    {
        // Only the texts around the picture changed.
        const auto prepared = current;
        current.content = std::move(next);
        current.medium = prepared.medium;
        current.thumb = prepared.thumb;
        current.backdrop = prepared.backdrop;
        current.fitted = prepared.fitted;
        repaint();
        return;
    }
    previous = std::move(current);
    current = {};
    current.content = std::move(next);
    prepare(current);
    fade = isShowing() ? 0.0f : 1.0f;
    lastTick = 0.0;
    repaint();
}

void AmpImagePanel::setReveal(float amount)
{
    if (juce::approximatelyEqual(amount, revealAmount))
        return;
    revealAmount = amount;
    repaint();
}

void AmpImagePanel::finishFade()
{
    fade = 1.0f;
    previous = {};
    repaint();
}

void AmpImagePanel::tick()
{
    const auto now = juce::Time::getMillisecondCounterHiRes() / 1000.0;
    const auto elapsed = lastTick > 0.0 ? juce::jlimit(0.0, 0.1, now - lastTick) : 0.0;
    lastTick = now;
    if (fade < 1.0f)
    {
        fade = juce::jmin(1.0f, fade + static_cast<float>(elapsed / 0.26));
        if (fade >= 1.0f)
            previous = {};
        repaint();
    }
    else if (current.content.busy && ! current.content.image.isValid() && revealAmount > 0.05f && isShowing())
        repaint(); // the placeholder breathes while the picture is looked up
}

//==============================================================================
void AmpImagePanel::paint(juce::Graphics& g)
{
    const auto reveal = juce::jlimit(0.0f, 1.0f, revealAmount);
    const auto area = getLocalBounds().toFloat();
    const auto radius = juce::jmap(reveal, 5.0f, 11.0f);
    juce::Path shape;
    shape.addPath(AmberTheme::roundedShape(area, radius));
    {
        juce::Graphics::ScopedSaveState state(g);
        g.reduceClipRegion(shape);
        g.fillAll(Theme::well());
        if (fade < 1.0f)
            drawSlot(g, previous, area, reveal, 1.0f);
        drawSlot(g, current, area, reveal, smooth(fade));
        if (reveal > 0.4f)
            drawOverlay(g, area, smooth((reveal - 0.4f) / 0.6f));
        // A lit top edge, as on the cards.
        g.setGradientFill(juce::ColourGradient(juce::Colours::white.withAlpha(0.07f * reveal), 0.0f, 0.0f,
                                               juce::Colours::transparentWhite, 0.0f, 26.0f, false));
        g.fillRect(area.withHeight(26.0f));
    }
    const auto inviting = hovered && ! isOpen();
    g.setColour(inviting ? Theme::amber() : juce::Colours::white.withAlpha(0.12f));
    AmberTheme::strokeRounded(g, area.reduced(0.5f), radius, inviting ? 1.4f : 1.0f);
}

void AmpImagePanel::drawSlot(juce::Graphics& g, Slot& slot, juce::Rectangle<float> area, float reveal, float alpha)
{
    if (alpha <= 0.0f)
        return;
    const auto& source = slot.content.image;
    if (! source.isValid())
    {
        drawPlaceholder(g, slot, area, reveal, alpha);
        return;
    }

    const auto imageWidth = static_cast<float>(source.getWidth()), imageHeight = static_cast<float>(source.getHeight());
    const auto cover = juce::jmax(area.getWidth() / imageWidth, area.getHeight() / imageHeight);
    const auto contain = juce::jmin(area.getWidth() / imageWidth, area.getHeight() / imageHeight);
    // Filling the frame may cut a little; when it would cut a lot (a tall photo in a
    // wide frame), the whole picture is shown on a blurred copy of itself instead.
    const auto shown = (area.getWidth() * area.getHeight()) / (imageWidth * cover * imageHeight * cover);
    const auto letterbox = juce::jlimit(0.0f, 1.0f, (0.8f - shown) / 0.16f) * smooth(reveal);
    const auto scale = cover + (contain - cover) * letterbox;
    const auto target = juce::Rectangle<float>(imageWidth * scale, imageHeight * scale).withCentre(area.getCentre());

    if (letterbox > 0.001f && slot.backdrop.isValid())
    {
        g.setOpacity(alpha);
        g.setImageResamplingQuality(juce::Graphics::mediumResamplingQuality);
        g.drawImage(slot.backdrop, area.expanded(area.getWidth() * 0.08f, area.getHeight() * 0.08f), juce::RectanglePlacement::fillDestination);
        g.setColour(juce::Colours::black.withAlpha(0.45f * alpha));
        g.fillRect(area);
    }

    const auto pixels = static_cast<float>(g.getInternalContext().getPhysicalPixelScaleFactor());
    const auto neededWidth = target.getWidth() * pixels;
    const auto settled = reveal >= 0.995f && alpha >= 1.0f;
    const juce::Image* drawn = &source;
    if (reveal <= 0.02f && static_cast<float>(slot.thumb.getWidth()) >= neededWidth * 0.9f)
        drawn = &slot.thumb;
    else if (settled && neededWidth < imageWidth * 0.95f)
    {
        const auto width = juce::roundToInt(neededWidth), height = juce::roundToInt(target.getHeight() * pixels);
        if (! slot.fitted.isValid() || std::abs(slot.fitted.getWidth() - width) > 1)
            slot.fitted = downscaled(source, width, height);
        drawn = &slot.fitted;
    }
    else if (! settled && static_cast<float>(slot.medium.getWidth()) >= neededWidth * 0.7f)
        drawn = &slot.medium;

    g.setOpacity(alpha);
    g.setImageResamplingQuality(settled ? juce::Graphics::highResamplingQuality : juce::Graphics::mediumResamplingQuality);
    g.drawImage(*drawn, target);
}

void AmpImagePanel::drawPlaceholder(juce::Graphics& g, const Slot& slot, juce::Rectangle<float> area, float reveal, float alpha)
{
    g.setGradientFill(juce::ColourGradient(Theme::surfaceRaised().withMultipliedAlpha(alpha), area.getCentreX(), area.getY(),
                                           Theme::well().withMultipliedAlpha(alpha), area.getCentreX(), area.getBottom(), false));
    g.fillRect(area);

    const auto open = smooth(reveal);
    const auto pulse = slot.content.busy ? 0.6f + 0.4f * static_cast<float>(std::sin(juce::Time::getMillisecondCounterHiRes() / 1000.0 * 3.2)) : 1.0f;
    const auto glyph = juce::jmap(open, juce::jmin(area.getWidth(), area.getHeight()) * 0.7f,
                                  juce::jmin(area.getWidth() * 0.34f, area.getHeight() * 0.3f, 96.0f));
    const auto textHeight = 44.0f * open;
    const auto centre = area.getCentre().translated(0.0f, -(textHeight * 0.5f + 14.0f * open));
    drawIcon(g, Icon::amp, juce::Rectangle<float>(glyph, glyph).withCentre(centre),
             Theme::faintText().withMultipliedAlpha(alpha * pulse));

    if (open > 0.3f)
    {
        const auto textAlpha = alpha * smooth((open - 0.3f) / 0.7f);
        auto text = juce::Rectangle<float>(area.getWidth() - 28.0f, 44.0f).withCentre({ area.getCentreX(), centre.y + glyph * 0.5f + 30.0f });
        g.setColour(Theme::subduedText().withMultipliedAlpha(textAlpha));
        g.setFont(Theme::font(13.5f));
        g.drawFittedText(slot.content.message, text.removeFromTop(20.0f).toNearestInt(), juce::Justification::centred, 1, 0.8f);
        g.setColour(Theme::faintText().withMultipliedAlpha(textAlpha));
        g.setFont(Theme::font(12.0f));
        g.drawFittedText(slot.content.hint, text.toNearestInt(), juce::Justification::centredTop, 2, 0.8f);
    }
}

juce::Rectangle<float> AmpImagePanel::creditArea() const
{
    const auto& content = current.content;
    if (content.credit.isEmpty() || ! content.image.isValid())
        return {};
    const auto area = getLocalBounds().toFloat();
    const auto width = juce::jmin(area.getWidth() - 28.0f,
                                  juce::GlyphArrangement::getStringWidth(Theme::font(12.0f), content.credit) + 4.0f);
    return { 14.0f, area.getBottom() - 30.0f, width, 20.0f };
}

void AmpImagePanel::drawOverlay(juce::Graphics& g, juce::Rectangle<float> area, float alpha)
{
    const auto& content = current.content;
    const auto hasPicture = content.image.isValid();
    if (hasPicture)
    {
        // The name stays readable on any photo.
        const auto shade = juce::jmin(96.0f, area.getHeight() * 0.5f);
        g.setGradientFill(juce::ColourGradient(juce::Colours::transparentBlack, 0.0f, area.getBottom() - shade,
                                               juce::Colours::black.withAlpha(0.82f * alpha), 0.0f, area.getBottom(), false));
        g.fillRect(area.withTop(area.getBottom() - shade));
    }

    const auto credit = creditArea();
    auto name = juce::Rectangle<float>(14.0f, area.getBottom() - (credit.isEmpty() ? 34.0f : 52.0f), area.getWidth() - 28.0f, 22.0f);
    g.setColour(Theme::text().withMultipliedAlpha(alpha));
    g.setFont(Theme::font(15.5f, true));
    g.drawFittedText(content.ampName, name.toNearestInt(), juce::Justification::centredLeft, 1, 0.75f);
    if (! credit.isEmpty())
    {
        const auto link = overCredit && content.hasPage;
        g.setColour((link ? Theme::amberBright() : Theme::subduedText()).withMultipliedAlpha(alpha));
        g.setFont(Theme::font(12.0f));
        g.drawFittedText(content.credit, credit.toNearestInt(), juce::Justification::centredLeft, 1, 0.75f);
        if (link)
            g.fillRect(credit.withTop(credit.getBottom() - 3.0f).withHeight(1.0f).withTrimmedRight(4.0f));
    }

    // Folding it away again.
    const auto button = juce::Rectangle<float>(collapseButtonSize, collapseButtonSize).withPosition(area.getRight() - collapseButtonSize - 10.0f, 10.0f);
    const auto strength = alpha * (hovered ? 1.0f : 0.55f);
    g.setColour(juce::Colours::black.withAlpha(0.5f * strength));
    g.fillEllipse(button);
    g.setColour(juce::Colours::white.withAlpha(0.14f * strength));
    g.drawEllipse(button.reduced(0.5f), 1.0f);
    drawIcon(g, Icon::collapse, button.reduced(5.0f), Theme::text().withMultipliedAlpha(strength));
}

//==============================================================================
void AmpImagePanel::mouseMove(const juce::MouseEvent& event)
{
    const auto credit = isOpen() && creditArea().expanded(2.0f, 4.0f).contains(event.position);
    if (! hovered || credit != overCredit)
    {
        hovered = true;
        overCredit = credit;
        repaint();
    }
}

void AmpImagePanel::mouseExit(const juce::MouseEvent&)
{
    hovered = overCredit = false;
    repaint();
}

void AmpImagePanel::mouseDown(const juce::MouseEvent& event)
{
    if (event.mods.isPopupMenu() && onMenu)
        onMenu();
}

void AmpImagePanel::mouseUp(const juce::MouseEvent& event)
{
    if (event.mods.isPopupMenu() || event.mouseWasDraggedSinceMouseDown() || ! getLocalBounds().contains(event.getPosition()))
        return;
    if (isOpen() && current.content.hasPage && creditArea().expanded(2.0f, 4.0f).contains(event.position))
    {
        if (onOpenPage)
            onOpenPage();
        return;
    }
    if (onToggle)
        onToggle();
}

juce::String AmpImagePanel::getTooltip()
{
    const auto& content = current.content;
    if (! isOpen())
        return utf8("Amp-Bild aufklappen");
    if (overCredit && content.hasPage)
        return (content.pageTitle.isNotEmpty() ? content.pageTitle + utf8(" – ") : juce::String()) + utf8("Seite bei TONE3000 öffnen");
    return utf8("Klick: Bild einklappen · Rechtsklick: eigenes Bild wählen oder erneut suchen");
}
} // namespace nam::ui
