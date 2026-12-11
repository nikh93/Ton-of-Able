#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "daw/ArrangementController.h"

namespace nam::ui
{
/** "Begleitung aus Akkorden": chooses the mode - atmospheric synth layers
    (pad, bass, shimmer) or the rock band (doubled rhythm guitar through amp
    models, picked bass, drums) - and its style, then creates linked tracks;
    for an existing accompaniment track it edits that track's style. */
class AccompanimentPanel final : public juce::Component
{
public:
    /** editTrack null: create new tracks, else edit this track.
        guitarSound: the effect chain (amp and cabinet) of the left (0) and right (1) rock guitar. */
    AccompanimentPanel(daw::ArrangementController&, const juce::Uuid& editTrack, std::function<juce::ValueTree()> spaceEffect,
                       std::function<juce::ValueTree(int side)> guitarSound = {});

    std::function<void()> onDone;
    /** Shows the rock mode (true) or the atmospheric layers; without effect while editing a track. */
    void setRockMode(bool rock) { mode.setSelectedId(rock ? 2 : 1, juce::sendNotificationSync); }

    void paint(juce::Graphics&) override;
    void resized() override;

private:
    void apply();
    void showMode();
    [[nodiscard]] bool rockMode() const { return editingRock || (! editing && mode.getSelectedId() == 2); }
    [[nodiscard]] daw::AccompanimentStyle styleFor(daw::AccompanimentStyle::Layer) const;

    daw::ArrangementController& controller;
    juce::Uuid editTrack;
    std::function<juce::ValueTree()> spaceEffect;
    std::function<juce::ValueTree(int)> guitarSound;
    bool editing = false, editingRock = false;
    juce::Label heading, summary, modeLabel, rangeLabel, colourLabel, rhythmLabel, guitarRhythmLabel, guitarRiffLabel, rockHint;
    juce::ComboBox mode;
    juce::ToggleButton pad, bass, shimmer, swell, space;
    juce::ToggleButton guitars, rockBass, rockOrgan, rockDrums;
    juce::ComboBox range, colour, rhythm, guitarRhythm, guitarRiff;
    juce::TextButton ok, cancel;
};
} // namespace nam::ui
