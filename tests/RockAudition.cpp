// Offline audition of the rock accompaniment: writes what the arrangement
// would play for a small song - two guitar takes through their amp models and
// cabinets, the bass, the drums - as stems and as a mix, to judge by ear.
// Usage: RockAudition <resources directory> <output directory> [bpm] [riff] [organ preset, or - for none] [organ trial: soft/full/percussion/vibrato/drive/transpose]
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_dsp/juce_dsp.h>

#include "NAM/get_dsp.h"
#include "daw/Accompaniment.h"
#include "daw/DrumStyles.h"
#include "daw/GuitarSampler.h"
#include "daw/Harmony.h"
#include "daw/Organ.h"
#include "daw/SampleKit.h"

#include <filesystem>
#include <iomanip>
#include <iostream>

namespace
{
using namespace daw;
constexpr double rate = 48000.0;
constexpr int blockSize = 256;
using Stereo = juce::AudioBuffer<float>;

/** Plays the clips of a track on its instrument, the way the engine does. */
Stereo renderTrack(const ArrangementState& state, const Track& track, TrackInstrument& instrument, juce::int64 length)
{
    const auto grid = TimeGrid::of(state);
    const auto samplesPerQuarter = grid.samplesPerQuarter();
    Stereo output(2, static_cast<int>(length));
    output.clear();
    instrument.prepare(rate, blockSize);
    std::vector<DrumEvent> events(4096);
    for (juce::int64 position = 0; position < length; position += blockSize)
    {
        const auto count = static_cast<int>(std::min<juce::int64>(blockSize, length - position));
        int used = 0;
        for (const auto& clip : track.clips)
        {
            if (clip.notes != nullptr)
                for (const auto& note : *clip.notes)
                {
                    const auto on = clip.start + static_cast<juce::int64>(std::llround(note.start * samplesPerQuarter));
                    const auto off = std::max(on + 1, std::min(clip.start + clip.length, clip.start + static_cast<juce::int64>(std::llround(note.end() * samplesPerQuarter))));
                    if (on >= position && on < position + count)
                        events[static_cast<size_t>(used++)] = { static_cast<int>(on - position), static_cast<juce::uint8>(note.pitch), static_cast<juce::uint8>(note.velocity) };
                    if (off >= position && off < position + count)
                        events[static_cast<size_t>(used++)] = { static_cast<int>(off - position), static_cast<juce::uint8>(note.pitch), 0 };
                }
            else if (juce::isPositiveAndBelow(clip.pattern, static_cast<int>(track.patterns.size())))
                used += collectPatternEvents(track.patterns[static_cast<size_t>(clip.pattern)], samplesPerQuarter / 4.0, clip.start, clip.start + clip.length,
                                             clip.offset, position, count, events.data() + used, static_cast<int>(events.size()) - used, track.humanise);
        }
        sortEvents(events.data(), used);
        instrument.render(events.data(), used, output.getWritePointer(0, static_cast<int>(position)), output.getWritePointer(1, static_cast<int>(position)), count);
    }
    return output;
}

/** Amp model and cabinet as in a track's effect chain: mono in, no level matching. */
void amplify(Stereo& audio, const juce::File& modelFile, const juce::File& cabinetFile, float outputDb)
{
    auto model = nam::get_dsp(std::filesystem::path(modelFile.getFullPathName().toWideCharPointer()));
    model->Reset(rate, blockSize);
    model->prewarm();
    juce::dsp::Convolution cabinet;
    cabinet.loadImpulseResponse(cabinetFile, juce::dsp::Convolution::Stereo::no, juce::dsp::Convolution::Trim::yes, 0, juce::dsp::Convolution::Normalise::yes);
    cabinet.prepare({ rate, static_cast<juce::uint32>(blockSize), 1 });
    for (int position = 0; position < audio.getNumSamples(); position += blockSize)
    {
        const auto count = std::min(blockSize, audio.getNumSamples() - position);
        NAM_SAMPLE* channels[] { audio.getWritePointer(0, position) };
        model->process(channels, channels, count);
        juce::dsp::AudioBlock<float> block(channels, 1, static_cast<size_t>(count));
        cabinet.process(juce::dsp::ProcessContextReplacing<float>(block));
    }
    audio.applyGain(0, 0, audio.getNumSamples(), juce::Decibels::decibelsToGain(outputDb));
    audio.copyFrom(1, 0, audio, 0, 0, audio.getNumSamples());
}

void write(const juce::File& file, const Stereo& audio)
{
    file.deleteFile();
    juce::WavAudioFormat format;
    std::unique_ptr<juce::AudioFormatWriter> writer(format.createWriterFor(new juce::FileOutputStream(file), rate, 2, 24, {}, 0));
    if (writer == nullptr || ! writer->writeFromAudioSampleBuffer(audio, 0, audio.getNumSamples()))
        throw std::runtime_error("Cannot write " + file.getFullPathName().toStdString());
}

double decibels(const Stereo& audio, bool peak)
{
    double sum = 0.0, top = 0.0;
    for (int channel = 0; channel < audio.getNumChannels(); ++channel)
        for (int index = 0; index < audio.getNumSamples(); ++index)
        {
            const double value = audio.getSample(channel, index);
            sum += value * value;
            top = std::max(top, std::abs(value));
        }
    const auto rms = std::sqrt(sum / std::max(1, audio.getNumSamples() * audio.getNumChannels()));
    return juce::Decibels::gainToDecibels(peak ? top : rms, -120.0);
}
} // namespace

