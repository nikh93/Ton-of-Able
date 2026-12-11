#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "daw/ArrangementController.h"
#include "daw/Organ.h"

namespace nam::ui
{
/** Nine drawbars of a tonewheel organ: pulled towards the player (down) they get louder, 0 ... 8. */
class DrawbarBank final : public juce::Component
{
public:
    DrawbarBank();
    void setValues(const std::array<int, 9>& values);
    [[nodiscard]] const std::array<int, 9>& values() const noexcept { return bars; }
    std::function<void()> onChange;

    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    [[nodiscard]] juce::Rectangle<float> column(int bar) const;
    [[nodiscard]] float step() const;
    void set(int bar, int value);

    std::array<int, 9> bars {};
    int dragged = -1;
};

/** The settings of a track's tonewheel organ (daw::Organ): a registration to choose, the drawbars
    of the soft and the full registration, percussion, vibrato/chorus, rotary speaker and overdrive.
    Every change sounds at once; the buttons below the drawbars hold a chord to listen. */
class OrganEditor final : public juce::Component
{
public:
    OrganEditor(daw::ArrangementController&, const juce::Uuid& track);
    ~OrganEditor() override;

    void paint(juce::Graphics&) override;
    void resized() override;

private:
    [[nodiscard]] daw::Organ::Settings shown() const;
    void show(const daw::Organ::Settings&);
    void changed();
    void hold(int button, bool down);

    daw::ArrangementController& controller;
    juce::Uuid track;
    int holding = -1;
    juce::Label heading, summary, presetLabel, softCaption, fullCaption, softDigits, fullDigits;
    juce::Label percussionLabel, vibratoLabel, rotaryLabel, driveLabel, hint;
    juce::ComboBox preset, percussion, vibrato, rotary, drive;
    juce::ToggleButton percussionSoft, percussionFast;
    DrawbarBank soft, full;
    juce::TextButton playSoft, playFull, playFast, sameAsFull;
};
} // namespace nam::ui
