#include "ProblemReport.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace problemreport
{
namespace
{
using Block = FlightRecorder::Block;

juce::String text(const char* utf8)
{
    return juce::String(juce::CharPointer_UTF8(utf8));
}

// German notation: the reports are read (and opened in a spreadsheet) in German.
juce::String number(double value, int decimals)
{
    return juce::String(value, decimals).replaceCharacter('.', ',');
}

juce::String clockTime(double seconds)
{
    const auto whole = static_cast<int>(seconds);
    return juce::String(whole / 60) + ":" + juce::String(whole % 60).paddedLeft('0', 2);
}

double blockMs(const Block& block, double rate)
{
    return 1000.0 * block.samples / rate;
}

/** Position of the block in the audio files, in seconds. */
double positionOf(const Block& block, const FlightRecorder::Capture& capture)
{
    return static_cast<double>(static_cast<std::uint32_t>(block.sample - capture.firstSample)) / capture.sampleRate;
}

juce::String trackName(const Input& input, int index)
{
    return index < input.trackNames.size() && input.trackNames[index].isNotEmpty() ? input.trackNames[index]
                                                                                    : "Spur " + juce::String(index + 1);
}

/** Where the time of a set of blocks went. */
struct Spent
{
    double total = 0.0, rig = 0.0, arrangement = 0.0;
    std::array<double, FlightRecorder::maximumTracks> tracks {};

    void add(const Block& block)
    {
        total += block.totalNs;
        rig += block.rigNs;
        arrangement += block.arrangementNs;
        for (int index = 0; index < block.trackCount; ++index)
            tracks[static_cast<size_t>(index)] += 1000.0 * block.trackMicros[static_cast<size_t>(index)];
    }

    [[nodiscard]] juce::String describe(const Input& input) const
    {
        if (total <= 0.0)
            return {};
        std::vector<std::pair<double, juce::String>> parts;
        parts.emplace_back(rig / total, "Live-Rig");
        double trackSum = 0.0;
        for (int index = 0; index < FlightRecorder::maximumTracks; ++index)
        {
            trackSum += tracks[static_cast<size_t>(index)];
            if (tracks[static_cast<size_t>(index)] > 0.0)
                parts.emplace_back(tracks[static_cast<size_t>(index)] / total, text("Spur „") + trackName(input, index) + text("“"));
        }
        parts.emplace_back(std::max(0.0, arrangement - trackSum) / total, "Mischen der Spuren");
        parts.emplace_back(std::max(0.0, total - rig - arrangement) / total, "Ein-/Ausgabe");
        std::sort(parts.begin(), parts.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        juce::StringArray named;
        for (const auto& [share, name] : parts)
            if (share >= 0.03 && named.size() < 4)
                named.add(name + " " + juce::String(juce::roundToInt(share * 100.0)) + " %");
        return named.joinIntoString(", ");
    }
};

juce::String listTimes(const std::vector<double>& times)
{
    juce::StringArray shown;
    for (size_t index = 0; index < times.size() && index < 40; ++index)
        shown.add(number(times[index], 2));
    return shown.joinIntoString("  ") + (times.size() > 40 ? text("  … (alle in bloecke.csv)") : juce::String());
}

juce::String systemFindings(const Input& input)
{
    if (input.system.empty())
        return {};
    float core = -1.0f, own = -1.0f, total = -1.0f, gpu = -1.0f, speed = 1.0e9f, free = 1.0e9f, memory = -1.0f;
    for (const auto& sample : input.system)
    {
        core = std::max(core, sample.busiestCore);
        own = std::max(own, sample.processCpu);
        total = std::max(total, sample.cpuTotal);
        gpu = std::max(gpu, sample.gpu);
        memory = std::max(memory, sample.processMemoryMb);
        if (sample.cpuSpeed >= 0.0f)
            speed = std::min(speed, sample.cpuSpeed);
        if (sample.memoryFreeMb >= 0.0f)
            free = std::min(free, sample.memoryFreeMb);
    }
    juce::StringArray parts;
    if (core >= 0.0f)
        parts.add(text("stärkster Kern bis ") + juce::String(juce::roundToInt(core)) + " %");
    if (total >= 0.0f)
        parts.add("alle Kerne zusammen bis " + juce::String(juce::roundToInt(total)) + " %");
    if (own >= 0.0f)
        parts.add("JamFoundry bis " + juce::String(juce::roundToInt(own)) + " % eines Kerns");
    if (speed < 1.0e8f)
        parts.add("Prozessortakt mindestens " + juce::String(juce::roundToInt(speed)) + " % des Nenntakts");
    if (gpu >= 0.0f)
        parts.add("Grafikkarte bis " + juce::String(juce::roundToInt(gpu)) + " %");
    if (free < 1.0e8f)
        parts.add("freier Speicher mindestens " + number(free / 1024.0, 1) + " GB");
    if (memory >= 0.0f)
        parts.add("JamFoundry belegt bis " + (memory < 1024.0f ? juce::String(juce::roundToInt(memory)) + " MB" : number(memory / 1024.0, 1) + " GB"));
    return parts.joinIntoString(", ");
}
} // namespace

//==============================================================================
Summary summarise(const Input& input)
{
    Summary summary;
    const auto& capture = input.capture;
    const auto& blocks = capture.blocks;
    const auto rate = capture.sampleRate;
    juce::StringArray lines;
    lines.add("JamFoundry Problembericht");
    lines.add("Art: " + input.kind);
    if (input.note.trim().isNotEmpty())
        lines.add("Notiz: " + input.note.trim());
    lines.add({});

    std::vector<double> overrunTimes, lateTimes, markerTimes;
    Spent all, over;
    double longestMs = 0.0, longestBlockMs = 0.0;
    if (! blocks.empty() && rate > 0.0)
    {
        std::vector<double> loads;
        loads.reserve(blocks.size());
        juce::int64 samples = 0;
        double loadSum = 0.0;
        for (size_t index = 0; index < blocks.size(); ++index)
        {
            const auto& block = blocks[index];
            const auto budget = blockMs(block, rate);
            const auto took = block.totalNs / 1.0e6;
            const auto load = budget > 0.0 ? took / budget : 0.0;
            loads.push_back(load);
            loadSum += load;
            samples += block.samples;
            all.add(block);
            const auto position = positionOf(block, capture);
            if ((block.flags & FlightRecorder::overrun) != 0)
            {
                ++summary.overruns;
                over.add(block);
                overrunTimes.push_back(position);
                if (took > longestMs)
                {
                    longestMs = took;
                    longestBlockMs = budget;
                }
            }
            // A late callback right after an overrun is its consequence, not a finding of its own.
            if ((block.flags & FlightRecorder::late) != 0 && (index == 0 || (blocks[index - 1].flags & FlightRecorder::overrun) == 0))
            {
                ++summary.late;
                lateTimes.push_back(position);
            }
            summary.clipped += (block.flags & FlightRecorder::clipped) != 0 ? 1 : 0;
            summary.nonFinite += (block.flags & FlightRecorder::nonFinite) != 0 ? 1 : 0;
            if ((block.flags & FlightRecorder::marked) != 0)
            {
                ++summary.markers;
                markerTimes.push_back(position);
            }
        }
        summary.blocks = static_cast<int>(blocks.size());
        summary.seconds = static_cast<double>(samples) / rate;
        summary.averageLoad = loadSum / static_cast<double>(loads.size());
        std::sort(loads.begin(), loads.end());
        summary.highLoad = loads[std::min(loads.size() - 1, static_cast<size_t>(0.99 * static_cast<double>(loads.size())))];
        summary.peakLoad = loads.back();
        summary.busiest = (summary.overruns > 0 ? over : all).describe(input);
    }

    // Where to look.
    float slowest = 1.0e9f;
    for (const auto& sample : input.system)
        if (sample.cpuSpeed >= 0.0f)
            slowest = std::min(slowest, sample.cpuSpeed);
    if (blocks.empty())
        summary.verdict = text("Ohne Audiomessung: Der Bericht enthält Zustand und Protokoll.");
    else if (summary.nonFinite > 0)
        summary.verdict = text("Im Ausgang standen ungültige Werte (NaN/unendlich): ein Rechenfehler in einer Kette oder einem Plugin.");
    else if (summary.overruns > 0)
        summary.verdict = text("Überlast: ") + juce::String(summary.overruns) + text(" Blöcke wurden nicht rechtzeitig fertig – das sind hörbare Aussetzer. Am meisten Zeit brauchte dabei: ")
                        + summary.busiest + "."
                        + (slowest < 75.0f ? text(" Der Prozessor lief dabei gedrosselt (bis ") + juce::String(juce::roundToInt(slowest))
                                                 + text(" % des Nenntakts): Energiesparplan und Kühlung prüfen.") : juce::String());
    else if (summary.late > 0)
        summary.verdict = text("Die Berechnung blieb im Rahmen, aber ") + juce::String(summary.late)
                        + text(" Blöcke wurden vom Treiber oder System deutlich zu spät abgeholt: Treiber, Puffergröße, USB, andere Programme oder Energiesparen prüfen.");
    else if (summary.clipped > 0)
        summary.verdict = text("Keine Aussetzer, aber der Ausgang war in ") + juce::String(summary.clipped) + text(" Blöcken voll ausgesteuert (Übersteuerung).");
    else
        summary.verdict = text("Die Messdaten zeigen keine Aussetzer: Das Problem steckt dann im Signal selbst – in gehoert.flac und eingang.flac nachhören.");

    lines.add("KURZ");
    lines.add("- " + summary.verdict);
    if (! blocks.empty() && rate > 0.0)
    {
        lines.add("- Dauer " + clockTime(summary.seconds) + " min, " + juce::String(summary.blocks) + text(" Blöcke bei ")
                  + juce::String(juce::roundToInt(rate)) + " Hz, meist " + juce::String(blocks[blocks.size() / 2].samples) + " Samples ("
                  + number(blockMs(blocks[blocks.size() / 2], rate), 1) + " ms) je Block.");
        lines.add("- Auslastung der Blockzeit: im Mittel " + juce::String(juce::roundToInt(summary.averageLoad * 100.0)) + text(" %, 99 % der Blöcke unter ")
                  + juce::String(juce::roundToInt(summary.highLoad * 100.0)) + text(" %, höchste ") + juce::String(juce::roundToInt(summary.peakLoad * 100.0)) + " %.");
        if (summary.overruns > 0)
            lines.add(text("- Längster überzogener Block: ") + number(longestMs, 1) + " ms bei " + number(longestBlockMs, 1) + " ms Blockzeit.");
        if (const auto spent = all.describe(input); spent.isNotEmpty())
            lines.add(text("- Wohin die Rechenzeit insgesamt ging: ") + spent + ".");
        lines.add(text("- Zu spät abgeholt: ") + juce::String(summary.late) + text(" Blöcke. Übersteuert: ") + juce::String(summary.clipped)
                  + text(". Ungültige Werte: ") + juce::String(summary.nonFinite) + ".");
        if (capture.audioGaps)
            lines.add(text("- Achtung: Die Festplatte war beim Mitschneiden zu langsam – die Audiodateien haben Lücken und passen nicht mehr genau zu den Zeiten."));
    }
    if (const auto system = systemFindings(input); system.isNotEmpty())
        lines.add("- Rechner: " + system + ".");
    if (! input.processes.empty())
    {
        juce::StringArray named;
        for (const auto& process : input.processes)
            if (process.percentOfCore >= 1.0)
                named.add(juce::String::fromUTF8(process.name.c_str()) + " " + juce::String(juce::roundToInt(process.percentOfCore)) + " %");
        if (! named.isEmpty())
            lines.add("- Meiste Prozessorzeit (Anteil eines Kerns, letzte " + juce::String(juce::roundToInt(input.processSpanSeconds)) + " s): " + named.joinIntoString(", ") + ".");
    }

    if (! blocks.empty() && rate > 0.0)
    {
        lines.add({});
        lines.add("ZEITPUNKTE (Sekunden in gehoert.flac und eingang.flac)");
        lines.add("Aussetzer:  " + (overrunTimes.empty() ? juce::String("keine") : listTimes(overrunTimes)));
        lines.add(text("Zu spät:    ") + (lateTimes.empty() ? juce::String("keine") : listTimes(lateTimes)));
        lines.add("Marken:     " + (markerTimes.empty() ? juce::String("keine") : listTimes(markerTimes)));
        // The log names times of day: say which one the start of the audio was.
        const auto start = capture.referenceTime - juce::RelativeTime(static_cast<double>(capture.referenceNs - blocks.front().startNs) / 1.0e9);
        lines.add("Beginn der Audiodateien: " + start.formatted("%d.%m.%Y %H:%M:%S") + " (Uhrzeiten in protokoll.log)");
    }

    lines.add({});
    lines.add("DATEIEN");
    if (! blocks.empty())
    {
        lines.add(text("gehoert.flac   was zu hören war (Stereo)"));
        lines.add("eingang.flac   das trockene Signal am Eingang des Rigs (Mono)");
        lines.add(text("bloecke.csv    jeder Audioblock: Position, Rechenzeit, Anteil von Rig und Spuren, Auffälligkeiten"));
    }
    if (! input.system.empty())
        lines.add("system.csv     zweimal je Sekunde: Last je Kern, JamFoundry, Prozessortakt, Grafikkarte, Speicher");
    lines.add(text("zustand.txt    Programm, Audiogerät, Rig und Projekt"));
    lines.add("protokoll.log  das Programmprotokoll");
    lines.add({});
    lines.add(text("Der Bericht enthält die Audioaufnahme, Namen laufender Programme und Dateipfade dieses Rechners."));
    summary.text = lines.joinIntoString("\r\n") + "\r\n";
    return summary;
}

juce::String blocksCsv(const Input& input)
{
    const auto& capture = input.capture;
    const auto rate = capture.sampleRate;
    juce::MemoryOutputStream out;
    int tracks = 0;
    for (const auto& block : capture.blocks)
        tracks = std::max(tracks, static_cast<int>(block.trackCount));
    out << "t_s;sample;abstand_ms;blockzeit_ms;rechenzeit_ms;last_prozent;rig_ms;spuren_ms;pegel;aussetzer;zu_spaet;uebersteuert;ungueltig;wiedergabe;aufnahme;marke";
    for (int index = 0; index < tracks; ++index)
        out << ";ms " << trackName(input, index).replaceCharacter(';', ',');
    out << "\r\n";
    if (rate <= 0.0)
        return out.toString();
    for (size_t index = 0; index < capture.blocks.size(); ++index)
    {
        const auto& block = capture.blocks[index];
        const auto budget = blockMs(block, rate);
        const auto flag = [&block](FlightRecorder::Flag which) { return (block.flags & which) != 0 ? "1" : "0"; };
        out << number(positionOf(block, capture), 4) << ';' << juce::String(static_cast<juce::int64>(static_cast<std::uint32_t>(block.sample - capture.firstSample))) << ';'
            << (index > 0 ? number(static_cast<double>(block.startNs - capture.blocks[index - 1].startNs) / 1.0e6, 3) : juce::String()) << ';'
            << number(budget, 3) << ';' << number(block.totalNs / 1.0e6, 3) << ';' << number(budget > 0.0 ? 100.0 * block.totalNs / 1.0e6 / budget : 0.0, 1) << ';'
            << number(block.rigNs / 1.0e6, 3) << ';' << number(block.arrangementNs / 1.0e6, 3) << ';' << number(block.outPeak, 4) << ';'
            << flag(FlightRecorder::overrun) << ';' << flag(FlightRecorder::late) << ';' << flag(FlightRecorder::clipped) << ';' << flag(FlightRecorder::nonFinite) << ';'
            << flag(FlightRecorder::playing) << ';' << flag(FlightRecorder::recording) << ';' << flag(FlightRecorder::marked);
        for (int track = 0; track < tracks; ++track)
            out << ';' << (track < block.trackCount ? number(block.trackMicros[static_cast<size_t>(track)] / 1000.0, 3) : juce::String());
        out << "\r\n";
    }
    return out.toString();
}

juce::String systemCsv(const Input& input)
{
    juce::MemoryOutputStream out;
    size_t cores = 0;
    for (const auto& sample : input.system)
        cores = std::max(cores, sample.cores.size());
    out << "t_s;alle_kerne_prozent;staerkster_kern_prozent;jamfoundry_prozent_eines_kerns;takt_prozent;grafikkarte_prozent;frei_mb;jamfoundry_mb";
    for (size_t core = 0; core < cores; ++core)
        out << ";kern" << static_cast<int>(core);
    out << "\r\n";
    // The time line of the audio; without audio, seconds before the report was made.
    const auto zero = ! input.capture.blocks.empty() ? input.capture.blocks.front().startNs
                    : ! input.system.empty() ? input.system.back().timeNs : std::uint64_t(0);
    const auto value = [](float number_) { return number_ < 0.0f ? juce::String() : number(number_, 1); };
    for (const auto& sample : input.system)
    {
        out << number((static_cast<double>(sample.timeNs) - static_cast<double>(zero)) / 1.0e9, 2) << ';' << value(sample.cpuTotal) << ';' << value(sample.busiestCore) << ';'
            << value(sample.processCpu) << ';' << value(sample.cpuSpeed) << ';' << value(sample.gpu) << ';' << value(sample.memoryFreeMb) << ';' << value(sample.processMemoryMb);
        for (size_t core = 0; core < cores; ++core)
            out << ';' << (core < sample.cores.size() ? value(sample.cores[core]) : juce::String());
        out << "\r\n";
    }
    return out.toString();
}

//==============================================================================
namespace
{
/** What was heard as 16-bit stereo, the dry input as 24-bit mono. */
juce::Result encodeAudio(const FlightRecorder::Capture& capture, const juce::File& heard, const juce::File& dry)
{
    std::unique_ptr<juce::AudioFormatReader> reader;
    if (capture.audio.getNumSamples() == 0)
    {
        juce::WavAudioFormat wav;
        if (auto stream = capture.wav.createInputStream())
            reader.reset(wav.createReaderFor(stream.release(), true));
        if (reader == nullptr || reader->numChannels < 3)
            return juce::Result::fail("Der Mitschnitt kann nicht gelesen werden: " + capture.wav.getFullPathName());
    }
    const auto total = reader != nullptr ? static_cast<juce::int64>(reader->lengthInSamples) : static_cast<juce::int64>(capture.audio.getNumSamples());
    juce::FlacAudioFormat flac;
    const auto open = [&](const juce::File& file, int channels, int bits) -> std::unique_ptr<juce::AudioFormatWriter>
    {
        file.deleteFile();
        std::unique_ptr<juce::OutputStream> stream(file.createOutputStream());
        if (stream == nullptr)
            return {};
        return flac.createWriterFor(stream, juce::AudioFormatWriterOptions {}.withSampleRate(capture.sampleRate).withNumChannels(channels).withBitsPerSample(bits));
    };
    auto heardWriter = open(heard, 2, 16), dryWriter = open(dry, 1, 24);
    if (heardWriter == nullptr || dryWriter == nullptr)
        return juce::Result::fail("Die Audiodateien des Berichts lassen sich nicht schreiben.");
    constexpr int chunk = 1 << 16;
    juce::AudioBuffer<float> buffer(3, chunk);
    for (juce::int64 position = 0; position < total; position += chunk)
    {
        const auto count = static_cast<int>(std::min<juce::int64>(chunk, total - position));
        if (reader != nullptr)
        {
            if (! reader->read(buffer.getArrayOfWritePointers(), 3, position, count))
                return juce::Result::fail("Lesefehler im Mitschnitt.");
        }
        else
            for (int channel = 0; channel < 3; ++channel)
                buffer.copyFrom(channel, 0, capture.audio, channel, static_cast<int>(position), count);
        const float* stereo[] { buffer.getReadPointer(0), buffer.getReadPointer(1) };
        const float* mono[] { buffer.getReadPointer(2) };
        if (! heardWriter->writeFromFloatArrays(stereo, 2, count) || ! dryWriter->writeFromFloatArrays(mono, 1, count))
            return juce::Result::fail("Schreibfehler bei den Audiodateien des Berichts.");
    }
    return juce::Result::ok();
}

void addText(juce::ZipFile::Builder& builder, const juce::String& name, const juce::String& content)
{
    // With a byte order mark: Windows' editor and spreadsheets then read the umlauts right.
    juce::MemoryOutputStream bytes;
    bytes.write("\xef\xbb\xbf", 3);
    bytes << content;
    builder.addEntry(new juce::MemoryInputStream(bytes.getData(), bytes.getDataSize(), true), 9, name, juce::Time::getCurrentTime());
}
} // namespace

juce::Result write(const Input& input, const juce::File& zip)
{
    const auto folder = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("JamFoundryReport-" + juce::Uuid().toString());
    folder.createDirectory();
    const auto cleanUp = [&]
    {
        folder.deleteRecursively();
        if (input.capture.wav != juce::File())
            input.capture.wav.deleteFile();
    };
    juce::ZipFile::Builder builder;
    addText(builder, "LIESMICH.txt", summarise(input).text);
    if (! input.capture.blocks.empty())
    {
        const auto heard = folder.getChildFile("gehoert.flac"), dry = folder.getChildFile("eingang.flac");
        if (const auto encoded = encodeAudio(input.capture, heard, dry); encoded.failed())
        {
            cleanUp();
            return encoded;
        }
        builder.addFile(heard, 0, "gehoert.flac"); // FLAC is compressed already
        builder.addFile(dry, 0, "eingang.flac");
        addText(builder, "bloecke.csv", blocksCsv(input));
    }
    if (! input.system.empty())
        addText(builder, "system.csv", systemCsv(input));
    addText(builder, "zustand.txt", input.state);
    if (input.logFile.existsAsFile())
        builder.addFile(input.logFile, 9, "protokoll.log");

    zip.getParentDirectory().createDirectory();
    zip.deleteFile();
    auto written = false;
    {
        juce::FileOutputStream stream(zip);
        written = stream.openedOk() && builder.writeToStream(stream, nullptr);
    }
    cleanUp();
    if (! written)
    {
        zip.deleteFile();
        return juce::Result::fail("Der Bericht konnte nicht geschrieben werden: " + zip.getFullPathName());
    }
    return juce::Result::ok();
}

juce::File defaultTarget()
{
    const auto folder = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("JamFoundry").getChildFile("Problemberichte");
    return folder.getNonexistentChildFile("JamFoundry-Problem " + juce::Time::getCurrentTime().formatted("%Y-%m-%d %H-%M-%S"), ".zip", false);
}
} // namespace problemreport
