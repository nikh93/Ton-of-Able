#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "daw/ArrangementController.h"
#include "daw/DrumStyles.h"

namespace nam::ui
{
/** The drum counterpart of the chord progression editor, for one drum track:
    sections (a groove over a range of bars with fills and a crash), a library
    of grooves and fills by style shown as step grids. Every change shows on
    the drum track right away (one undo step each); new drums for the whole
    song are made in "Jam-Track erstellen". */
class DrumArrangementEditor final : public juce::Component, private juce::Timer
{
public:
    DrumArrangementEditor(daw::ArrangementController&, const juce::Uuid& trackId, int clickedBar);
    ~DrumArrangementEditor() override;

    std::function<void()> onClose;
    /** "Neu würfeln …": the drum block of "Jam-Track erstellen". */
    std::function<void()> onReroll;

    void paint(juce::Graphics&) override;
    void resized() override;

private:
    class SectionList;
    class LibraryList;

    [[nodiscard]] juce::StringArray patternNames() const;
    [[nodiscard]] const daw::DrumPattern* patternNamed(const juce::String&) const;
    void selectSection(int index);
    void showSection();
    void storeSection();
    void addSection(int firstBar, int bars);
    void refreshPatternChoices();
    void refreshLibrary();
    void takeFromLibrary(bool asFill);
    /** Writes the sections to the drum track, if they differ from it. */
    void commit();
    void timerCallback() override;

    daw::ArrangementController& controller;
    juce::Uuid trackId;
    std::vector<daw::DrumSection> sections;
    std::vector<daw::DrumPattern> added;   // library patterns not yet on the track
    int selected = -1;
    bool updating = false;
    bool typing = false; // a name typed and not yet in the project

    juce::Label sectionsTitle, libraryTitle, nameLabel, fromLabel, barsLabel, grooveLabel, fillLabel, everyLabel,
        styleLabel, kindLabel, info;
    std::unique_ptr<SectionList> sectionModel;
    std::unique_ptr<LibraryList> libraryModel;
    juce::ListBox sectionBox, libraryBox;
    juce::TextButton addButton, duplicateButton, removeButton, asGroove, asFill, autoButton, closeButton;
    juce::TextEditor nameEditor;
    juce::Slider fromSlider { juce::Slider::IncDecButtons, juce::Slider::TextBoxLeft },
                 barsSlider { juce::Slider::IncDecButtons, juce::Slider::TextBoxLeft };
    juce::ComboBox grooveBox, fillBox, everyBox, styleBox, kindBox;
    juce::ToggleButton crashToggle;
};
} // namespace nam::ui
