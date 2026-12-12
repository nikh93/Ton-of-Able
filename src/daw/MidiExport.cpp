#include "MidiExport.h"

#include <algorithm>
#include <cmath>

#include "DawText.h"
#include "Drums.h"

namespace daw::midiexport
{
namespace
{
struct Note
{
    juce::int64 on = 0, off = 0; // timeline samples
    int pitch = 60, velocity = 100;
};

// The notes of a MIDI clip as the engine plays them (collectMidiEvents): a note
// starting before the clip (trimmed away) is left out, one running over its end stops there.
void addMidiClip(const Clip& clip, double samplesPerQuarter, std::vector<Note>& out)
{
    const auto origin = static_cast<double>(clip.start) - clip.offset;
    for (const auto& note : *clip.notes)
    {
        const auto on = static_cast<juce::int64>(std::llround(origin + note.start * samplesPerQuarter));
        if (on >= clip.end())
            break; // sorted by start
        if (on < clip.start)
            continue;
        const auto off = std::min(clip.end(), static_cast<juce::int64>(std::llround(origin + note.end() * samplesPerQuarter)));
        out.push_back({ on, std::max(off, on + 1), note.pitch, note.velocity });
    }
}

// The hits of a drum-pattern clip, with swing and humanising as played. Drum notes
// are one-shots: each gets a sixteenth, the engine's long gate is not exported.
void addPatternClip(const Clip& clip, const DrumPattern& pattern, bool humanise, double samplesPerStep, std::vector<Note>& out)
{
    constexpr int block = 1 << 16;
    std::vector<DrumEvent> events(8192);
    const auto length = static_cast<juce::int64>(std::llround(samplesPerStep));
    for (auto position = clip.start; position < clip.end(); position += block)
    {
        const auto count = static_cast<int>(std::min<juce::int64>(block, clip.end() - position));
        const auto found = collectPatternEvents(pattern, samplesPerStep, clip.start, clip.end(), clip.offset, position, count,
                                                events.data(), static_cast<int>(events.size()), humanise);
        for (int index = 0; index < found; ++index)
            if (const auto& event = events[static_cast<size_t>(index)]; event.velocity > 0)
            {
                const auto on = position + event.offset;
                out.push_back({ on, on + std::max<juce::int64>(1, length), event.note, event.velocity });
            }
    }
}
} // namespace

bool canExport(const Track& track)
{
    return ! track.isReturn() && std::any_of(track.clips.begin(), track.clips.end(), [](const Clip& clip) { return clip.isGenerated(); });
}

Candidates candidates(const ArrangementState& state)
{
    Candidates result;
    for (size_t index = 0; index < state.tracks.size(); ++index)
    {
        const auto& track = state.tracks[index];
        if (canExport(track))
            result.exportable.push_back(static_cast<int>(index));
        else if (! track.isReturn() && ! track.clips.empty())
            result.notExportable.push_back(static_cast<int>(index));
    }
    return result;
}

juce::MidiFile makeFile(const ArrangementState& state, const std::vector<juce::Uuid>& trackIds, juce::int64 from, juce::int64 to)
{
    const auto grid = TimeGrid::of(state);
    const auto samplesPerQuarter = grid.samplesPerQuarter();
    const auto ticks = [&](juce::int64 sample)
    {
        return static_cast<double>(std::llround(static_cast<double>(sample - from) / samplesPerQuarter * ticksPerQuarter));
    };
    const auto end = ticks(std::max(from, to));

    juce::MidiFile file;
    file.setTicksPerQuarterNote(ticksPerQuarter);

    juce::MidiMessageSequence conductor;
    conductor.addEvent(juce::MidiMessage::tempoMetaEvent(static_cast<int>(std::lround(60.0e6 / state.bpm))), 0.0);
    conductor.addEvent(juce::MidiMessage::timeSignatureMetaEvent(state.beatsPerBar, state.beatUnit), 0.0);
    conductor.addEvent(juce::MidiMessage::endOfTrack(), end);
    file.addTrack(conductor);

    for (const auto& id : trackIds)
    {
        const auto* track = state.findTrack(id);
        if (track == nullptr || ! canExport(*track))
            continue;
        std::vector<Note> notes;
        for (const auto& clip : track->clips)
            if (clip.isMidi())
                addMidiClip(clip, samplesPerQuarter, notes);
            else if (clip.isPattern() && clip.pattern < static_cast<int>(track->patterns.size()))
                addPatternClip(clip, track->patterns[static_cast<size_t>(clip.pattern)], track->humanise, samplesPerQuarter / 4.0, notes);

        const auto channel = track->drums ? drumChannel : noteChannel;
        juce::MidiMessageSequence sequence;
        sequence.addEvent(juce::MidiMessage::textMetaEvent(3, track->name), 0.0);
        for (const auto& note : notes)
        {
            if (note.on < from || note.on >= to)
                continue;
            const auto on = ticks(note.on);
            const auto off = std::max(on + 1.0, ticks(std::min(note.off, to)));
            sequence.addEvent(juce::MidiMessage::noteOn(channel, juce::jlimit(0, 127, note.pitch), static_cast<juce::uint8>(juce::jlimit(1, 127, note.velocity))), on);
            sequence.addEvent(juce::MidiMessage::noteOff(channel, juce::jlimit(0, 127, note.pitch)), off);
        }
        sequence.sort();
        sequence.addEvent(juce::MidiMessage::endOfTrack(), std::max(end, sequence.getEndTime()));
        file.addTrack(sequence);
    }
    return file;
}

juce::Result write(const ArrangementState& state, const std::vector<juce::Uuid>& trackIds, const juce::File& target)
{
    const auto range = state.exportRange();
    if (range.second <= range.first)
        return juce::Result::fail(text("Nichts zu exportieren: das Arrangement ist leer."));
    const auto file = makeFile(state, trackIds, range.first, range.second);
    if (file.getNumTracks() <= 1)
        return juce::Result::fail(text("Keine der gewählten Spuren enthält MIDI."));

    juce::MemoryOutputStream data;
    if (! file.writeTo(data, 1))
        return juce::Result::fail(text("MIDI-Datei konnte nicht erstellt werden."));
    if (! target.replaceWithData(data.getData(), data.getDataSize()))
        return juce::Result::fail(text("Schreibfehler beim Export: ") + target.getFullPathName());
    return juce::Result::ok();
}
} // namespace daw::midiexport
