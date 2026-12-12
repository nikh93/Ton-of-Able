#include <algorithm>

#include <juce_core/juce_core.h>

#include "../src/daw/Arrangement.h"
#include "../src/daw/DawText.h"
#include "../src/daw/MidiExport.h"

namespace
{
using namespace daw;

struct NoteOn
{
    double tick;
    int channel, pitch, velocity;
};

std::vector<NoteOn> noteOns(const juce::MidiFile& file, int track)
{
    std::vector<NoteOn> result;
    const auto* sequence = file.getTrack(track);
    for (int index = 0; sequence != nullptr && index < sequence->getNumEvents(); ++index)
        if (const auto& message = sequence->getEventPointer(index)->message; message.isNoteOn())
            result.push_back({ message.getTimeStamp(), message.getChannel(), message.getNoteNumber(), message.getVelocity() });
    return result;
}

juce::String trackName(const juce::MidiFile& file, int track)
{
    const auto* sequence = file.getTrack(track);
    for (int index = 0; sequence != nullptr && index < sequence->getNumEvents(); ++index)
        if (const auto& message = sequence->getEventPointer(index)->message; message.isTrackNameEvent())
            return message.getTextFromTextMetaEvent();
    return {};
}

class MidiExportTests final : public juce::UnitTest
{
public:
    MidiExportTests() : UnitTest("MIDI export: notes, drum hits, tempo, track choice", "DAW") {}

