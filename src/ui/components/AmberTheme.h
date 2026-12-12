#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace nam::ui
{
/** The application's controls: soft-raised buttons that join into segmented
    groups (setConnectedEdges), machined rotary knobs, slim sliders and scroll
    bars, quiet combo boxes, rounded menus, call-outs and tooltips. Toggled
    buttons fill with the accent colour (or their own buttonOnColourId). */
class StudioLookAndFeel : public juce::LookAndFeel_V4
{
public:
    StudioLookAndFeel();

    void drawButtonBackground(juce::Graphics&, juce::Button&, const juce::Colour&, bool, bool) override;
    juce::Font getTextButtonFont(juce::TextButton&, int buttonHeight) override;
    void drawButtonText(juce::Graphics&, juce::TextButton&, bool, bool) override;
    void drawToggleButton(juce::Graphics&, juce::ToggleButton&, bool, bool) override;
    void drawRotarySlider(juce::Graphics&, int, int, int, int, float, float, float, juce::Slider&) override;
    void drawLinearSlider(juce::Graphics&, int, int, int, int, float, float, float, juce::Slider::SliderStyle, juce::Slider&) override;
    int getSliderThumbRadius(juce::Slider&) override;
    void drawComboBox(juce::Graphics&, int, int, bool, int, int, int, int, juce::ComboBox&) override;
    juce::Font getComboBoxFont(juce::ComboBox&) override;
    void positionComboBoxText(juce::ComboBox&, juce::Label&) override;
    void drawPopupMenuBackground(juce::Graphics&, int width, int height) override;
    void drawPopupMenuItem(juce::Graphics&, const juce::Rectangle<int>&, bool, bool, bool, bool, bool,
                           const juce::String&, const juce::String&, const juce::Drawable*, const juce::Colour*) override;
    void drawPopupMenuSectionHeader(juce::Graphics&, const juce::Rectangle<int>&, const juce::String&) override;
    void getIdealPopupMenuItemSize(const juce::String&, bool, int, int&, int&) override;
    juce::Font getPopupMenuFont() override;
    int getPopupMenuBorderSize() override { return 6; }
    int getMenuWindowFlags() override { return 0; } // the menu draws its own rounded frame
    void drawCallOutBoxBackground(juce::CallOutBox&, juce::Graphics&, const juce::Path&, juce::Image&) override;
    void drawScrollbar(juce::Graphics&, juce::ScrollBar&, int, int, int, int, bool, int, int, bool, bool) override;
    int getDefaultScrollbarWidth() override { return 10; }
    void drawTooltip(juce::Graphics&, const juce::String&, int, int) override;
    juce::Rectangle<int> getTooltipBounds(const juce::String&, juce::Point<int>, juce::Rectangle<int>) override;
    void drawTickBox(juce::Graphics&, juce::Component&, float, float, float, float, bool, bool, bool, bool) override;
    void fillTextEditorBackground(juce::Graphics&, int, int, juce::TextEditor&) override;
    void drawTextEditorOutline(juce::Graphics&, int, int, juce::TextEditor&) override;
    void drawProgressBar(juce::Graphics&, juce::ProgressBar&, int, int, double, const juce::String&) override;
    void drawAlertBox(juce::Graphics&, juce::AlertWindow&, const juce::Rectangle<int>&, juce::TextLayout&) override;
    juce::Font getAlertWindowTitleFont() override;
    juce::Font getAlertWindowMessageFont() override;
    juce::Font getAlertWindowFont() override;
    juce::Typeface::Ptr getTypefaceForFont(const juce::Font&) override;

    /** The rounded outline of a control, square where it joins a neighbour. */
    static juce::Path controlShape(juce::Rectangle<float>, float radius, int connectedEdges);
};

/** Shared palette, surfaces and LookAndFeel setup for the application's UI:
    warm charcoal layers with one amber accent. */
class AmberTheme final
{
public:
    // Layers, from the window background up to raised controls.
    static juce::Colour background() noexcept { return juce::Colour { 0xff121110 }; }
    static juce::Colour panel() noexcept { return juce::Colour { 0xff1a1816 }; }         // toolbars, headers
    static juce::Colour surface() noexcept { return juce::Colour { 0xff211e1b }; }       // cards, windows
    static juce::Colour surfaceRaised() noexcept { return juce::Colour { 0xff2c2824 }; } // cards on cards
    static juce::Colour control() noexcept { return juce::Colour { 0xff312c27 }; }       // button face
    static juce::Colour well() noexcept { return juce::Colour { 0xff0d0c0b }; }          // displays, tracks, inputs
    static juce::Colour outline() noexcept { return juce::Colours::white.withAlpha(0.08f); }

    // Accent and text.
    static juce::Colour amber() noexcept { return juce::Colour { 0xffe9a84c }; }
    static juce::Colour amberBright() noexcept { return juce::Colour { 0xffffc875 }; }
    static juce::Colour text() noexcept { return juce::Colour { 0xfff2eadf }; }
    static juce::Colour subduedText() noexcept { return juce::Colour { 0xffa99d8e }; }
    static juce::Colour faintText() noexcept { return juce::Colour { 0xff73695d }; }
    static juce::Colour onText() noexcept { return juce::Colour { 0xff1d1409 }; }        // text on accent fills

    // Signals.
    static juce::Colour danger() noexcept { return juce::Colour { 0xffe2725b }; }
    static juce::Colour record() noexcept { return juce::Colour { 0xffef5a4f }; }
    static juce::Colour positive() noexcept { return juce::Colour { 0xff78c47b }; }
    static juce::Colour midi() noexcept { return juce::Colour { 0xff62aee8 }; }

    /** Corner radii shared by cards and controls. */
    static constexpr float cardRadius = 12.0f;
    static constexpr float controlRadius = 7.0f;
    /** How far a corner blends into its edges: 0 is a plain circular arc, 0.6 a
        continuous-curvature (G2) corner that starts 1.6 radii before the corner. */
    static constexpr float cornerSmoothing = 0.6f;

    /** A rounded rectangle with continuous-curvature corners. Corners passed as
        false stay square; radius and smoothing shrink to fit small rectangles. */
    static juce::Path roundedShape(juce::Rectangle<float>, float radius, bool topLeft = true, bool topRight = true,
                                   bool bottomLeft = true, bool bottomRight = true);
    /** Fill and outline of roundedShape, in place of fill/drawRoundedRectangle. */
    static void fillRounded(juce::Graphics&, juce::Rectangle<float>, float radius);
    static void strokeRounded(juce::Graphics&, juce::Rectangle<float>, float radius, float thickness = 1.0f);

    /** Regular and semibold UI text. */
    static juce::Font font(float height, bool bold = false);
    /** Small spaced capitals for section titles. */
    static juce::Font captionFont(float height = 11.5f);

    /** The window backdrop: a quiet vertical gradient. */
    static void fillBackdrop(juce::Graphics&, juce::Rectangle<int>);
    /** A raised card with a soft shadow, a faint top light and a hairline frame. */
    static void drawCard(juce::Graphics&, juce::Rectangle<float>, float radius = cardRadius, bool shadow = true);
    /** A flat card without a shadow, for cards inside cards. */
    static void drawInsetCard(juce::Graphics&, juce::Rectangle<float>, float radius = 9.0f, bool active = false);
    /** A recessed area: displays, meters, lists. */
    static void drawWell(juce::Graphics&, juce::Rectangle<float>, float radius = controlRadius);
    /** A spaced-capitals section title. */
    static void drawCaption(juce::Graphics&, const juce::String&, juce::Rectangle<int>,
                            juce::Justification = juce::Justification::centredLeft);
    /** A status light with a glow while it is on. */
    static void drawLed(juce::Graphics&, juce::Rectangle<float>, bool on, juce::Colour colour);

    /** Applies the palette to standard JUCE widgets in the supplied LookAndFeel. */
    static void applyTo(juce::LookAndFeel_V4& lookAndFeel);

private:
    AmberTheme() = delete;
};

/** Gives a window's native title bar the dark system look, so it matches the
    interface (Windows 10 2004 and later; elsewhere a no-op). Call it once the
    window is on the desktop, ideally before it becomes visible. */
void useDarkTitleBar(juce::Component& window);
} // namespace nam::ui
