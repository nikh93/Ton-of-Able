#pragma once

#include <vector>

#include <juce_audio_basics/juce_audio_basics.h>

#include "Arrangement.h"

namespace daw
{
/** Standard MIDI file export (type 1): the notes of MIDI tracks and the hits of
    drum tracks, one MIDI track each, after a first track with tempo and time
    signature. Times start at the export range, like the audio export. */
namespace midiexport
{
constexpr int ticksPerQuarter = 960;
/** Drum tracks play on MIDI channel 10 (General MIDI percussion), all others on channel 1. */
constexpr int drumChannel = 10;
constexpr int noteChannel = 1;

/** True when the track holds MIDI or drum-pattern clips, the content a MIDI file can carry. */
[[nodiscard]] bool canExport(const Track&);

/** The tracks of an export dialog, as indices into state.tracks. */
struct Candidates
{
    std::vector<int> exportable;    // MIDI and drum tracks with clips
    std::vector<int> notExportable; // tracks with audio only; empty tracks and return tracks are left out
};
[[nodiscard]] Candidates candidates(const ArrangementState&);

/** The file for these tracks over [from, to) in samples. Notes starting before from are
    left out, notes running over to end there. */
[[nodiscard]] juce::MidiFile makeFile(const ArrangementState&, const std::vector<juce::Uuid>& trackIds, juce::int64 from, juce::int64 to);

/** makeFile() over the state's export range, written to target. */
juce::Result write(const ArrangementState&, const std::vector<juce::Uuid>& trackIds, const juce::File& target);
} // namespace midiexport
} // namespace daw
