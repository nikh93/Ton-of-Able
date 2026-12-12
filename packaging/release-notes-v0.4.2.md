<p align="center"><img src="https://raw.githubusercontent.com/nikh93/JamFoundry/main/packaging/icon/logo-wide.png" width="480" alt="JamFoundry"></p>

A small update for the setup assistant. The cable measurement now works on interfaces that mute their output while nothing plays, you can pick the driver yourself, and universal drivers such as ASIO4ALL are handled properly.

## New in 0.4.2

- **Cable measurement on the iRig HD X.** Some interfaces switch their output off during digital silence and take a moment to wake up, so the short test sounds never reached the input and the assistant reported that nothing arrived. The measurement now keeps the output awake with noise far below hearing.
- **Choose the driver yourself.** The latency result has a new button, *Ändern*, that lists every driver and buffer size that ran without dropouts, with its latency. The assistant still suggests the fastest one.
- **ASIO4ALL and other universal drivers.** These play through whatever is switched on in their own panel. If that is not the interface you chose, the assistant now skips the driver instead of measuring the wrong device, says so, and opens the driver's panel with one click. The cable measurement shows the same button and an extra step.
- **Step bar.** Finished steps at the top of the assistant can be clicked to go back to them.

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
| Windows, installer | `JamFoundry-v0.4.2-setup.exe` |
| Windows, portable | `JamFoundry-v0.4.2-win64.zip` |
| Linux x86_64 | `JamFoundry-v0.4.2-x86_64.AppImage` or `JamFoundry-v0.4.2-linux-x86_64.tar.gz` |

The Windows installer is not code-signed. At the SmartScreen warning choose *More info*, then *Run anyway*. On Linux, Windows-only plugins need Wine (Staging). The interface is in German.

**Coming from Ton of Able:** JamFoundry starts with fresh settings, and projects saved with Ton of Able do not open in it. The installer updates an existing Ton of Able installation in its folder, so if you still need old projects, keep the portable ZIP of Ton of Able 0.3.0 around.