int main(int argc, char** argv)
{
    try
    {
        if (argc < 3)
            throw std::runtime_error("usage: RockAudition <resources directory> <output directory> [bpm] [riff] [organ preset | -]");
        const juce::File resources(juce::String::fromUTF8(argv[1])), out(juce::String::fromUTF8(argv[2]));
        out.createDirectory();

        ArrangementState state;
        state.sampleRate = rate;
        state.bpm = argc > 3 ? juce::String(argv[3]).getDoubleValue() : 132.0;
        const std::vector<std::pair<juce::String, juce::StringArray>> parts {
            { "Strophe 1", { "E5", "G5", "A5", "C5" } }, { "Refrain 1", { "C", "G", "D", "D" } },
            { "Strophe 2", { "E5", "G5", "A5", "C5" } }, { "Refrain 2", { "C", "G", "D", "D", "E5" } } };
        int bar = 0;
        // A seventh argument rolls a song instead: "arc", "build", "wave" or "none" (the dynamics), then "/" and the bars.
        if (argc > 7)
        {
            const auto wanted = juce::StringArray::fromTokens(juce::String(argv[7]), "/", "");
            const auto shape = wanted[0] == "build" ? harmony::Dynamics::build : wanted[0] == "wave" ? harmony::Dynamics::wave
                             : wanted[0] == "none" ? harmony::Dynamics::none : harmony::Dynamics::arc;
            juce::Random random(11);
            const auto song = harmony::autoFill(0, std::max(8, wanted[1].getIntValue()), random, harmony::AutoOptions { 4, harmony::Mode::aeolian, shape });
            state.chordSections = song.sections;
            for (const auto& section : song.sections)
            {
                harmony::apply(state, section);
                bar = std::max(bar, section.firstBar + section.bars);
                std::cout << "part " << section.name << "  bars " << section.firstBar + 1 << "-" << section.firstBar + section.bars << "  level " << section.level
                          << " -> " << section.endLevel() << "  " << section.text << '\n';
            }
        }
        else
        for (const auto& [name, chords] : parts)
        {
            state.chordSections.push_back({ name, bar, chords.size(), chords.joinIntoString(" | "), {} });
            for (const auto& chord : chords)
                edit::setChord(state, bar++, 1.0, chord);
        }
        const auto length = static_cast<juce::int64>(std::llround(bar * TimeGrid::of(state).samplesPerBar() + rate));

        // The drums first: bass and guitar play with them.
        const auto drumId = accompaniment::addRockDrums(state);
        if (const auto* made = state.findTrack(drumId))
            for (const auto& section : made->drumSections)
                std::cout << "drums " << section.name << "  bars " << section.firstBar + 1 << "-" << section.firstBar + section.bars << "  " << section.groove
                          << (section.fill.isNotEmpty() && section.fillEvery >= 0 ? "  fill: " + section.fill : juce::String()) << (section.crash ? "  crash" : "") << '\n';
        const auto layer = [&](AccompanimentStyle::Layer kind, int take)
        {
            auto track = edit::makeMidiTrack(state, "layer");
            AccompanimentStyle style;
            style.layer = kind;
            style.take = take;
            style.riff = argc > 4 ? juce::String(argv[4]).getIntValue() : 3;
            track.accompaniment = Accompaniment { style, true, {} };
            accompaniment::regenerate(state, track);
            return track;
        };
        {
            // The score, a sixteenth per character: kick and snare of the drum track, bass (o) and
            // guitar (X open across three strings, x open, m palm-muted).
            const auto form = accompaniment::songForm(state);
            const auto bassTrack = layer(AccompanimentStyle::Layer::rockBass, 0), guitarTrack = layer(AccompanimentStyle::Layer::guitar, 0);
            const auto line = [&](const Track& track, int inBar, bool isGuitar)
            {
                std::string text(16, '.');
                std::array<int, 16> strings {};
                const auto offset = static_cast<double>(track.clips.front().start) / TimeGrid::of(state).samplesPerQuarter();
                for (const auto& note : *track.clips.front().notes)
                {
                    const auto step = static_cast<int>(std::floor((note.start + offset) * 4.0 + 0.3)) - inBar * 16;
                    if (step < 0 || step >= 16)
                        continue;
                    ++strings[static_cast<size_t>(step)];
                    text[static_cast<size_t>(step)] = ! isGuitar ? 'o' : note.velocity < 64 ? 'm' : strings[static_cast<size_t>(step)] >= 3 ? 'X' : 'x';
                }
                return text;
            };
            // The organ: keys struck on the sixteenth; s = soft registration, v = full registration, F = full and the rotary speaker goes fast.
            const auto organScore = layer(AccompanimentStyle::Layer::organ, 0);
            const auto organLine = [&](int inBar)
            {
                std::string text(16, '.');
                const auto offset = static_cast<double>(organScore.clips.front().start) / TimeGrid::of(state).samplesPerQuarter();
                for (const auto& note : *organScore.clips.front().notes)
                    if (const auto step = static_cast<int>(std::floor((note.start + offset) * 4.0 + 0.3)) - inBar * 16; step >= 0 && step < 16)
                        text[static_cast<size_t>(step)] = note.velocity >= Organ::fastFromVelocity ? 'F' : note.velocity >= Organ::softBelowVelocity ? 'v' : 's';
                return text;
            };
            const auto mask = [](juce::uint64 hits) { std::string text(16, '.'); for (int step = 0; step < 16; ++step) if ((hits >> step) & 1u) text[static_cast<size_t>(step)] = 'o'; return text; };
            for (int inBar = 0; inBar < bar; ++inBar)
                std::cout << "bar " << (inBar + 1 < 10 ? " " : "") << inBar + 1 << "  kick " << mask(form.kick(inBar)) << "  snare " << mask(form.snare(inBar))
                          << "  bass " << line(bassTrack, inBar, false) << "  guitar " << line(guitarTrack, inBar, true) << "  organ " << organLine(inBar) << '\n';
        }
        juce::String error;
        const auto guitars = resources.getChildFile("guitars"), defaults = resources.getChildFile("defaults");
        const auto sampler = [&](const juce::String& bank, int take)
        {
            auto loaded = GuitarSampler::load(guitars, GuitarSampler::settingsFor(bank, take), error);
            if (loaded == nullptr)
                throw std::runtime_error(error.toStdString());
            return loaded;
        };

        auto left = renderTrack(state, layer(AccompanimentStyle::Layer::guitar, 0), *sampler(GuitarSampler::guitarBankId(), 0), length);
        auto right = renderTrack(state, layer(AccompanimentStyle::Layer::guitar, 1), *sampler(GuitarSampler::guitarBankId(), 1), length);
        write(out.getChildFile("gitarre-L-DI.wav"), left);
        std::cout << "guitar DI      peak " << decibels(left, true) << " dBFS, rms " << decibels(left, false) << " dBFS\n";
        for (int side = 0; side < 2; ++side)
        {
            const auto& rig = accompaniment::rockGuitarRig(side);
            amplify(side == 0 ? left : right, defaults.getChildFile(rig.model), defaults.getChildFile(rig.cabinet), rig.outputDb);
        }
        auto bass = renderTrack(state, layer(AccompanimentStyle::Layer::rockBass, 0), *sampler(GuitarSampler::bassBankId(), 0), length);
        // The organ, alone in several registrations and (the one named) in the mix.
        const auto organPreset = argc > 5 ? juce::String(argv[5]) : Organ::rockPresetId();
        const auto organTrack = layer(AccompanimentStyle::Layer::organ, 0);
        Stereo organ(2, static_cast<int>(length));
        organ.clear();
        for (const auto& preset : Organ::presets())
        {
            Organ instrument(Organ::settingsFor(preset.id));
            auto stem = renderTrack(state, organTrack, instrument, length);
            std::cout << "organ " << std::left << std::setw(12) << preset.id << " peak " << decibels(stem, true) << " dBFS, rms " << decibels(stem, false) << " dBFS\n";
            write(out.getChildFile(juce::String("orgel-") + preset.id + ".wav"), stem);
            if (organPreset == preset.id)
                organ = stem;
        }
        // An experiment: "soft/full/percussion/vibrato/drive/transpose", written as orgel-versuch.wav and used in the mix.
        if (argc > 6)
        {
            const auto parts = juce::StringArray::fromTokens(juce::String(argv[6]), "/", "");
            Organ::Settings own;
            for (int bar = 0; bar < 9; ++bar)
            {
                own.soft[static_cast<size_t>(bar)] = parts[0][bar] - '0';
                own.drawbars[static_cast<size_t>(bar)] = parts[1][bar] - '0';
            }
            own.percussion = parts[2].getIntValue();
            own.vibrato = parts[3].getIntValue();
            own.drive = parts[4].getIntValue();
            auto moved = organTrack;
            auto notes = std::make_shared<MidiNotes>(*moved.clips.front().notes);
            for (auto& note : *notes)
                note.pitch += parts[5].getIntValue();
            moved.clips.front().notes = notes;
            Organ instrument(Organ::settingsFor(own));
            organ = renderTrack(state, moved, instrument, length);
            std::cout << "organ versuch      peak " << decibels(organ, true) << " dBFS, rms " << decibels(organ, false) << " dBFS\n";
            write(out.getChildFile("orgel-versuch.wav"), organ);
        }

        const auto* drumTrack = state.findTrack(drumId);
        auto kit = SampleKit::load(resources.getChildFile("drums"), SampleKit::defaultKitId(), error);
        if (drumTrack == nullptr || kit == nullptr)
            throw std::runtime_error("drums: " + error.toStdString());
        auto drums = renderTrack(state, *drumTrack, *kit, length);

        write(out.getChildFile("gitarre-L-amp.wav"), left);
        write(out.getChildFile("gitarre-R-amp.wav"), right);
        write(out.getChildFile("bass.wav"), bass);
        write(out.getChildFile("drums.wav"), drums);
        for (const auto& [name, stem] : { std::pair { "guitar L amp ", &left }, std::pair { "guitar R amp ", &right }, std::pair { "bass         ", &bass }, std::pair { "drums        ", &drums } })
            std::cout << name << "  peak " << decibels(*stem, true) << " dBFS, rms " << decibels(*stem, false) << " dBFS\n";

        // The mix with the track levels the rock mode sets (volumes in dB, guitars hard left and right).
        const auto guitarDb = accompaniment::rockGuitarVolumeDb, bassDb = accompaniment::rockBassVolumeDb;
        const auto drumGain = juce::Decibels::decibelsToGain(drumTrack->mixer->volumeDb.load());
        Stereo mix(2, static_cast<int>(length));
        mix.clear();
        mix.addFrom(0, 0, left, 0, 0, mix.getNumSamples(), juce::Decibels::decibelsToGain(guitarDb));
        mix.addFrom(1, 0, right, 0, 0, mix.getNumSamples(), juce::Decibels::decibelsToGain(guitarDb));
        for (int channel = 0; channel < 2; ++channel)
        {
            mix.addFrom(channel, 0, bass, channel, 0, mix.getNumSamples(), juce::Decibels::decibelsToGain(bassDb));
            mix.addFrom(channel, 0, drums, channel, 0, mix.getNumSamples(), drumGain);
        }
        std::cout << "mix, no organ  peak " << decibels(mix, true) << " dBFS, rms " << decibels(mix, false) << " dBFS\n";
        write(out.getChildFile("mix-ohne-orgel.wav"), mix);
        for (int channel = 0; channel < 2; ++channel)
            mix.addFrom(channel, 0, organ, channel, 0, mix.getNumSamples(), juce::Decibels::decibelsToGain(accompaniment::rockOrganVolumeDb));
        std::cout << "mix            peak " << decibels(mix, true) << " dBFS, rms " << decibels(mix, false) << " dBFS\n";
        write(out.getChildFile("mix-wie-in-der-app.wav"), mix);
        // How loud each part is: the mix and the stems (dBFS rms).
        const auto samplesPerBar = TimeGrid::of(state).samplesPerBar();
        const auto partLevel = [&](const Stereo& audio, const ChordSection& part)
        {
            const auto from = static_cast<int>(std::llround(part.firstBar * samplesPerBar));
            const auto to = std::min(audio.getNumSamples(), static_cast<int>(std::llround((part.firstBar + part.bars) * samplesPerBar)));
            double sum = 0.0;
            for (int channel = 0; channel < audio.getNumChannels(); ++channel)
                for (int index = from; index < to; ++index)
                    sum += static_cast<double>(audio.getSample(channel, index)) * audio.getSample(channel, index);
            return juce::Decibels::gainToDecibels(std::sqrt(sum / std::max(1, (to - from) * audio.getNumChannels())), -120.0);
        };
        std::cout << std::fixed << std::setprecision(1);
        for (const auto& part : state.chordSections)
            std::cout << "level " << std::left << std::setw(12) << part.name.toStdString() << " mix " << std::setw(7) << partLevel(mix, part) << " guitar L " << std::setw(7) << partLevel(left, part)
                      << " guitar R " << std::setw(7) << partLevel(right, part) << " bass " << std::setw(7) << partLevel(bass, part) << " drums " << std::setw(7) << partLevel(drums, part)
                      << " organ " << partLevel(organ, part) << '\n';
        return 0;
    }
    catch (const std::exception& e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
