#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "daw/ArrangementController.h"
#include "TimelineComponent.h"

namespace nam::ui
{
/** The lead sheet above the tracks. On top the song's parts as a strip: drag a part to move
    it, its right edge to change its length, click it for its dynamics. Below one chord per
    bar or per half bar.
    Click a bar and type ("Am7", "G/H"; two chords such as "Am G" split the
    bar), Enter keeps it, Tab goes on to the next bar, Esc cancels;
    right-click switches between whole and half bars or clears. */
class ChordTrackBar final : public juce::Component, public juce::SettableTooltipClient
{
public:
    ChordTrackBar(daw::ArrangementController&, const TimelineComponent&, int labelWidth);
    ~ChordTrackBar() override;
    /** Repaints when the view or the chords changed (called from the view's timer). */
    void update();
    /** "Jam-Track erstellen …": the label's "Jam-Track …" and the context menu. */
    std::function<void()> onAccompaniment;
    /** The chord progression editor, starting at this bar (0-based). */
    std::function<void(int bar)> onOpenEditor;

    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseMove(const juce::MouseEvent&) override;

    /** Height of the strip with the song's parts, and of the whole bar. */
    static constexpr int stripHeight = 20, preferredHeight = 48;

private:
    class Editor;
    /** Where "Jam-Track …" stands in the label. */
    [[nodiscard]] juce::Rectangle<int> jamZone() const;
    [[nodiscard]] float barToX(double bar) const;
    [[nodiscard]] double xToBar(float x) const;
    [[nodiscard]] double samplesPerBar() const;
    [[nodiscard]] size_t chordsHash() const;
    /** The slot (bar or half bar) at x: start and length in bars. */
    [[nodiscard]] std::pair<double, double> slotAt(float x, bool forceHalf) const;
    void startEditing(double bar, double length);
    void commit(bool moveOn);
    void cancel();
    void showMenu(double bar);
    /** The part whose box in the strip holds x, or -1. */
    [[nodiscard]] int sectionAt(float x) const;
    void showSectionMenu(int part, int bar);
    [[nodiscard]] static juce::String dynamicsName(const daw::ChordSection&);

    daw::ArrangementController& controller;
    const TimelineComponent& timeline;
    int labelWidth;
    std::unique_ptr<Editor> editor;
    double editBar = 0.0, editLength = 1.0;
    // A part being moved or resized in the strip.
    int dragPart = -1, dragFirstBar = 0, dragBars = 0, dragLow = 0, dragHigh = 0;
    bool dragResizes = false, dragMoved = false;
    double dragStartBar = 0.0;
    std::tuple<double, double, size_t, double> painted {};
};
} // namespace nam::ui
