#pragma once

#include <vector>

#include <juce_audio_formats/juce_audio_formats.h>

#include "FlightRecorder.h"
#include "SystemProbe.h"

/** A problem report: one ZIP to send by mail or messenger.

    It holds what was heard (FLAC), the dry input, how every audio block ran
    (CSV, on the time line of the audio), what the computer was doing (CSV),
    the state of the program, the log and a summary that names the likely cause. */
namespace problemreport
{
struct Input
{
    juce::String kind;                    // how it was made, for the summary
    juce::String note;                    // what the user heard
    FlightRecorder::Capture capture;      // may be empty: log and state only
    juce::StringArray trackNames;         // in the order of Block::trackMicros
    std::vector<SystemProbe::Sample> system;
    std::vector<SystemProbe::ProcessLoad> processes;
    double processSpanSeconds = 0.0;
    juce::String state;                   // program, device, rig, project as readable text
    juce::File logFile;
};

struct Summary
{
    int blocks = 0, overruns = 0, late = 0, clipped = 0, nonFinite = 0, markers = 0;
    double seconds = 0.0;
    double averageLoad = 0.0, highLoad = 0.0, peakLoad = 0.0; // of the block's time; highLoad: 99 % of the blocks are below
    juce::String busiest;                 // what took the most time in the overrun blocks (else in all)
    juce::String verdict;                 // one sentence: where to look
    juce::String text;                    // the whole summary
};

/** The findings of the measurements. */
[[nodiscard]] Summary summarise(const Input&);
/** One line per audio block; t_s is the position in the audio files. */
[[nodiscard]] juce::String blocksCsv(const Input&);
[[nodiscard]] juce::String systemCsv(const Input&);

/** Builds the ZIP (any thread; encoding three minutes of audio takes a few seconds).
    The capture's WAV, if any, is deleted afterwards. */
juce::Result write(const Input&, const juce::File& zip);

/** Documents/JamFoundry/Problemberichte/JamFoundry-Problem <date>.zip */
[[nodiscard]] juce::File defaultTarget();
} // namespace problemreport
