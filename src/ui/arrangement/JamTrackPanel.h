#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "daw/ArrangementController.h"
#include "daw/Harmony.h"

namespace nam::ui
{
/** "Jam-Track erstellen": one dialog for everything that is generated - the
    chord progression, the drums and the tracks that play the chords.

    How it is laid out, and why:
    - One decision first: how much. Three steps ("Nur Akkorde", "Akkorde +
      Schlagzeug", the whole band) switch the building blocks below.
    - The building blocks are a short list, one line each: a switch, the name,
      and in plain words what will be made. Nothing else is on screen.
    - Details on demand: "Anpassen" opens the few options of one block in
      place (one at a time); what was chosen then shows in the block's line.
    - The dialog looks at the project: chords, a drum track or a part that
      exist already are kept, not made twice, unless switched on.
    - The rolled song has parts (intro, verse, pre-chorus, chorus ...) and
      dynamics over them - a curve that every generated track follows.
    - The last line says what "Erzeugen" will do; it is one undo step.
    Everything is reachable with the keyboard (Tab, Space, Enter, Esc) and
    named for screen readers. */
class JamTrackPanel final : public juce::Component
{
public:
    /** guitarSound: the effect chain (amp and cabinet) of the left (0) and right (1) rock guitar. */
    JamTrackPanel(daw::ArrangementController&, std::function<juce::ValueTree()> spaceEffect, std::function<juce::ValueTree(int side)> guitarSound);
    ~JamTrackPanel() override;

    std::function<void()> onDone;

    enum Block { chords, drums, rockBass, guitars, organ, pad, subBass, shimmer, space, numBlocks };
    /** For previews and tests: the style (0 rock band, 1 atmospheric), how much (0 ... 2), an opened block (or -1). */
    void show(int style, int scope, int openBlock);
    /** Only this block switched on and its options opened: "Neu würfeln …" of the editors. */
    void showOnly(Block);
    /** "Stil ändern" of a generated track: only its block and its options; "Übernehmen" makes the track anew. */
    void editTrack(const juce::Uuid& trackId);
    /** What "Erzeugen" would ask for. */
    [[nodiscard]] daw::ArrangementController::JamRequest request() const;

    void paint(juce::Graphics&) override;
    void resized() override;

private:
    class Row;
    class Disclosure;
    class Preview;
    [[nodiscard]] int chordBars() const;
    [[nodiscard]] bool rock() const { return style.getSelectedItemIndex() == 0; }
    [[nodiscard]] bool visible(Block) const;
    [[nodiscard]] bool on(Block) const;
    [[nodiscard]] std::array<bool, numBlocks> scopeBlocks(int scope) const;
    void applyScope(int scope);
    void styleChanged();
    void rollChords();
    void refresh();
    void open(int block);
    void layout();
    void create();

    daw::ArrangementController& controller;
    std::function<juce::ValueTree()> spaceEffect;
    std::function<juce::ValueTree(int)> guitarSound;
    bool hadChords = false, hadDrums = false, tempoTouched = false, emptyProject = true;
    std::array<bool, numBlocks> exists {};
    juce::Uuid drumTrack { juce::Uuid::null() }; // the drum track that is there: switched on, the drums are made anew on it
    daw::harmony::AutoResult rolled;
    juce::Random random;

    juce::Label heading, intro, styleLabel, tempoLabel, scopeLabel, result;
    juce::ComboBox style;
    juce::Slider tempo { juce::Slider::IncDecButtons, juce::Slider::TextBoxLeft };
    juce::TextButton scopes[3];
    // The options of the blocks (before the rows, which refer to them).
    juce::ComboBox tonic, mode, length, dynamics, genre, guitarRhythm, riff, registration, padRange, padColour, shimmerRhythm;
    juce::TextButton roll, drumRoll;
    int drumVariant = 0;       // another roll of the drum style's grooves and fills
    juce::Uuid edited { juce::Uuid::null() }; // "Stil ändern": the track, else null
    Block editedBlock = chords;
    std::unique_ptr<Preview> progression; // the song in parts: its dynamics as a curve, its chords
    juce::ToggleButton swell;
    std::array<std::unique_ptr<Row>, numBlocks> rows;
    juce::TextButton ok, cancel;
    int opened = -1;
};
} // namespace nam::ui
