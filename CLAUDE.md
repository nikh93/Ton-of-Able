# JamFoundry

Gitarren-App für Windows und Linux: NAM-Amps, IRs, Effekte, VST3, Mehrspur-Arrangement mit
Drums, MIDI und Jam-Tracks. C++20, JUCE, CMake. Oberfläche und `PhasenDoku.txt` deutsch; Code,
Commits und README englisch. Hieß bis v0.3.0 „Ton of Able“: Was im Code noch so heißt
(`legacyAppName`, `TonOfAbleProject`, Installer), übernimmt alte Ordner und Projekte und bleibt.

## Bauen und prüfen (Windows)

- `tools\win\build.cmd [Ziele]` baut nach `build/` (Ninja + MSVC, RelWithDebInfo), Log
  `build\build.log`. `tools\win\test.cmd` baut und testet, Log `build\test.log`. Beide holen
  MSVC selbst (`D:\BuildTools`, sonst `JAMFOUNDRY_VCVARS`).
- Ziele: `JamFoundry`, `JamFoundryTests`, `TonTuner_VST3`, Hörproben als WAV `RockAudition`,
  `DriveAudition`.
- Programm: `build\JamFoundry_artefacts\RelWithDebInfo\JamFoundry.exe`, mit dem Projektordner
  als Arbeitsverzeichnis starten (sonst fehlt `resources/`).
- Sichtprüfung: `JamFoundry.exe --design-preview="<absoluter Ordner>"` schreibt PNGs aller
  Ansichten und beendet sich. Treiberwechsel: `--device-test` (`[DeviceTest]` im Log, Exit 1 bei
  Fehler).
- Beide Schalter schreiben die **echten Einstellungen** neu: `%APPDATA%\JamFoundry`, oder
  `%APPDATA%\Ton of Able`, solange nur dieser existiert. Ordner vorher sichern, danach
  zurückspielen und prüfen, dass kein neuer `JamFoundry`-Ordner daneben entstanden ist (sonst
  liest das Programm die alten Einstellungen nicht mehr).

## Wo was liegt

| Ordner | Inhalt |
|---|---|
| `src/audio` | `AudioEngine` (einziger Gerätecallback), `RigChain`/`ChainNodes`, NAM, IR; `effects/`, `plugins/` (VST3) |
| `src/daw` | Arrangement-Modell, -Engine, -Controller; `Harmony`, `Accompaniment` (Jam-Track, Band), `Drums`/`DrumStyles`, `Synth`, `GuitarSampler`, `Organ`, `TimeStretcher` |
| `src/ui` | `MainComponent`; `arrangement/`, `rig/`, `effects/`, `plugins/`, `components/` (`AmberTheme`, Widgets) |
| `src/library`, `presets`, `playback`, `config`, `diagnostics`, `tuner` | Bibliotheken, Presets und Kettenlayout, WAV, Einstellungen und Pfade, Log, Ton Tuner (VST3) |
| `tests/` | ein Programm `JamFoundryTests`; `*Tests.cpp` nach Thema, `*Checks.h` eingebunden |
| `resources/` | mitgelieferte Modelle, IRs, Drum- und Gitarren-Samples (110 MB) |
| `third_party/` | Submodule JUCE, NeuralAmpModelerCore, Rubber Band, setBfree – nicht ändern |

Doku, nur bei Bedarf: `docs/Arrangement.md` (Benutzerhandbuch, 54 KB), `docs/VST3-Rack.md`
(Signalkette, Routing), `docs/UI-Design.md` und `src/ui/components/README.md` (Gestaltung),
`docs/architecture.md` (Echtzeitregeln des Audiothreads).

## Sparsam lesen

- Suchen nur in `src/`, `tests/`, `docs/`, nie im Projektstamm (`third_party/`, `build/`,
  `resources/`).
- Große Dateien nie ganz lesen, sondern Symbol oder Überschrift suchen und nur den Abschnitt:
  `docs/Arrangement.md`, `src/ui/MainComponent.cpp`, `src/daw/Accompaniment.cpp`,
  `src/daw/ArrangementController.cpp`, `tests/ArrangementTests.cpp`.
- Neue Quelldateien in `CMakeLists.txt` eintragen (Dateilisten von Hand, `DAW_SOURCES` gilt für
  App und Tests).
- Ändert sich Verhalten: den betroffenen Abschnitt von `docs/Arrangement.md` nachziehen.
- `PhasenDoku.txt`: nach jeder Phase unten anhängen, `Phase N abgeschlossen – Titel` und
  höchstens acht kurze Punkte (was sich für den Nutzer ändert, Grenzen, was geprüft und was nicht
  geprüft wurde). Keine Konstanten, Messreihen oder Testlisten.