    void runTest() override
    {
        ArrangementState state;
        state.sampleRate = 48000.0;
        state.bpm = 120.0; // a quarter = 24000 samples
        state.beatsPerBar = 3;
        state.beatUnit = 4;
        const auto quarter = 24000;

        auto keys = edit::makeMidiTrack(state, text("Tasten"));
        // Beat 0 lies 2 quarters before the clip start: the first note was trimmed away.
        auto clip = edit::makeMidiClip("Riff", 4 * quarter, 4 * quarter,
                                       { { 1.0, 1.0, 50, 90 }, { 2.0, 1.0, 60, 100 }, { 3.5, 4.0, 64, 70 }, { 6.5, 1.0, 67, 80 } });
        clip.offset = 2.0 * quarter;
        keys.clips.push_back(clip);
        const auto keysIndex = edit::addTrack(state, keys);

        auto drums = edit::makeDrumTrack(state, "Drums");
        DrumPattern pattern;
        pattern.steps = 4;
        pattern.velocity[0][0] = 110; // kick on every quarter (4 sixteenths)
        drums.patterns = { pattern };
        drums.clips.push_back(edit::makePatternClip(0, "Beat", 0, 2 * quarter));
        const auto drumsIndex = edit::addTrack(state, drums);

        auto guitar = edit::makeTrack(state, "Gitarre");
        Clip audio;
        audio.start = 0;
        audio.length = quarter;
        audio.sourceSamples = quarter;
        guitar.clips.push_back(audio);
        const auto guitarIndex = edit::addTrack(state, guitar);
        edit::addTrack(state, edit::makeTrack(state, "Leer"));
        const auto returnTrack = edit::makeReturnTrack(state);
        expect(returnTrack.has_value());
        edit::addTrack(state, *returnTrack);

        beginTest("Only MIDI and drum tracks can be exported; audio tracks are named, empty and return tracks not");
        {
            const auto found = midiexport::candidates(state);
            expect(found.exportable == std::vector<int> { keysIndex, drumsIndex });
            expect(found.notExportable == std::vector<int> { guitarIndex });
        }

        const auto ids = std::vector<juce::Uuid> { state.tracks[static_cast<size_t>(keysIndex)].id,
                                                   state.tracks[static_cast<size_t>(drumsIndex)].id,
                                                   state.tracks[static_cast<size_t>(guitarIndex)].id };
        const auto file = midiexport::makeFile(state, ids, 0, 8 * quarter);

        beginTest("Type 1 layout: a tempo track, then one track per chosen MIDI track (audio skipped)");
        {
            expectEquals(file.getNumTracks(), 3);
            expectEquals(static_cast<int>(file.getTimeFormat()), midiexport::ticksPerQuarter);
            juce::MidiMessageSequence tempos, signatures;
            file.findAllTempoEvents(tempos);
            file.findAllTimeSigEvents(signatures);
            expectEquals(tempos.getNumEvents(), 1);
            expectWithinAbsoluteError(tempos.getEventPointer(0)->message.getTempoSecondsPerQuarterNote(), 0.5, 1.0e-6);
            int numerator = 0, denominator = 0;
            expectEquals(signatures.getNumEvents(), 1);
            signatures.getEventPointer(0)->message.getTimeSignatureInfo(numerator, denominator);
            expectEquals(numerator, 3);
            expectEquals(denominator, 4);
            expectEquals(trackName(file, 1), text("Tasten"));
            expectEquals(trackName(file, 2), juce::String("Drums"));
        }

        beginTest("MIDI notes sit where they play: trimmed notes left out, the last cut at the clip end");
        {
            const auto notes = noteOns(file, 1);
            expectEquals(static_cast<int>(notes.size()), 2); // 67 starts after the clip end
            const auto ppq = static_cast<double>(midiexport::ticksPerQuarter);
            expectEquals(notes[0].pitch, 60);
            expectEquals(notes[0].tick, 4.0 * ppq); // beat 2 of the content = clip start
            expectEquals(notes[0].channel, midiexport::noteChannel);
            expectEquals(notes[0].velocity, 100);
            expectEquals(notes[1].tick, 5.5 * ppq);
            // The long note (64) ends with the clip, at quarter 8.
            const auto* sequence = file.getTrack(1);
            for (int index = 0; index < sequence->getNumEvents(); ++index)
                if (const auto& message = sequence->getEventPointer(index)->message; message.isNoteOff() && message.getNoteNumber() == 64)
                    expectEquals(message.getTimeStamp(), 8.0 * ppq);
        }

        beginTest("Drum patterns become General MIDI hits on channel 10, repeated over the clip");
        {
            const auto hits = noteOns(file, 2);
            expectEquals(static_cast<int>(hits.size()), 2);
            for (size_t index = 0; index < hits.size(); ++index)
            {
                expectEquals(hits[index].tick, static_cast<double>(index * midiexport::ticksPerQuarter));
                expectEquals(hits[index].channel, midiexport::drumChannel);
                expectEquals(hits[index].pitch, drumLanes()[0].note);
                expectEquals(hits[index].velocity, 110);
            }
        }

        beginTest("Swing as played: every second sixteenth comes late by swing x step");
        {
            auto swung = edit::makeDrumTrack(state, "Swing");
            DrumPattern groove;
            groove.steps = 4;
            groove.swing = 0.5f;
            groove.velocity[1][1] = 100; // second sixteenth
            swung.patterns = { groove };
            swung.clips.push_back(edit::makePatternClip(0, "Swing", 0, quarter));
            const auto index = edit::addTrack(state, swung);
            const auto hits = noteOns(midiexport::makeFile(state, { state.tracks[static_cast<size_t>(index)].id }, 0, quarter), 1);
            expectEquals(static_cast<int>(hits.size()), 1);
            if (! hits.empty())
                expectEquals(hits[0].tick, 1.5 * midiexport::ticksPerQuarter / 4.0);
        }

        beginTest("An export range moves time zero to its start and cuts what lies outside");
        {
            const auto ranged = midiexport::makeFile(state, { state.tracks[static_cast<size_t>(keysIndex)].id }, 5 * quarter, 7 * quarter);
            const auto notes = noteOns(ranged, 1);
            expectEquals(static_cast<int>(notes.size()), 1);
            expectEquals(notes[0].pitch, 64);
            expectEquals(notes[0].tick, 0.5 * midiexport::ticksPerQuarter);
            double end = 0.0;
            for (int track = 0; track < ranged.getNumTracks(); ++track)
                end = std::max(end, ranged.getTrack(track)->getEndTime());
            expectEquals(end, 2.0 * midiexport::ticksPerQuarter);
        }

        beginTest("Written to disk and read back");
        {
            const auto target = juce::File::createTempFile(".mid");
            state.exportStart = 0;
            state.exportEnd = 8 * quarter;
            expect(midiexport::write(state, { ids[0] }, target).wasOk());
            juce::FileInputStream input(target);
            juce::MidiFile readBack;
            expect(readBack.readFrom(input));
            expectEquals(readBack.getNumTracks(), 2);
            expectEquals(static_cast<int>(noteOns(readBack, 1).size()), 2);
            target.deleteFile();
            expect(midiexport::write(state, { state.tracks[static_cast<size_t>(guitarIndex)].id }, target).failed());
            expect(! target.existsAsFile());
        }
    }
};

static MidiExportTests midiExportTests;
} // namespace
