#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "daw/ArrangementController.h"
#include "daw/Harmony.h"

namespace nam::ui
{
/** The chord progression editor behind the lead sheet: sections (a
    progression over a range of bars, repeated), a library of progressions
    per key in all church modes and harmonic/melodic minor (shown as scale
    degrees and chords), and an auto mode that picks a key and fills the bars
    with phrases and cadences. Every change shows in the lead sheet right away
    (one undo step each); a new song is rolled in "Jam-Track erstellen". */
class ChordProgressionEditor final : public juce::Component, private juce::Timer
{
public:
    ChordProgressionEditor(daw::ArrangementController&, int clickedBar);
    ~ChordProgressionEditor() override;

    std::function<void()> onClose;
    /** "Neu würfeln …": the chord block of "Jam-Track erstellen". */
    std::function<void()> onReroll;

    void paint(juce::Graphics&) override;
    void resized() override;

private:
    class SectionList;
    class LibraryList;

    [[nodiscard]] daw::harmony::Key key() const;
    [[nodiscard]] std::vector<const daw::harmony::Progression*> filteredLibrary() const;
    void selectSection(int index);
    void showSection();
    void storeSection();
    void addSection(int firstBar, int bars, const juce::String& text);
    void takeFromLibrary();
    /** Writes the parts to the project, if they differ from it. */
    void commit();
    void timerCallback() override;
    void refreshLibrary();

    daw::ArrangementController& controller;
    std::vector<daw::ChordSection> sections;
    int selected = -1;
    bool updating = false;
    bool typing = false; // text typed and not yet in the project

    juce::Label sectionsTitle, libraryTitle, nameLabel, fromLabel, barsLabel, textLabel, hint, keyLabel, modeLabel, lengthLabel, preview;
    std::unique_ptr<SectionList> sectionModel;
    std::unique_ptr<LibraryList> libraryModel;
    juce::ListBox sectionBox, libraryBox;
    juce::TextButton addButton, duplicateButton, removeButton, takeButton, autoButton, closeButton;
    juce::TextEditor nameEditor, textEditor;
    juce::Slider fromSlider { juce::Slider::IncDecButtons, juce::Slider::TextBoxLeft },
                 barsSlider { juce::Slider::IncDecButtons, juce::Slider::TextBoxLeft };
    juce::ComboBox tonicBox, modeBox, lengthBox;
};
} // namespace nam::ui
