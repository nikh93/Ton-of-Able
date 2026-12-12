#pragma once

#include <array>

#include <juce_gui_basics/juce_gui_basics.h>

namespace nam::ui
{
/**
    The JamFoundry logo, drawn in code: an anvil with level bars inside a steel
    pick outline, the name and the tagline. Same shapes and colours as
    packaging/icon/app-icon.svg.

    Every part can be drawn half-finished, so the logo can build itself up
    (see IntroAnimation) and its bars can move like a level meter.
*/
class BrandLogo final
{
public:
    static constexpr int barCount = 7;

    /** How far the mark is built. The default is the finished, still logo. */
    struct Pose
    {
        float outline = 1.0f;                     // 0..1: how much of the pick's outline is drawn
        float anvil = 1.0f;                       // 0..1: the anvil filling from its foot
        std::array<float, barCount> bars { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f }; // height of each bar, 1 = as in the logo
        float heat = 0.0f;                        // 0..1: white-hot glow
        float meter = 0.0f;                       // 0..1: the bars in the colours of a level meter, green to red
        float sheen = 0.0f;                       // radians: the reflection in the metal, turned around the middle
        float alpha = 1.0f;
    };

    /** The mark (pick, anvil, bars), fitted into the bounds. */
    static void drawMark(juce::Graphics&, juce::Rectangle<float> bounds, const Pose&);
    static void drawMark(juce::Graphics& g, juce::Rectangle<float> bounds) { drawMark(g, bounds, Pose()); }

    /** "JamFoundry" and the tagline, scaled into the bounds (see wordmarkSize()).
        reveal 0..1 uncovers the name from the left; the tagline has its own opacity. */
    static void drawWordmark(juce::Graphics&, juce::Rectangle<float> bounds, float reveal = 1.0f, float taglineAlpha = 1.0f);
    /** Size of the wordmark at its size in the top bar. */
    static juce::Point<float> wordmarkSize();

    /** The logo of the top bar: where its parts sit inside the brand area ... */
    static juce::Rectangle<float> markBounds(juce::Rectangle<int> brandArea);
    static juce::Rectangle<float> wordmarkBounds(juce::Rectangle<int> brandArea);
    /** ... and both drawn there. */
    static void draw(juce::Graphics&, juce::Rectangle<int> brandArea);

    /** Bar heights that move like a level meter (time in seconds, amount 0..1). */
    static std::array<float, barCount> livelyBars(double time, float amount);
    /** Where the bars stand on the anvil, in the mark's bounds: sparks fly from here. */
    static juce::Point<float> anvilTop(juce::Rectangle<float> markBounds);

private:
    BrandLogo() = delete;
};
} // namespace nam::ui
