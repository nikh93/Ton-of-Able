#pragma once

#include <functional>
#include <memory>
#include <vector>

#include <juce_gui_basics/juce_gui_basics.h>

namespace nam::ui
{
/**
    The moment the setup assistant becomes the app.

    In front, the logo is forged: the pick's outline draws itself, the level
    bars rise, the anvil fills with glowing metal, a hammer blow throws sparks
    and a shock wave, the name appears. Behind it the assistant's card pours
    into the panels of the app, which fill with the real interface. Then the
    logo flies to its place in the top bar and the overlay is gone.

    The forging and the flight follow a pace (see Style); the blow itself (flash,
    jolt, shock wave, sparks) keeps its real speed.

    An ordinary start of the app plays the quick version: no assistant, the logo
    is forged in a moment and flies to its place.

    Everything is drawn from two snapshots, so it runs smoothly whatever the
    app is doing underneath. A click or a key skips to the end.
*/
class IntroAnimation final : public juce::Component
{
public:
    struct Scene
    {
        juce::Image assistant;                    // the assistant as last seen (may be null)
        juce::Rectangle<int> assistantCard;       // its card, the source of the panels
        juce::Image app;                          // the app, without the logo in its top bar
        float appScale = 1.0f;                    // image pixels per point of the app snapshot
        std::vector<juce::Rectangle<int>> panels; // the app's cards
        juce::Rectangle<int> topBar, statusBar;
        juce::Rectangle<int> brandArea;           // where the logo lands
    };

    enum class Style
    {
        full, // after the assistant: 7.5 seconds
        quick // an ordinary start: 3 seconds
    };

    explicit IntroAnimation(Scene, Style = Style::full);
    ~IntroAnimation() override;

    /** The logo has landed: remove the overlay and show the app's own logo. */
    std::function<void()> onFinished;

    /** Length of the timeline in seconds; how long that takes is the style's pace. */
    static constexpr double duration = 3.75;
    /** Real seconds from the first frame to the end. */
    double length() const { return pace.back().real; }
    /** Freezes the animation at a time in seconds of the timeline (for previews). */
    void showTime(double seconds);
    /** Lets a frozen animation run on in real time from a time of the timeline, up to onFinished. */
    void playFrom(double seconds);

    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override { skip(); }
    bool keyPressed(const juce::KeyPress&) override { skip(); return true; }

private:
    struct Spark
    {
        enum class Kind { scale, ember };
        Kind kind;       // glowing scale thrown from the anvil, an ember that drifts
        float angle, speed, life, size, delay;
        float drag;      // air resistance: the small ones stop sooner
        float phase;     // of its flicker
        bool bursts;     // breaks into a small star when it dies
    };

    /** A moment of the timeline and the real second at which it plays; in between it runs evenly. */
    struct Beat { double real, timeline; };

    double timelineAt(double real) const;
    double realAt(double timeline) const;
    void tick();
    void skip();
    void paintApp(juce::Graphics&, double t) const;
    void paintLogo(juce::Graphics&, double t) const;
    void paintSparks(juce::Graphics&, double t, juce::Point<float> origin, float brightness) const;
    void drawApp(juce::Graphics&, float opacity) const;

    Scene scene;
    std::vector<Beat> pace;
    std::vector<Spark> sparks;
    double startedAt = -1.0, frozenAt = -1.0, now = 0.0;
    bool finished = false;
    mutable juce::Image logoMask; // the landed logo's own shape: the passing light shows only there
    mutable float logoMaskScale = 0.0f;
    std::unique_ptr<juce::VBlankAttachment> frames;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(IntroAnimation)
};
} // namespace nam::ui
