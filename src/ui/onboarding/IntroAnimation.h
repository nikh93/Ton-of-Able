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

    explicit IntroAnimation(Scene);
    ~IntroAnimation() override;

    /** The logo has landed: remove the overlay and show the app's own logo. */
    std::function<void()> onFinished;

    static constexpr double duration = 3.75;
    /** Freezes the animation at a time in seconds (for previews). */
    void showTime(double seconds);

    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override { skip(); }
    bool keyPressed(const juce::KeyPress&) override { skip(); return true; }

private:
    struct Spark
    {
        float angle, speed, life, size, delay;
        bool landing; // the small burst when the logo reaches the top bar
    };

    void tick();
    void skip();
    void paintApp(juce::Graphics&, double t) const;
    void paintLogo(juce::Graphics&, double t) const;
    void paintSparks(juce::Graphics&, double t, juce::Point<float> origin, bool landing) const;
    void drawApp(juce::Graphics&, float opacity) const;

    Scene scene;
    std::vector<Spark> sparks;
    double startedAt = -1.0, frozenAt = -1.0, now = 0.0;
    bool finished = false;
    std::unique_ptr<juce::VBlankAttachment> frames;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(IntroAnimation)
};
} // namespace nam::ui
