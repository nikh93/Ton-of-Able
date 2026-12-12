#pragma once

#include <map>
#include <memory>
#include <vector>

#include <juce_gui_basics/juce_gui_basics.h>

#include "TimelineComponent.h"
#include "JamTrackPanel.h"
#include "ChordProgressionEditor.h"
#include "ChordTrackBar.h"
#include "DrumArrangementEditor.h"
#include "ExportRangeBar.h"
#include "LoopBar.h"
#include "PianoRollComponent.h"
#include "ui/components/Icons.h"
#include "TrackHeaderComponent.h"

namespace nam::ui
{
/** Multitrack arrangement view: transport and tool bars, track headers,
    timeline and scroll bars. Keyboard commands arrive through the app's
    command manager; their default keys follow common DAW conventions where possible
    (Space, F9, Ctrl+E, Ctrl+D, Ctrl+T, Ctrl+L, Ctrl+Z ...) and can be changed. */
class ArrangementView final : public juce::Component, private juce::Timer, private juce::ScrollBar::Listener
{
public:
    explicit ArrangementView(daw::ArrangementController&);
    ~ArrangementView() override;

    /** UI preferences (snap, zoom, export format, FFmpeg path, last project). */
    [[nodiscard]] juce::ValueTree saveState() const;
    void restoreState(const juce::ValueTree&);
    /** Called on shutdown: saves the project if it has unsaved changes. */
    void autosave();

    std::function<void(const juce::String&)> onStatus;
    /** Supplies the editor for a track's effect chain (needs the app's libraries). */
    std::function<std::unique_ptr<juce::Component>(const juce::Uuid& trackId)> createTrackFxEditor;
    void openTrackFx(const juce::Uuid& trackId);
    /** Supplies the drum machine editor (needs the app's plugin hosting). */
    std::function<std::unique_ptr<juce::Component>(const juce::Uuid& trackId, int pattern)> createDrumEditor;
    void openDrumMachine(const juce::Uuid& trackId, int pattern);
    /** Instrument menu of a MIDI track (built-in synth, VST3 instruments), set by the main window. */
    std::function<void(const juce::Uuid& trackId, juce::Component& target)> showInstrumentMenu;
    /** Effect settings for the "Atmo-Hall" return of accompaniments (e.g. Valhalla Supermassive). */
    std::function<juce::ValueTree()> createSpaceEffect;
    /** Effect settings of the rock accompaniment's guitars: an amp model and a cabinet for the left (0) and right (1) one. */
    std::function<juce::ValueTree(int side)> createGuitarSound;
    /** "Jam-Track erstellen": chord progression, drums and the tracks that play the chords, as much as wanted. */
    /** onlyBlock: a JamTrackPanel::Block that alone is switched on and opened, or -1. */
    void openJamTrack(int onlyBlock = -1, const juce::Uuid& editTrack = {});
    /** editTrack: a generated track whose style is changed ("Stil ändern") instead of making new ones. */
    /** The chord progression editor (sections, library, auto mode), starting at bar. */
    void openProgressionEditor(int bar);
    /** The drum arrangement editor of a drum track, starting at bar. */
    void openDrumArrangement(const juce::Uuid& trackId, int bar);
    void openPianoRoll(const juce::Uuid& clipId);
    /** The keys of a command as the user has set them ("Strg + L"), for the hints of the loop bar. */
    void setKeyText(std::function<juce::String(juce::CommandID)> source) { loopBar.keyText = std::move(source); }
    /** Design previews: a loop over bars 3-6 with the loop bar open, or the state before. */
    void previewLoop(bool shown);

