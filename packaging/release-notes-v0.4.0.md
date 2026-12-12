<p align="center"><img src="https://raw.githubusercontent.com/nikh93/JamFoundry/main/packaging/icon/logo-wide.png" width="480" alt="JamFoundry"></p>

Ton of Able has a new name: JamFoundry. Apart from that, this version is mostly about jam tracks and loops. The app can now put a whole band behind your chords, you can record a loop without setting a tempo first, a setup assistant takes care of the audio settings on first start, and from now on JamFoundry updates itself.

## New in 0.4.0

- **Jam-Track dialog.** One place to generate a backing track: only a chord progression, chords with drums, or the full band.
- **Rock band.** A rhythm guitar played twice through two amp models (left and right), a picked bass that plays with the kick drum, and an optional tonewheel organ. All three are also available as instruments on your own MIDI tracks.
- **Songs in parts.** Generated progressions come as intro, verse, chorus, bridge and outro. Drums, bass and guitars hold back in the quiet parts and open up in the loud ones.
- **Organ with more to play.** The generated organ part follows the dynamics of the song: rests in quiet bars, rhythmic stabs when it gets louder, and a glissando into the chorus.
- **Loops, reworked.** Play first, count later: in a new project with the click off, the first recording needs no count-in, and pressing record again closes the loop and derives tempo and bars from what you played. A loop lane above the ruler and a loop bar below the toolbar make it easy to set, move, halve or double the loop, and clips can be repeated with a grip in their corner.
- **Updates from within the app.** A new page in the settings shows what has changed since your version and installs the newest one with one click. Settings, projects, models, presets and plugins stay untouched. This works from 0.4.0 on; to get here from 0.3.0, download it once more by hand.
- **Setup assistant.** Tries the drivers and buffer sizes of your interface, keeps the fastest setting that runs without dropouts, measures the round-trip latency through a cable and checks the guitar level.
- **TONE3000 plugin.** The official NAM plugin with access to the TONE3000 library is now bundled.
- **Amp pictures.** The selected amp is shown as a picture that unfolds in the rig. Pictures come from TONE3000 and are kept locally.
- Fixes for switching audio drivers and for recording.

## What it does

| | |
| --- | --- |
| Live rig | NAM amps and pedals, cabinet IRs, EQ, drive, wah, compressor, chorus, delay, reverb and pitch shifting in a chain you can reorder and route freely |
| Plugins | VST3 effects and instruments anywhere in the chain; a tuner and a few free reverbs and delays are included |
| Recording | Several tracks at once, loop recording with takes, punch-in, latency compensation |
| Editing | Cut, fade, time-stretch and transpose clips; sends, track freezing, MIDI piano roll |
| Backing | Chord generator, jam tracks, drum machine with sampled acoustic kits |
| Export | Mix, loop range or stems |

## Download

| | |
| --- | --- |
| Windows, installer | `JamFoundry-v0.4.0-setup.exe` |
| Windows, portable | `JamFoundry-v0.4.0-win64.zip` |
| Linux x86_64 | `JamFoundry-v0.4.0-x86_64.AppImage` or `JamFoundry-v0.4.0-linux-x86_64.tar.gz` |

The Windows installer is not code-signed. At the SmartScreen warning choose *More info*, then *Run anyway*. On Linux, Windows-only plugins need Wine (Staging). The interface is in German.

**Coming from Ton of Able:** JamFoundry starts with fresh settings, and projects saved with Ton of Able do not open in it. The installer updates an existing Ton of Able installation in its folder, so if you still need old projects, keep the portable ZIP of Ton of Able 0.3.0 around.
