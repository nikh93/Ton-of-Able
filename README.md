<p align="center"><img src="packaging/icon/logo-wide.png" width="640" alt="JamFoundry – Amp · Jam · Record"></p>

# JamFoundry

A guitar amp modeler and multitrack recorder for Windows 10/11 and Linux: play live through
[Neural Amp Modeler](https://www.neuralampmodeler.com/) captures, cabinet IRs,
effects and VST3 plugins, and record, edit and mix whole songs in an
arrangement view. The interface is in German.

## Screenshots

<p align="center">
  <img src="docs/screenshots/rig.png" width="900" alt="Live rig: the signal chain as one row of blocks, the amp card with the picture of the selected amp, and the drive pedal">
  <br><em>Live rig: the whole signal chain in one row, the selected amp with its picture, drive pedal</em>
</p>

<p align="center">
  <img src="docs/screenshots/arrangement.png" width="900" alt="Arrangement view with song parts, chords, drums, bass, two rhythm guitars and organ">
  <br><em>Arrangement: a generated rock song with song parts, chords, drums, bass, doubled guitars and organ</em>
</p>

<table>
  <tr>
    <td width="50%"><img src="docs/screenshots/jam-track.png" alt="Jam-Track dialog"><br><em>One dialog for a chord progression, drums or the whole band</em></td>
    <td width="50%"><img src="docs/screenshots/song-parts.png" alt="Song parts and chord editor"><br><em>Song parts and chords, with a library of progressions</em></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/screenshots/drum-machine.png" alt="Drum machine step sequencer"><br><em>Drum machine with sampled acoustic kits</em></td>
    <td width="50%"><img src="docs/screenshots/organ.png" alt="Hammond organ drawbar editor"><br><em>Tonewheel organ: drawbars for verse and chorus, Leslie, overdrive</em></td>
  </tr>
</table>

## Features

**Live rig**
- The whole signal chain as one row of blocks in processing order: LED = on/off, click = edit
- NAM amps and NAM pedals (`.nam`), cabinet IRs, 3-band amp EQ and 10-band graphic EQ
- Drive, Auto-Wah, a **wah pedal you play with the mouse** (vertical position = pedal, key W),
  **compressor** (pedal or studio position), Chorus, Delay, Reverb
- Live pitch shifting with the [Rubber Band Library](https://breakfastquay.com/rubberband/);
  for exactly one octave down an analog-style flip-flop octaver is available as a **latency-free** mode
- **Editable signal chain**: reorder every block by dragging, add any number of VST3 effects,
  instruments and MIDI tools, and route the audio or MIDI output of any block into any other
  (with levels) — e.g. guitar → audio-to-MIDI VST3 (TONIQ, MIDI Guitar, Transkr, MiGiC) → Vital,
  parallel effects, synth only. MIDI keyboards and virtual MIDI ports play along. Track effect
  chains in the arrangement use the same editor. A plugin manager imports single `.vst3` files,
  adds search folders, hides plugins and lists the ones that failed to load. Bundled: the **Ton Tuner** tuner plugin (VST3, also for other hosts), BYOD, Valhalla Supermassive, Dragonfly Hall/Room/Plate Reverb and Early Reflections, and the official **TONE3000** NAM plugin (A2 captures straight from the TONE3000 library)
- Presets with A/B, complete rigs
- Optional **picture of the selected amp**: the small picture beside AMP unfolds into the amp card
  and the controls rearrange around it. Pictures come from the amps' public TONE3000 pages, are
  fetched once at start and kept on the computer; an amp without a picture is remembered and only
  looked up again on request (Einstellungen → Amp-Bilder). A right-click sets an own picture
- ASIO first, WASAPI exclusive as fallback; meters, latency and CPU diagnostics
- **Problem reports**: capture up to three minutes of a sound problem (or save the last 30 seconds
  after the fact) as one ZIP to send by mail or messenger – what was heard, the dry input, the
  timing of every audio block per track, the machine's load, the program's state and the log, with
  a summary that names the likely cause. Nothing is uploaded

**Arrangement (multitrack)**
- Record several tracks at once from the processed rig or dry interface inputs,
  with count-in, metronome, punch-in and automatic latency compensation
- **Loop recording with takes**: every pass of the loop becomes a take; pick the best one
  per clip (or per part after a split, for comping) with a click or `[` / `]`
- **Play first, count later**: in an empty project without click the first recording sets
  tempo and bars; a loop lane above the ruler (drag, move, resize, double-click a song part),
  drag a clip's corner grip to repeat it, and step the loop through a song to practise parts
- Move, copy, trim, split, fade, multi-select, snap, undo/redo; Ctrl + mouse wheel zoom
- Time-stretch and transpose clips with Rubber Band
- Per-track effect chains as insert (editable later) or printed while recording
- **Send effects** on up to four return tracks, **track freezing** (and "freeze and flatten")
- **MIDI tracks with a piano roll**: draw, move, resize and quantise notes, edit velocities;
  played by a built-in synth (pad, keys, bass, lead), a sampled DI electric guitar or picked
  bass, a tonewheel organ with drawbar editor, overdrive and rotary speaker (the setBfree engine), or any VST3 instrument such as Vital; armed MIDI tracks play and record the MIDI keyboards
- **One "Jam-Track" dialog** for as much as wanted - only a rolled chord progression, chords
  and drums, or the whole band - with the details of each part one click away
- **Rolled songs with dynamics**: the chord generator builds a song in parts (intro, verse,
  pre-chorus, chorus, bridge, outro) with a curve from quiet to all out that every generated
  track follows - drums that build up, guitars and bass that hold back or lead into a louder part
- **Jam tracks from the chords**: atmospheric synth layers, or a rock band - a rhythm guitar
  played twice (palm mutes in the verse, open strumming in the chorus) through two amp
  models hard left and right, a picked bass that plays with the kick drum, drums that follow
  the parts of the song and, if wanted, a rock organ whose rotary speaker speeds up for the chorus
- Drum machine: step sequencer with pattern clips, played by bundled **sampled acoustic kits**
  (SM Drums in stereo with up to 16 velocity layers and round robins, AVL Black Pearl and
  Red Zeppelin), an electronic synth kit or any General MIDI VST3 drum instrument such as
  [JDrummer](https://github.com/jmantra/jdrummer)
- Import WAV/AIFF/FLAC/Ogg/MP3 and, via the bundled FFmpeg, AAC/Opus/ALAC and audio
  from video files; export the mix, the loop range or stems in common formats
- Freely assignable keyboard shortcuts with an overview (F1)

**Models and library**
- 45 bundled amp configurations, including twelve TONE3000 full-rig captures
  (Mesa Dual Rectifier, EVH 5150 Stealth, Vox AC30 1964, Fender Twin '67 SRV), plus cabinet IRs
- Multi-file and folder import (also by drag and drop); imported models are copied into a
  model folder (`Documents\JamFoundry\Modelle`) so they never go missing

## Install

Download `JamFoundry-<version>-setup.exe` from the
[releases](https://github.com/nikh93/JamFoundry/releases) and run it. It adds a start menu
entry, optionally a desktop icon, the `.tonproj` file association and the Supermassive
factory presets; it updates an existing installation in place. The portable ZIP from the same
release runs without installing.

The installer is not code-signed: at the SmartScreen warning choose *More info* → *Run anyway*.

**Updates:** *Settings → Updates* asks GitHub for a newer release when the page is opened, lists
the changes since the installed version and installs it with one click: the app downloads the
file for the way it was installed (installer, portable ZIP, AppImage or tar.gz), checks its
SHA-256 digest, quits normally and lets a small helper put the new version in place and start it
again. Settings, projects, the model folder, presets and plugins live outside the program folder
and stay as they are.

**Linux (x86_64):** download `JamFoundry-<version>-x86_64.AppImage` (or the `.tar.gz`), make it
executable and start it. Audio runs through ALSA or JACK (PipeWire works). BYOD, Dragonfly
Reverb and TONE3000 ship as Linux plugins; Valhalla Supermassive and other Windows VST3 plugins run through
the bundled [yabridge](https://github.com/robbert-vdh/yabridge) once Wine (Staging) is installed.
See [packaging/LIESMICH-Linux.txt](packaging/LIESMICH-Linux.txt).

## Quick start

On first start a setup assistant picks your audio interface, tries the available drivers and buffer sizes with a Fender Twin loaded, keeps the fastest setting that runs without dropouts, measures the real round-trip latency through a cable and checks the guitar level. When its closing animation ends, the amp's picture unfolds in the rig; the rig and the picture's open or folded state are saved right away and come back as they were on every later start. Run it again any time from the audio settings (**Einrichtungsassistent …**) or with `--setup`; `--setup-demo` walks through it with simulated devices.

| | |
| --- | --- |
| **RIG / ARRANGEMENT / BIBLIOTHEK** | main tabs; **Tab** switches between rig and arrangement |
| signal chain (rig) | click a block's LED to switch it on/off, the block to edit it |
| **F1** | all keyboard shortcuts, editable |
| **Space / F9** | play / record in the arrangement |
| **W** | wah pedal follows the mouse (up = toe, down = heel) |
| right-click a track header | freeze, sends, effects, export |
| signal chain: drag / **+** / right-click | reorder, add plugins, connect audio and MIDI |

## Documentation

- [Arrangement, recording, mixing, freeze, sends, compressor, wah, shortcuts](docs/Arrangement.md)
- [NAM pedals](docs/NAM-Pedals.md) · [Signal chain, VST3 and routing](docs/VST3-Rack.md) · [Complete rigs](docs/CompleteRigs.md) · [Drive voicing](docs/Drive-Voicing.md)
- [Real-time rules of the rig path](docs/architecture.md) · [UI design](docs/UI-Design.md) · [Tests](tests/README.md)
- [Problem reports (German)](docs/Problembericht.md)
- Bundled models and IRs: [resources/defaults/README.md](resources/defaults/README.md),
  [resources/DEFAULT_ASSETS.md](resources/DEFAULT_ASSETS.md)
- Development log (German): [PhasenDoku.txt](PhasenDoku.txt)

## Build

Requirements: Windows 10/11, CMake 3.24+, Visual Studio 2022 (Desktop development with C++).
JUCE, NeuralAmpModelerCore, Rubber Band and setBfree are git submodules.

```powershell
git submodule update --init --recursive
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

The app is written to `build/JamFoundry_artefacts/Release/JamFoundry.exe`. It uses the static
MSVC runtime, so no Visual C++ Redistributable is needed.

With Ninja and the MSVC build tools, `tools\win\build.cmd` and `tools\win\test.cmd` configure,
build and test in one step (RelWithDebInfo, logs in `build/`).

On Linux (Ubuntu 22.04 or newer):

```sh
sudo apt install ninja-build libasound2-dev libjack-jackd2-dev libfreetype-dev libfontconfig1-dev \
  libx11-dev libxcomposite-dev libxcursor-dev libxext-dev libxinerama-dev libxrandr-dev libxrender-dev libxi-dev libgl1-mesa-dev \
  libcurl4-openssl-dev
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

libcurl is only needed for its headers: the app opens it at run time, for the update check and
the amp pictures.

Amp pictures need no key for amps with a known TONE3000 page (all bundled ones that have a
picture there). Searching TONE3000 for other models goes through its API and needs an app key from
a TONE3000 account: configure with `-DJAMFOUNDRY_TONE3000_CLIENT_ID=<publishable key>` or set the
environment variable of the same name; the settings then offer the one-time sign-in.

Every push runs [.github/workflows/release-windows.yml](.github/workflows/release-windows.yml):
it builds with MSVC, runs the tests and packs the portable ZIP and the Inno Setup installer
([packaging/installer](packaging/installer)) as workflow artifacts. Publishing a GitHub release
for a tag such as `v0.2.0` attaches both to the release.
[.github/workflows/release-linux.yml](.github/workflows/release-linux.yml) does the same for Linux
(AppImage and tar.gz, with BYOD, Dragonfly, TONE3000, yabridge and Supermassive).
The in-app update reads the release notes (`packaging/release-notes-<tag>.md`): it shows the
section under a heading such as `## New in 0.5.0`, or the whole text when there is none, and it
finds the downloads by their names (`-setup.exe`, `-win64.zip`, `x86_64.AppImage`,
`linux-x86_64.tar.gz`), so keep those suffixes.

## Licences

JamFoundry links the Rubber Band Library and the sound core of the setBfree tonewheel organ
(both GPL-2.0-or-later), so builds are distributed under the GPL. Further components: JUCE, NeuralAmpModelerCore (MIT), FFmpeg (LGPL build), the TONE3000 plugin (MIT), BYOD
and Valhalla Supermassive (see `licenses` in the package). The NAM_models captures are GPL-3.0.
The TONE3000 models and IRs are bundled for personal use only; check each tone's licence before
publishing builds — see [resources/defaults/README.md](resources/defaults/README.md).