    void paint(juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;
    /** Executes a keyboard command (see ui/shortcuts/Shortcuts.h); false if unknown. */
    bool performCommand(juce::CommandID);

private:
    class HeaderColumn;
    static constexpr int headerWidth = 250;
    static constexpr int toolbarHeight = 88;

    void timerCallback() override;
    void scrollBarMoved(juce::ScrollBar*, double newRangeStart) override;
    void stateChanged();
    void rebuildHeaders();
    void layoutHeaders();
    void updateScrollBars();
    void updateTransportButtons();
    void status(const juce::String& text) { if (onStatus) onStatus(text); }

    void chooseImport();
    void showExportMenu();
    void exportTo(bool stems, const juce::Uuid& singleTrack = juce::Uuid::null());
    /** Asks which MIDI and drum tracks go into the file (all ticked), names the tracks that cannot. */
    void exportMidi();
    void chooseMidiFile(std::vector<juce::Uuid> trackIds);
    void showProjectMenu();
    void showAddTrackMenu(juce::Component& target);
    void addNewTrackItems(juce::PopupMenu& menu);
    void openProject();
    void saveProject(bool forceChooser);

    daw::ArrangementController& controller;
    TimelineComponent timeline { controller };
    ExportRangeBar exportRange { controller, timeline, headerWidth };
    /** Folds out below the toolbar while the loop is in use. */
    LoopBar loopBar { controller, timeline, headerWidth };
    int loopBarHeight = 0;
    std::tuple<bool, juce::int64, juce::int64> loopBeforePreview {};
    /** What an export renders; the bar shows only for a range of its own. */
    enum class ExportScope { song, loop, custom };
    ExportScope exportScope = ExportScope::song;
    ChordTrackBar chordBar { controller, timeline, headerWidth };
    std::unique_ptr<HeaderColumn> headerColumn;
    std::vector<std::unique_ptr<TrackHeaderComponent>> headers;
    juce::ScrollBar horizontal { false }, vertical { true };

    IconButton toStart { Icon::toStart }, play { Icon::play }, stopButton { Icon::stop }, record { Icon::record };
    IconButton loop { Icon::loop }, metronome { Icon::metronome }, countIn { Icon::countIn };
    /** Tempo as a field: a click types, dragging up/down and the wheel change it. */
    struct TempoField final : juce::Label
    {
        std::function<void()> onDragStart, onDragEnd;
        std::function<void(int steps)> onDragSteps;
        std::function<void(int direction)> onWheel;
        void mouseDown(const juce::MouseEvent& event) override { dragging = false; juce::Label::mouseDown(event); }
        void mouseDrag(const juce::MouseEvent& event) override
        {
            if (isBeingEdited() || std::abs(event.getDistanceFromDragStartY()) < 4 && ! dragging)
                return;
            if (! dragging && onDragStart)
                onDragStart();
            dragging = true;
            if (onDragSteps)
                onDragSteps(-event.getDistanceFromDragStartY() / 4);
        }
        void mouseUp(const juce::MouseEvent& event) override
        {
            if (dragging && onDragEnd)
                onDragEnd();
            else if (! dragging)
                juce::Label::mouseUp(event);
            dragging = false;
        }
        void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& wheel) override
        {
            if (onWheel && wheel.deltaY != 0.0f && ! isBeingEdited())
                onWheel(wheel.deltaY > 0.0f ? 1 : -1);
        }
        bool dragging = false;
    };
    juce::Label position, clock, bpmLabel { {}, "BPM" }, masterLabel { {}, "MASTER" };
    bool tempoShownFree = false; // the label reads AUTO: the first recording sets the tempo
    TempoField bpm;
    double tempoDragOrigin = 120.0;
    juce::ComboBox signature, snap;
    juce::Slider master { juce::Slider::LinearHorizontal, juce::Slider::NoTextBox };
    IconButton pointerTool { Icon::pointer }, splitTool { Icon::scissors }, stretchTool { Icon::stretch };
    IconButton zoomOut { Icon::zoomOut }, zoomIn { Icon::zoomIn }, zoomFit { Icon::zoomFit };
    IconButton undo { Icon::undo }, redo { Icon::redo };
    IconButton importButton { Icon::importFile, "Import" }, exportButton { Icon::exportFile, "Export" };
    IconButton projectButton { Icon::folder };
    // Shown instead of Import/Export while an export runs.
    double exportFraction = 0.0;
    juce::ProgressBar exportBar { exportFraction };
    juce::TextButton cancelExportButton;
    juce::Rectangle<int> displayArea; // the dark "LCD" behind position, tempo and time signature

    daw::codecs::ExportFormat exportFormat = daw::codecs::ExportFormat::wav24;
    juce::File lastExportDirectory;
    std::shared_ptr<juce::FileChooser> chooser;
    bool followEnabled = true;
    std::map<juce::Uuid, std::unique_ptr<juce::DocumentWindow>> fxWindows, drumWindows, pianoWindows;
    std::unique_ptr<juce::DocumentWindow> accompanimentWindow, progressionWindow, drumArrangementWindow;
};
} // namespace nam::ui
