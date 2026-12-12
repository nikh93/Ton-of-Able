#pragma once

#include <vector>

#include "AudioData.h"

namespace daw::looptempo
{
/** One way to count a loop: so many bars, which gives this tempo. */
struct Count
{
    int bars = 0;
    double bpm = 0.0;
    bool operator==(const Count&) const = default;
};

/** What a recording made without click and tempo holds. */
struct FreeLoop
{
    juce::int64 start = 0;      // source sample where the loop begins (the first note, not the press of the button)
    juce::int64 length = 0;     // loop length in samples; may reach past the end of the recording
    std::vector<Count> counts;  // how it can be counted, most plausible first (never empty)
    bool pulse = false;         // the length follows a pulse found in the playing (else: from the first note to the stop)
};

/** The tempo (quarter notes per minute) at which length samples are bars bars. */
[[nodiscard]] double tempoFor(juce::int64 length, double sampleRate, int bars, int beatsPerBar, int beatUnit);

/** How a loop of this length can be counted in the time signature: whole bars
    at 50 ... 200 BPM, most plausible first. A medium tempo and 1, 2, 4, 8 ... bars
    are preferred; pulseSeconds (a beat period heard in the playing, 0: none)
    favours the counts it fits. Never empty: without a count in range the nearest one. */
[[nodiscard]] std::vector<Count> counts(double seconds, int beatsPerBar, int beatUnit, double pulseSeconds = 0.0);

/** A free recording in source samples [from, to): the loop starts at the first
    note. Its length is the time to the stop when the playing ran into it (as on a
    looper pedal); when the player stopped first and pressed later, whole bars of
    the pulse found in the playing; without a pulse the time to the stop, or to the
    end of the sound after a long silence. */
[[nodiscard]] FreeLoop analyse(const AudioData&, juce::int64 from, juce::int64 to, int beatsPerBar, int beatUnit);

/** Recordings longer than this are takes, not loops: tempo and loop stay as they are. */
constexpr double longestLoopSeconds = 120.0;
} // namespace daw::looptempo
