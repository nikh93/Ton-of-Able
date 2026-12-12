#pragma once

#include <functional>

#include <juce_gui_basics/juce_gui_basics.h>

namespace nam::ui
{
/** The picture of the selected amp in the rig.

    Folded it is a thumbnail beside the "AMP" caption; a click unfolds it into
    a panel with the amp's name and the picture's credit. The owner animates
    the unfolding: it moves the bounds and tells the panel how far it is open
    (setReveal). A new amp fades over the old one.

    - Click: fold / unfold. Click on the credit line: the tone's page.
    - Right-click: onMenu (own picture, search again ...). */
class AmpImagePanel final : public juce::Component, public juce::TooltipClient
{
public:
    struct Content
    {
        juce::String key;       // the amp; a different key fades instead of switching
        juce::Image image;      // invalid: the placeholder with message and hint
        juce::String ampName;
        juce::String credit;    // e.g. "Bild: TONE3000 · @analog"
        juce::String pageTitle; // the tone's title, for the tooltip
        bool hasPage = false;   // the credit opens a page
        juce::String message;   // placeholder: what is going on
        juce::String hint;      // placeholder: what the user can do
        bool busy = false;      // placeholder: a lookup is running
    };

    std::function<void()> onToggle, onOpenPage, onMenu;

    AmpImagePanel();

    void setContent(Content);
    [[nodiscard]] const Content& content() const noexcept { return current.content; }
    /** 0: thumbnail, 1: open. Values between are the animation's frames. */
    void setReveal(float amount);
    /** Shows the new picture at once (for snapshots). */
    void finishFade();

    void paint(juce::Graphics&) override;
    void mouseMove(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    juce::String getTooltip() override;

private:
    struct Slot
    {
        Content content;
        juce::Image medium;   // for the animation's frames
        juce::Image thumb;    // for the folded state
        juce::Image backdrop; // tiny and blurred: fills the frame around pictures of another shape
        juce::Image fitted;   // exactly as large as it is drawn when open
    };

    void prepare(Slot&);
    void drawSlot(juce::Graphics&, Slot&, juce::Rectangle<float> area, float reveal, float alpha);
    void drawPlaceholder(juce::Graphics&, const Slot&, juce::Rectangle<float> area, float reveal, float alpha);
    void drawOverlay(juce::Graphics&, juce::Rectangle<float> area, float alpha);
    [[nodiscard]] juce::Rectangle<float> creditArea() const;
    [[nodiscard]] bool isOpen() const noexcept { return revealAmount > 0.5f; }
    void tick();

    Slot current, previous;
    float revealAmount = 0.0f;
    float fade = 1.0f;          // 0: previous picture, 1: current
    double lastTick = 0.0;
    bool hovered = false, overCredit = false;
    juce::VBlankAttachment frames;
};
} // namespace nam::ui
