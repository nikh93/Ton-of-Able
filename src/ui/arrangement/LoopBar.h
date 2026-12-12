#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "daw/ArrangementController.h"
#include "TimelineComponent.h"
#include "ui/components/Icons.h"

namespace nam::ui
{
/** The strip that folds out below the toolbar while the loop is in use: where
    the loop is and how long, buttons to move, halve and double it, the bars it
    counts as (which set the tempo while the project holds only audio) and one
    line that explains what fits the moment - the keys for what is being done,
    what a free recording does, what just happened. It closes with the loop. */
class LoopBar final : public juce::Component
{
public:
    LoopBar(daw::ArrangementController&, TimelineComponent&, int labelWidth);

    static constexpr int openHeight = 36;
    /** Called from the view's timer: follows the state and returns the height
        the bar wants now. It opens and closes in a few steps, and never while a
        mouse button is down (the tracks below would move under the mouse). */
    int update();
    /** Something was done with the loop in the timeline: explain what comes next. */
    void cue(TimelineComponent::LoopCue, int value);
    /** A free recording became the first loop. */
    void freeLoopFound(int bars, double bpm);
    /** The explaining line can be switched off (kept with the view's settings). */
    void setHintsShown(bool shown);
    [[nodiscard]] bool hintsShown() const noexcept { return showHints; }
    /** The keys of a command as the user has set them, e.g. "Strg + L". */
    std::function<juce::String(juce::CommandID)> keyText;
    /** Open at once, without the steps (design previews). */
    void openNow();

    void paint(juce::Graphics&) override;
    void resized() override;

private:
    enum class Topic { none, ranged, part, repeated, movedWithClips, found, counted };
    [[nodiscard]] bool wanted() const;
    [[nodiscard]] juce::String hint() const;
    [[nodiscard]] juce::String key(juce::CommandID) const;
    void setTopic(Topic, int value = 0, double seconds = 12.0);
    void rebuildCounts();
    void refresh();

    daw::ArrangementController& controller;
    TimelineComponent& timeline;
    int labelWidth;
    IconButton previous { Icon::chevronLeft }, next { Icon::chevronRight };
    juce::TextButton halve, twice, hintToggle;
    juce::OwnedArray<juce::TextButton> counts;
    juce::Rectangle<int> statusArea, countsLabelArea, countsUnitArea, hintArea;
    int height = 0;
    bool showHints = true;
    Topic topic = Topic::none;
    int topicValue = 0;
    double topicBpm = 0.0;
    juce::uint32 topicUntil = 0;
    // What the bar was last laid out and painted for.
    juce::String shownStatus, shownHint, shownCounts;
};
} // namespace nam::ui
