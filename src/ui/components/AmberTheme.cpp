#include "AmberTheme.h"

namespace nam::ui
{
using Theme = AmberTheme;

namespace
{
/** A vertical gradient across the area. */
juce::ColourGradient vertical(juce::Colour top, juce::Colour bottom, juce::Rectangle<float> area)
{
    return { top, 0.0f, area.getY(), bottom, 0.0f, area.getBottom(), false };
}

bool isBipolar(const juce::Slider& slider)
{
    return slider.getMinimum() < 0.0 && slider.getMaximum() > 0.0 && std::abs(slider.getMinimum() + slider.getMaximum()) < 1.0e-6;
}
} // namespace

//==============================================================================
juce::Font AmberTheme::font(float height, bool bold)
{
    return juce::Font(juce::FontOptions(height, bold ? juce::Font::bold : juce::Font::plain));
}

juce::Font AmberTheme::captionFont(float height)
{
    return font(height, true).withExtraKerningFactor(0.09f);
}

juce::Path AmberTheme::roundedShape(juce::Rectangle<float> r, float radius, bool topLeft, bool topRight, bool bottomLeft, bool bottomRight)
{
    juce::Path path;
    const auto limit = std::min(r.getWidth(), r.getHeight()) * 0.5f;
    radius = std::clamp(radius, 0.0f, limit);
    if (radius <= 0.0f)
    {
        path.addRectangle(r);
        return path;
    }
    // Figma's corner smoothing: the corner leaves the edge with a cubic, turns
    // through a shorter circular arc and joins the next edge with a mirrored
    // cubic, so the curvature rises from zero instead of jumping to 1/radius.
    const auto smoothing = std::clamp(std::min(cornerSmoothing, limit / radius - 1.0f), 0.0f, 1.0f);
    const auto p = (1.0f + smoothing) * radius;
    const auto toRadians = juce::MathConstants<float>::pi / 180.0f;
    const auto arcDegrees = 90.0f * (1.0f - smoothing);
    const auto arcLength = std::sin(arcDegrees * 0.5f * toRadians) * radius * juce::MathConstants<float>::sqrt2;
    const auto alpha = (90.0f - arcDegrees) * 0.5f;
    const auto beta = 45.0f * smoothing;
    const auto c = radius * std::tan(alpha * 0.5f * toRadians) * std::cos(beta * toRadians);
    const auto d = c * std::tan(beta * toRadians);
    const auto b = (p - arcLength - c - d) / 3.0f;
    const auto a = 2.0f * b;
    // The arc as one cubic: control arms of 4/3 tan(angle / 4) along its end tangents.
    const auto arm = 4.0f / 3.0f * std::tan(arcDegrees * 0.25f * toRadians) * radius;
    const auto tangentLength = std::hypot(c, d);
    const auto tx = tangentLength > 0.0f ? c / tangentLength : 1.0f;
    const auto ty = tangentLength > 0.0f ? d / tangentLength : 0.0f;

    // Each corner in its own frame: u runs along the incoming edge, v along the outgoing one.
    using P = juce::Point<float>;
    const auto corner = [&](P at, P u, P v, bool round, bool first)
    {
        const auto local = [&](float x, float y) { return at - u * p + u * x + v * y; };
        if (! round)
        {
            first ? path.startNewSubPath(at) : path.lineTo(at);
            return;
        }
        first ? path.startNewSubPath(local(0.0f, 0.0f)) : path.lineTo(local(0.0f, 0.0f));
        const auto arcStart = P(a + b + c, d);
        const auto arcEnd = arcStart + P(arcLength, arcLength);
        path.cubicTo(local(a, 0.0f), local(a + b, 0.0f), local(arcStart.x, arcStart.y));
        path.cubicTo(local(arcStart.x + tx * arm, arcStart.y + ty * arm), local(arcEnd.x - ty * arm, arcEnd.y - tx * arm), local(arcEnd.x, arcEnd.y));
        path.cubicTo(local(arcEnd.x + d, arcEnd.y + c), local(arcEnd.x + d, arcEnd.y + b + c), local(p, p));
    };
    corner(r.getTopRight(), { 1.0f, 0.0f }, { 0.0f, 1.0f }, topRight, true);
    corner(r.getBottomRight(), { 0.0f, 1.0f }, { -1.0f, 0.0f }, bottomRight, false);
    corner(r.getBottomLeft(), { -1.0f, 0.0f }, { 0.0f, -1.0f }, bottomLeft, false);
    corner(r.getTopLeft(), { 0.0f, -1.0f }, { 1.0f, 0.0f }, topLeft, false);
    path.closeSubPath();
    return path;
}

void Theme::fillRounded(juce::Graphics& g, juce::Rectangle<float> r, float radius)
{
    g.fillPath(roundedShape(r, radius));
}

void Theme::strokeRounded(juce::Graphics& g, juce::Rectangle<float> r, float radius, float thickness)
{
    g.strokePath(roundedShape(r, radius), juce::PathStrokeType(thickness));
}

void AmberTheme::fillBackdrop(juce::Graphics& g, juce::Rectangle<int> area)
{
    g.setGradientFill(vertical(juce::Colour(0xff171513), background(), area.toFloat()));
    g.fillRect(area);
}

void AmberTheme::drawCard(juce::Graphics& g, juce::Rectangle<float> r, float radius, bool shadow)
{
    if (shadow)
        juce::DropShadow(juce::Colours::black.withAlpha(0.42f), 18, { 0, 6 }).drawForRectangle(g, r.reduced(4.0f, 2.0f).toNearestInt());
    g.setGradientFill(vertical(surface().brighter(0.045f), surface().darker(0.06f), r));
    Theme::fillRounded(g, r, radius);
    // A faint light along the top edge gives the card its thickness.
    {
        juce::Graphics::ScopedSaveState state(g);
        g.reduceClipRegion(r.withHeight(radius * (1.0f + cornerSmoothing)).toNearestInt());
        g.setColour(juce::Colours::white.withAlpha(0.09f));
        Theme::strokeRounded(g, r.reduced(0.5f), radius, 1.0f);
    }
    g.setColour(juce::Colours::white.withAlpha(0.055f));
    Theme::strokeRounded(g, r.reduced(0.5f), radius, 1.0f);
}

void AmberTheme::drawInsetCard(juce::Graphics& g, juce::Rectangle<float> r, float radius, bool active)
{
    g.setGradientFill(vertical(surfaceRaised().brighter(active ? 0.05f : 0.0f), surfaceRaised().darker(0.08f), r));
    Theme::fillRounded(g, r, radius);
    g.setColour(active ? amber().withAlpha(0.42f) : juce::Colours::white.withAlpha(0.065f));
    Theme::strokeRounded(g, r.reduced(0.5f), radius, 1.0f);
}

void AmberTheme::drawWell(juce::Graphics& g, juce::Rectangle<float> r, float radius)
{
    g.setColour(well());
    Theme::fillRounded(g, r, radius);
    // Dark above, light below: the area reads as sunk into the surface.
    g.setColour(juce::Colours::black.withAlpha(0.55f));
    Theme::strokeRounded(g, r.reduced(0.5f), radius, 1.0f);
    {
        juce::Graphics::ScopedSaveState state(g);
        g.reduceClipRegion(r.withTop(r.getBottom() - radius * (1.0f + cornerSmoothing)).toNearestInt());
        g.setColour(juce::Colours::white.withAlpha(0.07f));
        Theme::strokeRounded(g, r.reduced(0.5f), radius, 1.0f);
    }
}

void AmberTheme::drawCaption(juce::Graphics& g, const juce::String& text, juce::Rectangle<int> area, juce::Justification justification)
{
    g.setColour(subduedText());
    g.setFont(captionFont());
    g.drawText(text, area, justification, true);
}

void AmberTheme::drawLed(juce::Graphics& g, juce::Rectangle<float> led, bool on, juce::Colour colour)
{
    if (on)
    {
        g.setColour(colour.withAlpha(0.16f));
        g.fillEllipse(led.expanded(4.0f));
        g.setColour(colour.withAlpha(0.28f));
        g.fillEllipse(led.expanded(2.0f));
    }
    g.setColour(on ? colour : juce::Colour(0xff3b352f));
    g.fillEllipse(led);
    g.setColour(juce::Colours::black.withAlpha(0.55f));
    g.drawEllipse(led, 1.0f);
    if (on)
    {
        g.setColour(juce::Colours::white.withAlpha(0.55f));
        g.fillEllipse(led.withSizeKeepingCentre(led.getWidth() * 0.36f, led.getHeight() * 0.36f).translated(-led.getWidth() * 0.12f, -led.getHeight() * 0.14f));
    }
}

//==============================================================================
StudioLookAndFeel::StudioLookAndFeel() = default;

juce::Typeface::Ptr StudioLookAndFeel::getTypefaceForFont(const juce::Font& font)
{
   #if JUCE_WINDOWS
    // The system UI face instead of JUCE's default; semibold reads calmer than bold.
    if (font.getTypefaceName() == juce::Font::getDefaultSansSerifFontName())
    {
        auto resolved = font;
        resolved.setTypefaceName("Segoe UI");
        if (font.getTypefaceStyle() == "Bold")
            resolved.setTypefaceStyle("Semibold");
        return juce::Font::getDefaultTypefaceForFont(resolved);
    }
    if (font.getTypefaceName() == juce::Font::getDefaultMonospacedFontName())
    {
        auto resolved = font;
        resolved.setTypefaceName("Consolas");
        return juce::Font::getDefaultTypefaceForFont(resolved);
    }
   #endif
    return LookAndFeel_V4::getTypefaceForFont(font);
}

juce::Path StudioLookAndFeel::controlShape(juce::Rectangle<float> r, float radius, int connectedEdges)
{
    const auto left = (connectedEdges & juce::Button::ConnectedOnLeft) == 0;
    const auto right = (connectedEdges & juce::Button::ConnectedOnRight) == 0;
    const auto top = (connectedEdges & juce::Button::ConnectedOnTop) == 0;
    const auto bottom = (connectedEdges & juce::Button::ConnectedOnBottom) == 0;
    return Theme::roundedShape(r, radius, left && top, right && top, left && bottom, right && bottom);
}

void StudioLookAndFeel::drawButtonBackground(juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool down)
{
    const auto bounds = b.getLocalBounds().toFloat();
    const auto radius = std::min(Theme::controlRadius, bounds.getHeight() * 0.5f);
    const auto shape = controlShape(bounds.reduced(0.5f), radius, b.getConnectedEdgeFlags());

    const auto on = b.getToggleState();
    auto fill = on ? (b.isColourSpecified(juce::TextButton::buttonOnColourId) ? b.findColour(juce::TextButton::buttonOnColourId) : Theme::amber())
                   : (b.isColourSpecified(juce::TextButton::buttonColourId) ? b.findColour(juce::TextButton::buttonColourId) : Theme::control());
    const auto enabled = b.isEnabled();
    if (! enabled)
        fill = fill.withMultipliedAlpha(0.45f);
    else if (down)
        fill = fill.darker(0.2f);
    else if (over)
        fill = fill.brighter(on ? 0.08f : 0.14f);

    // Lit from above: a slight gradient instead of a bevel.
    g.setGradientFill(vertical(fill.brighter(down ? 0.0f : (on ? 0.14f : 0.07f)), fill.darker(on ? 0.12f : 0.1f), bounds));
    g.fillPath(shape);

    g.setColour(on ? fill.brighter(0.4f).withAlpha(0.55f) : juce::Colours::white.withAlpha(over && enabled ? 0.15f : 0.075f));
    g.strokePath(shape, juce::PathStrokeType(1.0f));
    if (enabled && ! down)
    {
        g.setColour(juce::Colours::white.withAlpha(on ? 0.2f : 0.045f));
        g.fillRect(bounds.reduced(radius * 0.8f, 0.0f).withY(bounds.getY() + 1.0f).withHeight(1.0f));
    }
    // Keyboard focus ring.
    if (b.hasKeyboardFocus(false) && b.getWantsKeyboardFocus())
    {
        g.setColour(Theme::amberBright().withAlpha(0.6f));
        g.strokePath(controlShape(bounds.reduced(1.5f), radius - 1.0f, b.getConnectedEdgeFlags()), juce::PathStrokeType(1.4f));
    }
}

juce::Font StudioLookAndFeel::getTextButtonFont(juce::TextButton&, int buttonHeight)
{
    return Theme::font(std::clamp(static_cast<float>(buttonHeight) * 0.54f, 13.0f, 15.0f));
}

void StudioLookAndFeel::drawButtonText(juce::Graphics& g, juce::TextButton& button, bool, bool)
{
    const auto font = getTextButtonFont(button, button.getHeight());
    g.setFont(font);
    g.setColour(button.findColour(button.getToggleState() ? juce::TextButton::textColourOnId : juce::TextButton::textColourOffId)
                    .withMultipliedAlpha(button.isEnabled() ? 1.0f : 0.4f));
    const auto inset = std::min(8, button.getWidth() / 6);
    g.drawFittedText(button.getButtonText(), button.getLocalBounds().reduced(inset, 1), juce::Justification::centred, 1, 0.8f);
}

void StudioLookAndFeel::drawToggleButton(juce::Graphics& g, juce::ToggleButton& button, bool over, bool down)
{
    const auto size = std::min(18.0f, static_cast<float>(button.getHeight()) - 4.0f);
    const auto box = juce::Rectangle<float>(2.0f, (static_cast<float>(button.getHeight()) - size) * 0.5f, size, size);
    drawTickBox(g, button, box.getX(), box.getY(), box.getWidth(), box.getHeight(),
                button.getToggleState(), button.isEnabled(), over, down);
    g.setColour(button.findColour(juce::ToggleButton::textColourId).withMultipliedAlpha(button.isEnabled() ? 1.0f : 0.45f));
    g.setFont(Theme::font(std::clamp(static_cast<float>(button.getHeight()) * 0.58f, 13.0f, 14.5f)));
    g.drawFittedText(button.getButtonText(), button.getLocalBounds().withTrimmedLeft(juce::roundToInt(size) + 9).withTrimmedRight(2),
                     juce::Justification::centredLeft, 1, 0.85f);
}

void StudioLookAndFeel::drawRotarySlider(juce::Graphics& g, int x, int y, int w, int h,
    float value, float start, float end, juce::Slider& slider)
{
    const auto size = juce::jmin(120.0f, static_cast<float>(juce::jmin(w, h)) - 4.0f);
    if (size < 8.0f)
        return;
    const auto area = juce::Rectangle<float>(size, size).withCentre({ static_cast<float>(x) + static_cast<float>(w) * 0.5f, static_cast<float>(y) + static_cast<float>(h) * 0.5f });
    const auto centre = area.getCentre();
    const auto small = size < 40.0f;
    const auto enabled = slider.isEnabled();
    const auto ring = small ? 2.4f : juce::jmap(juce::jlimit(40.0f, 120.0f, size), 40.0f, 120.0f, 3.0f, 5.0f);
    const auto arcRadius = size * 0.5f - ring * 0.5f - 0.5f;
    const auto angle = start + value * (end - start);
    const auto stroke = [](float width) { return juce::PathStrokeType(width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded); };

    // The scale: a recessed groove with the value lit inside it.
    juce::Path groove;
    groove.addCentredArc(centre.x, centre.y, arcRadius, arcRadius, 0.0f, start, end, true);
    g.setColour(juce::Colours::black.withAlpha(0.6f));
    g.strokePath(groove, stroke(ring + 1.2f));
    g.setColour(juce::Colour(0xff2a2521));
    g.strokePath(groove, stroke(ring - 0.6f));

    const auto from = isBipolar(slider) ? (start + end) * 0.5f : start;
    const auto accent = enabled ? slider.findColour(juce::Slider::rotarySliderFillColourId) : Theme::subduedText().withAlpha(0.4f);
    if (std::abs(angle - from) > 0.01f)
    {
        juce::Path lit;
        lit.addCentredArc(centre.x, centre.y, arcRadius, arcRadius, 0.0f, std::min(from, angle), std::max(from, angle), true);
        if (enabled && ! small)
        {
            g.setColour(accent.withAlpha(0.16f));
            g.strokePath(lit, stroke(ring + 5.0f));
        }
        g.setColour(accent);
        g.strokePath(lit, stroke(ring - 0.6f));
    }

    // The knob: a machined cap with a soft shadow, a lit rim and a dished face.
    const auto gapToRing = small ? 3.2f : ring + size * 0.075f;
    const auto body = area.reduced(ring + gapToRing);
    if (! small)
    {
        g.setColour(juce::Colours::black.withAlpha(0.28f));
        g.fillEllipse(body.expanded(2.5f).translated(0.0f, size * 0.05f));
        g.setColour(juce::Colours::black.withAlpha(0.38f));
        g.fillEllipse(body.expanded(1.0f).translated(0.0f, size * 0.03f));
    }
    const auto hover = slider.isMouseOverOrDragging() && enabled;
    g.setGradientFill(vertical(juce::Colour(hover ? 0xff6b6157 : 0xff5d544b), juce::Colour(0xff1c1916), body));
    g.fillEllipse(body);
    const auto face = body.reduced(small ? 1.2f : std::max(1.8f, size * 0.035f));
    g.setGradientFill(vertical(juce::Colour(0xff39332d), juce::Colour(0xff27231f), face));
    g.fillEllipse(face);
    g.setColour(juce::Colours::black.withAlpha(0.5f));
    g.drawEllipse(body, 1.0f);

    // The pointer.
    const auto pointerOuter = face.getWidth() * 0.5f - (small ? 1.5f : 3.0f);
    const auto pointerInner = small ? pointerOuter * 0.25f : pointerOuter * 0.42f;
    const auto dx = std::sin(angle), dy = -std::cos(angle);
    g.setColour(enabled ? Theme::amberBright() : Theme::subduedText().withAlpha(0.6f));
    g.drawLine({ centre.x + dx * pointerInner, centre.y + dy * pointerInner, centre.x + dx * pointerOuter, centre.y + dy * pointerOuter },
               small ? 1.6f : std::max(2.2f, size * 0.032f));
}

int StudioLookAndFeel::getSliderThumbRadius(juce::Slider& slider)
{
    if (slider.getSliderStyle() == juce::Slider::LinearHorizontal || slider.getSliderStyle() == juce::Slider::LinearVertical)
        return 7;
    return LookAndFeel_V4::getSliderThumbRadius(slider);
}

void StudioLookAndFeel::drawLinearSlider(juce::Graphics& g, int x, int y, int width, int height,
    float position, float minPosition, float maxPosition, juce::Slider::SliderStyle style, juce::Slider& slider)
{
    if (style != juce::Slider::LinearHorizontal && style != juce::Slider::LinearVertical)
    {
        LookAndFeel_V4::drawLinearSlider(g, x, y, width, height, position, minPosition, maxPosition, style, slider);
        return;
    }
    const auto horizontal = style == juce::Slider::LinearHorizontal;
    const auto area = juce::Rectangle<int>(x, y, width, height).toFloat();
    const auto thickness = 4.0f;
    const auto track = horizontal ? area.withSizeKeepingCentre(area.getWidth(), thickness)
                                  : area.withSizeKeepingCentre(thickness, area.getHeight());
    g.setColour(juce::Colours::black.withAlpha(0.55f));
    Theme::fillRounded(g, track.expanded(1.0f), thickness * 0.5f + 1.0f);
    g.setColour(juce::Colour(0xff2a2521));
    Theme::fillRounded(g, track, thickness * 0.5f);

    const auto accent = slider.isEnabled() ? slider.findColour(juce::Slider::trackColourId, true) : Theme::subduedText().withAlpha(0.4f);
    // Bipolar ranges (EQ gain) fill from zero, the others from the minimum.
    auto filled = horizontal ? track.withRight(position) : track.withTop(position);
    if (isBipolar(slider))
    {
        const auto zero = static_cast<float>(slider.getPositionOfValue(0.0));
        filled = horizontal ? track.withLeft(std::min(zero, position)).withRight(std::max(zero, position))
                            : track.withTop(std::min(zero, position)).withBottom(std::max(zero, position));
    }
    g.setColour(accent);
    Theme::fillRounded(g, filled, thickness * 0.5f);

    const auto centre = horizontal ? juce::Point<float>(position, track.getCentreY()) : juce::Point<float>(track.getCentreX(), position);
    const auto thumb = juce::Rectangle<float>(14.0f, 14.0f).withCentre(centre);
    g.setColour(juce::Colours::black.withAlpha(0.4f));
    g.fillEllipse(thumb.expanded(1.0f).translated(0.0f, 1.5f));
    const auto hover = slider.isMouseOverOrDragging() && slider.isEnabled();
    g.setGradientFill(vertical(hover ? juce::Colours::white : Theme::text(), Theme::text().darker(0.25f), thumb));
    g.fillEllipse(thumb);
    g.setColour(accent);
    g.fillEllipse(thumb.withSizeKeepingCentre(5.0f, 5.0f));
}

void StudioLookAndFeel::drawComboBox(juce::Graphics& g, int width, int height, bool down, int, int, int, int, juce::ComboBox& box)
{
    const auto bounds = juce::Rectangle<int>(0, 0, width, height).toFloat().reduced(0.5f);
    const auto radius = std::min(Theme::controlRadius, bounds.getHeight() * 0.5f);
    const auto over = box.isMouseOver(true) && box.isEnabled();
    const auto fill = box.findColour(juce::ComboBox::backgroundColourId).brighter(over ? 0.1f : 0.0f).darker(down ? 0.15f : 0.0f);
    g.setGradientFill(vertical(fill, fill.darker(0.12f), bounds));
    Theme::fillRounded(g, bounds, radius);
    g.setColour(box.hasKeyboardFocus(true) || over ? Theme::amber().withAlpha(0.55f) : juce::Colours::white.withAlpha(0.09f));
    Theme::strokeRounded(g, bounds, radius, 1.0f);

    const auto arrow = juce::Rectangle<float>(static_cast<float>(width) - 21.0f, 0.0f, 12.0f, static_cast<float>(height));
    juce::Path chevron;
    chevron.startNewSubPath(arrow.getX() + 2.0f, arrow.getCentreY() - 2.0f);
    chevron.lineTo(arrow.getCentreX(), arrow.getCentreY() + 2.0f);
    chevron.lineTo(arrow.getRight() - 2.0f, arrow.getCentreY() - 2.0f);
    g.setColour((over ? Theme::amberBright() : Theme::subduedText()).withAlpha(box.isEnabled() ? 0.9f : 0.3f));
    g.strokePath(chevron, juce::PathStrokeType(1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

juce::Font StudioLookAndFeel::getComboBoxFont(juce::ComboBox& box)
{
    return Theme::font(std::clamp(static_cast<float>(box.getHeight()) * 0.54f, 13.0f, 15.5f));
}

void StudioLookAndFeel::positionComboBoxText(juce::ComboBox& box, juce::Label& label)
{
    const auto inset = box.getHeight() < 24 ? 4 : 8;
    label.setBounds(inset, 1, box.getWidth() - inset - 22, box.getHeight() - 2);
    label.setFont(getComboBoxFont(box));
}

//==============================================================================
juce::Font StudioLookAndFeel::getPopupMenuFont()
{
    return Theme::font(14.5f);
}

void StudioLookAndFeel::drawPopupMenuBackground(juce::Graphics& g, int width, int height)
{
    const auto bounds = juce::Rectangle<int>(width, height).toFloat();
    g.setColour(juce::Colour(0xff26221e));
    Theme::fillRounded(g, bounds, 9.0f);
    g.setColour(juce::Colours::white.withAlpha(0.12f));
    Theme::strokeRounded(g, bounds.reduced(0.5f), 9.0f, 1.0f);
}

void StudioLookAndFeel::getIdealPopupMenuItemSize(const juce::String& text, bool isSeparator, int standardMenuItemHeight, int& idealWidth, int& idealHeight)
{
    if (isSeparator)
    {
        idealWidth = 50;
        idealHeight = 9;
        return;
    }
    auto font = getPopupMenuFont();
    if (standardMenuItemHeight > 0 && font.getHeight() > static_cast<float>(standardMenuItemHeight) / 1.3f)
        font.setHeight(static_cast<float>(standardMenuItemHeight) / 1.3f);
    idealHeight = standardMenuItemHeight > 0 ? standardMenuItemHeight : juce::roundToInt(font.getHeight() * 1.95f);
    idealWidth = juce::roundToInt(juce::GlyphArrangement::getStringWidth(font, text)) + idealHeight * 2 + 12;
}

void StudioLookAndFeel::drawPopupMenuSectionHeader(juce::Graphics& g, const juce::Rectangle<int>& area, const juce::String& sectionName)
{
    g.setFont(Theme::captionFont(11.0f));
    g.setColour(Theme::faintText().brighter(0.3f));
    g.drawFittedText(sectionName.toUpperCase(), area.withTrimmedLeft(14).withTrimmedRight(8), juce::Justification::centredLeft, 1);
}

void StudioLookAndFeel::drawPopupMenuItem(juce::Graphics& g, const juce::Rectangle<int>& area, bool isSeparator, bool isActive,
    bool isHighlighted, bool isTicked, bool hasSubMenu, const juce::String& text, const juce::String& shortcutKeyText,
    const juce::Drawable* icon, const juce::Colour* textColourToUse)
{
    if (isSeparator)
    {
        g.setColour(juce::Colours::white.withAlpha(0.08f));
        g.fillRect(area.reduced(10, 0).withSizeKeepingCentre(area.getWidth() - 20, 1));
        return;
    }
    auto row = area.reduced(4, 1);
    const auto highlighted = isHighlighted && isActive;
    if (highlighted)
    {
        g.setColour(Theme::amber().withAlpha(0.2f));
        Theme::fillRounded(g, row.toFloat(), 6.0f);
    }
    auto colour = textColourToUse != nullptr ? *textColourToUse : findColour(juce::PopupMenu::textColourId);
    if (highlighted)
        colour = Theme::amberBright();
    if (! isActive)
        colour = colour.withMultipliedAlpha(0.4f);
    g.setColour(colour);

    auto font = getPopupMenuFont();
    const auto maxHeight = static_cast<float>(area.getHeight()) / 1.3f;
    if (font.getHeight() > maxHeight)
        font.setHeight(maxHeight);
    g.setFont(font);

    // A column for the tick or icon, so labels line up.
    auto mark = row.removeFromLeft(juce::roundToInt(font.getHeight() * 1.5f)).toFloat();
    if (icon != nullptr)
        icon->drawWithin(g, mark.reduced(3.0f), juce::RectanglePlacement::centred | juce::RectanglePlacement::onlyReduceInSize, 1.0f);
    else if (isTicked)
    {
        const auto box = mark.withSizeKeepingCentre(10.0f, 10.0f).translated(1.0f, 0.0f);
        juce::Path tick;
        tick.startNewSubPath(box.getX(), box.getCentreY());
        tick.lineTo(box.getX() + box.getWidth() * 0.38f, box.getBottom() - 1.5f);
        tick.lineTo(box.getRight(), box.getY() + 1.0f);
        g.setColour(Theme::amberBright().withMultipliedAlpha(isActive ? 1.0f : 0.4f));
        g.strokePath(tick, juce::PathStrokeType(1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour(colour);
    }
    if (hasSubMenu)
    {
        const auto arrow = row.removeFromRight(18).toFloat().withSizeKeepingCentre(6.0f, 9.0f);
        juce::Path chevron;
        chevron.startNewSubPath(arrow.getX(), arrow.getY());
        chevron.lineTo(arrow.getRight(), arrow.getCentreY());
        chevron.lineTo(arrow.getX(), arrow.getBottom());
        g.strokePath(chevron, juce::PathStrokeType(1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    row.removeFromRight(6);
    g.drawFittedText(text, row, juce::Justification::centredLeft, 1);
    if (shortcutKeyText.isNotEmpty())
    {
        g.setFont(font.withHeight(font.getHeight() * 0.88f));
        g.setColour(colour.withMultipliedAlpha(0.6f));
        g.drawText(shortcutKeyText, row, juce::Justification::centredRight, true);
    }
}

void StudioLookAndFeel::drawCallOutBoxBackground(juce::CallOutBox& box, juce::Graphics& g, const juce::Path& path, juce::Image& cachedImage)
{
    if (cachedImage.isNull())
    {
        cachedImage = { juce::Image::ARGB, box.getWidth(), box.getHeight(), true };
        juce::Graphics shadow(cachedImage);
        juce::DropShadow(juce::Colours::black.withAlpha(0.6f), 10, { 0, 3 }).drawForPath(shadow, path);
    }
    g.setColour(juce::Colours::black);
    g.drawImageAt(cachedImage, 0, 0);
    g.setColour(juce::Colour(0xff24201c));
    g.fillPath(path);
    g.setColour(juce::Colours::white.withAlpha(0.14f));
    g.strokePath(path, juce::PathStrokeType(1.0f));
}

void StudioLookAndFeel::drawScrollbar(juce::Graphics& g, juce::ScrollBar& bar, int x, int y, int width, int height,
    bool isVertical, int thumbStart, int thumbSize, bool over, bool down)
{
    g.setColour(bar.findColour(juce::ScrollBar::trackColourId));
    g.fillRect(x, y, width, height);
    if (thumbSize <= 0)
        return;
    auto thumb = isVertical ? juce::Rectangle<int>(x, thumbStart, width, thumbSize) : juce::Rectangle<int>(thumbStart, y, thumbSize, height);
    const auto inset = over || down ? 2.0f : 3.0f;
    const auto r = thumb.toFloat().reduced(inset);
    auto colour = bar.findColour(juce::ScrollBar::thumbColourId);
    g.setColour(down ? colour.brighter(0.3f) : over ? colour.brighter(0.15f) : colour);
    Theme::fillRounded(g, r, std::min(r.getWidth(), r.getHeight()) * 0.5f);
}

juce::Rectangle<int> StudioLookAndFeel::getTooltipBounds(const juce::String& tipText, juce::Point<int> screenPos, juce::Rectangle<int> parentArea)
{
    juce::AttributedString text;
    text.append(tipText, Theme::font(13.5f), Theme::text());
    juce::TextLayout layout;
    layout.createLayoutWithBalancedLineLengths(text, 420.0f);
    const auto w = static_cast<int>(layout.getWidth() + 24.0f);
    const auto h = static_cast<int>(layout.getHeight() + 16.0f);
    return juce::Rectangle<int>(screenPos.x > parentArea.getCentreX() ? screenPos.x - (w + 12) : screenPos.x + 24,
                                screenPos.y > parentArea.getCentreY() ? screenPos.y - (h + 6) : screenPos.y + 6, w, h)
        .constrainedWithin(parentArea);
}

void StudioLookAndFeel::drawTooltip(juce::Graphics& g, const juce::String& tipText, int width, int height)
{
    const auto bounds = juce::Rectangle<int>(width, height).toFloat();
    g.setColour(juce::Colour(0xff2b2622));
    Theme::fillRounded(g, bounds, 7.0f);
    g.setColour(juce::Colours::white.withAlpha(0.16f));
    Theme::strokeRounded(g, bounds.reduced(0.5f), 7.0f, 1.0f);
    juce::AttributedString text;
    text.append(tipText, Theme::font(13.5f), Theme::text());
    juce::TextLayout layout;
    layout.createLayoutWithBalancedLineLengths(text, 420.0f);
    layout.draw(g, bounds.reduced(12.0f, 8.0f));
}

void StudioLookAndFeel::drawTickBox(juce::Graphics& g, juce::Component& component, float x, float y, float w, float h,
    bool ticked, bool enabled, bool over, bool)
{
    const auto box = juce::Rectangle<float>(x, y, w, h).withSizeKeepingCentre(std::min(w, h) * 0.9f, std::min(w, h) * 0.9f);
    if (ticked)
        g.setGradientFill(vertical(Theme::amber().brighter(0.12f), Theme::amber().darker(0.1f), box));
    else
        g.setColour(Theme::well());
    Theme::fillRounded(g, box, 4.5f);
    g.setColour(ticked ? Theme::amber().brighter(0.3f).withAlpha(0.7f) : juce::Colours::white.withAlpha(over ? 0.38f : 0.2f));
    Theme::strokeRounded(g, box.reduced(0.5f), 4.5f, 1.0f);
    if (ticked)
    {
        juce::Path tick;
        tick.startNewSubPath(box.getX() + box.getWidth() * 0.25f, box.getCentreY());
        tick.lineTo(box.getX() + box.getWidth() * 0.43f, box.getY() + box.getHeight() * 0.68f);
        tick.lineTo(box.getRight() - box.getWidth() * 0.24f, box.getY() + box.getHeight() * 0.3f);
        g.setColour(Theme::onText().withAlpha(enabled ? 1.0f : 0.5f));
        g.strokePath(tick, juce::PathStrokeType(2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    juce::ignoreUnused(component);
}

void StudioLookAndFeel::fillTextEditorBackground(juce::Graphics& g, int width, int height, juce::TextEditor& editor)
{
    g.setColour(editor.findColour(juce::TextEditor::backgroundColourId));
    Theme::fillRounded(g, juce::Rectangle<int>(width, height).toFloat(), 6.0f);
}

void StudioLookAndFeel::drawTextEditorOutline(juce::Graphics& g, int width, int height, juce::TextEditor& editor)
{
    if (! editor.isEnabled())
        return;
    const auto focused = editor.hasKeyboardFocus(true) && ! editor.isReadOnly();
    g.setColour(focused ? Theme::amber().withAlpha(0.7f) : juce::Colours::white.withAlpha(0.1f));
    Theme::strokeRounded(g, juce::Rectangle<int>(width, height).toFloat().reduced(0.5f), 6.0f, focused ? 1.5f : 1.0f);
}

void StudioLookAndFeel::drawProgressBar(juce::Graphics& g, juce::ProgressBar& bar, int width, int height, double progress, const juce::String& textToShow)
{
    const auto bounds = juce::Rectangle<int>(width, height).toFloat();
    const auto radius = std::min(6.0f, bounds.getHeight() * 0.5f);
    Theme::drawWell(g, bounds, radius);
    const auto foreground = bar.findColour(juce::ProgressBar::foregroundColourId);
    if (progress >= 0.0 && progress <= 1.0)
    {
        juce::Graphics::ScopedSaveState state(g);
        juce::Path clip;
        clip = Theme::roundedShape(bounds.reduced(1.0f), radius);
        g.reduceClipRegion(clip);
        const auto filled = bounds.withWidth(bounds.getWidth() * static_cast<float>(progress));
        g.setGradientFill(vertical(foreground.brighter(0.12f), foreground.darker(0.12f), filled));
        g.fillRect(filled);
    }
    else
    {
        // Indeterminate: a band that travels across.
        const auto phase = static_cast<float>(juce::Time::getMillisecondCounter() % 1400) / 1400.0f;
        const auto band = bounds.withWidth(bounds.getWidth() * 0.3f).withX(bounds.getX() + (bounds.getWidth() * 1.3f) * phase - bounds.getWidth() * 0.3f);
        juce::Graphics::ScopedSaveState state(g);
        juce::Path clip;
        clip = Theme::roundedShape(bounds.reduced(1.0f), radius);
        g.reduceClipRegion(clip);
        g.setColour(foreground.withAlpha(0.8f));
        g.fillRect(band);
    }
    if (textToShow.isNotEmpty())
    {
        g.setColour(Theme::text());
        g.setFont(Theme::font(std::min(13.0f, static_cast<float>(height) * 0.62f), true));
        g.drawText(textToShow, bounds, juce::Justification::centred, false);
    }
}

//==============================================================================
juce::Font StudioLookAndFeel::getAlertWindowTitleFont() { return Theme::font(18.0f, true); }
juce::Font StudioLookAndFeel::getAlertWindowMessageFont() { return Theme::font(14.5f); }
juce::Font StudioLookAndFeel::getAlertWindowFont() { return Theme::font(14.0f); }

void StudioLookAndFeel::drawAlertBox(juce::Graphics& g, juce::AlertWindow& alert, const juce::Rectangle<int>& textArea, juce::TextLayout& textLayout)
{
    const auto bounds = alert.getLocalBounds().toFloat();
    g.setGradientFill(vertical(Theme::surfaceRaised(), Theme::surface(), bounds));
    Theme::fillRounded(g, bounds, 10.0f);
    g.setColour(juce::Colours::white.withAlpha(0.14f));
    Theme::strokeRounded(g, bounds.reduced(0.5f), 10.0f, 1.0f);
    // A quiet badge instead of the stock icons; the text keeps JUCE's layout (80 px icon column).
    juce::ignoreUnused(textArea);
    const auto type = alert.getAlertType();
    auto iconSpace = 0.0f;
    if (type != juce::MessageBoxIconType::NoIcon)
    {
        const auto accent = type == juce::MessageBoxIconType::WarningIcon ? Theme::danger() : Theme::amber();
        const auto badge = juce::Rectangle<float>(38.0f, 38.0f).withCentre({ 42.0f, 50.0f });
        g.setColour(accent.withAlpha(0.15f));
        g.fillEllipse(badge);
        g.setColour(accent.withAlpha(0.75f));
        g.drawEllipse(badge.reduced(0.75f), 1.5f);
        g.setColour(accent);
        g.setFont(Theme::font(23.0f, true));
        g.drawText(type == juce::MessageBoxIconType::WarningIcon ? "!" : type == juce::MessageBoxIconType::InfoIcon ? "i" : "?",
                   badge, juce::Justification::centred, false);
        iconSpace = 80.0f;
    }
    g.setColour(alert.findColour(juce::AlertWindow::textColourId));
    textLayout.draw(g, { bounds.getX() + 1.0f + iconSpace, 30.0f, bounds.getWidth(),
                         bounds.getHeight() - static_cast<float>(getAlertWindowButtonHeight()) - 20.0f });
}

//==============================================================================
void AmberTheme::applyTo(juce::LookAndFeel_V4& lookAndFeel)
{
    lookAndFeel.setColour(juce::ResizableWindow::backgroundColourId, background());
    lookAndFeel.setColour(juce::DocumentWindow::textColourId, text());
    lookAndFeel.setColour(juce::Label::textColourId, text());
    lookAndFeel.setColour(juce::Label::backgroundWhenEditingColourId, well());
    lookAndFeel.setColour(juce::Label::textWhenEditingColourId, text());
    lookAndFeel.setColour(juce::Label::outlineWhenEditingColourId, amber().withAlpha(0.7f));
    lookAndFeel.setColour(juce::TextButton::buttonColourId, control());
    lookAndFeel.setColour(juce::TextButton::buttonOnColourId, amber());
    lookAndFeel.setColour(juce::TextButton::textColourOffId, text());
    lookAndFeel.setColour(juce::TextButton::textColourOnId, onText());
    lookAndFeel.setColour(juce::ToggleButton::textColourId, text());
    lookAndFeel.setColour(juce::ToggleButton::tickColourId, amber());
    lookAndFeel.setColour(juce::Slider::thumbColourId, amber());
    lookAndFeel.setColour(juce::Slider::trackColourId, amber());
    lookAndFeel.setColour(juce::Slider::backgroundColourId, well());
    lookAndFeel.setColour(juce::Slider::rotarySliderFillColourId, amber());
    lookAndFeel.setColour(juce::Slider::rotarySliderOutlineColourId, surfaceRaised());
    lookAndFeel.setColour(juce::Slider::textBoxTextColourId, text());
    lookAndFeel.setColour(juce::Slider::textBoxBackgroundColourId, well());
    lookAndFeel.setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    lookAndFeel.setColour(juce::Slider::textBoxHighlightColourId, amber().withAlpha(0.35f));
    lookAndFeel.setColour(juce::ComboBox::backgroundColourId, juce::Colour(0xff1b1815));
    lookAndFeel.setColour(juce::ComboBox::textColourId, text());
    lookAndFeel.setColour(juce::ComboBox::outlineColourId, outline());
    lookAndFeel.setColour(juce::ComboBox::arrowColourId, subduedText());
    // Slightly translucent, so menus get a transparent window and can round their corners.
    lookAndFeel.setColour(juce::PopupMenu::backgroundColourId, juce::Colour(0xfe26221e));
    lookAndFeel.setColour(juce::PopupMenu::textColourId, text());
    lookAndFeel.setColour(juce::PopupMenu::headerTextColourId, subduedText());
    lookAndFeel.setColour(juce::PopupMenu::highlightedBackgroundColourId, amber().withAlpha(0.2f));
    lookAndFeel.setColour(juce::PopupMenu::highlightedTextColourId, amberBright());
    lookAndFeel.setColour(juce::ScrollBar::thumbColourId, juce::Colours::white.withAlpha(0.2f));
    lookAndFeel.setColour(juce::ScrollBar::trackColourId, juce::Colours::transparentBlack);
    lookAndFeel.setColour(juce::TextEditor::backgroundColourId, well());
    lookAndFeel.setColour(juce::TextEditor::textColourId, text());
    lookAndFeel.setColour(juce::TextEditor::highlightColourId, amber().withAlpha(0.35f));
    lookAndFeel.setColour(juce::TextEditor::highlightedTextColourId, text());
    lookAndFeel.setColour(juce::TextEditor::outlineColourId, outline());
    lookAndFeel.setColour(juce::TextEditor::focusedOutlineColourId, amber());
    lookAndFeel.setColour(juce::CaretComponent::caretColourId, amberBright());
    lookAndFeel.setColour(juce::TooltipWindow::textColourId, text());
    lookAndFeel.setColour(juce::ListBox::backgroundColourId, well());
    lookAndFeel.setColour(juce::ListBox::textColourId, text());
    lookAndFeel.setColour(juce::ListBox::outlineColourId, outline());
    lookAndFeel.setColour(juce::AlertWindow::backgroundColourId, surface());
    lookAndFeel.setColour(juce::AlertWindow::textColourId, text());
    lookAndFeel.setColour(juce::AlertWindow::outlineColourId, outline());
    lookAndFeel.setColour(juce::ProgressBar::backgroundColourId, well());
    lookAndFeel.setColour(juce::ProgressBar::foregroundColourId, amber());
    lookAndFeel.setColour(juce::TreeView::backgroundColourId, juce::Colours::transparentBlack);
    lookAndFeel.setColour(juce::TreeView::linesColourId, outline());
    lookAndFeel.setColour(juce::TreeView::selectedItemBackgroundColourId, amber().withAlpha(0.2f));
    lookAndFeel.setColour(juce::GroupComponent::textColourId, subduedText());
    lookAndFeel.setColour(juce::GroupComponent::outlineColourId, outline());
    lookAndFeel.setColour(juce::BubbleComponent::backgroundColourId, surfaceRaised());
    lookAndFeel.setColour(juce::BubbleComponent::outlineColourId, outline());
}
} // namespace nam::ui
