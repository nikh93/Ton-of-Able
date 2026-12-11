# Kotlin-Modul „Akkord-Begleitung“ – Spezifikation

Ziel: Aus den Teilen von Ton-of-Able, die Akkorde in Begleitung (Pad, Sub-Bass, Shimmer, Drums) verwandeln, ein
Kotlin-Modul für eine Android-App ableiten. Die App soll Akkorde aus fertig aufgenommenen Spuren bestimmen und dazu eine
Begleitung erzeugen.

Quelle ist der Stand `c059fb3` (v0.3.0). Alle Zeilenangaben und Konstanten stammen aus dem gelesenen C++-Code.
**Dies ist eine Analyse, es existiert noch kein Kotlin-Code.**

---

## 1. Umfang und Abgrenzung

| Teil | Quelle | Im Modul? |
|---|---|---|
| Akkord-Datenmodell, Leadsheet-Akkordliste | `Arrangement.h/.cpp` (`ChordSymbol`, `setChord`, `chordAt`, `tidyChordName`, `isChordName`) | Ja |
| Tonarten, Stufen, Progressions-Bibliothek, Auto-Modus | `Harmony.h/.cpp` | Ja |
| Akkordname → Töne, Stimmführung, Pad/Bass/Shimmer | `Accompaniment.h/.cpp` | Ja |
| Drum-Muster, Grooves, Sektionen, Auto-Modus | `DrumStyles.h/.cpp`, `Drums.h/.cpp` (Muster und Event-Erzeugung) | Ja |
| Synth (8 Presets) | `Synth.h/.cpp` | Ja, als DSP-Kern |
| Drum-Synth (808/909-artig) | `Drums.cpp` (`DrumSynth`) | Ja, als DSP-Kern |
| **Akkorderkennung aus Audio** | **gibt es nicht** (`PitchDetector` ist monophones YIN) | **Neu zu bauen** |
| Spuren, Clips, Mixer, Freeze, Projektdatei | `Arrangement`, `ArrangementEngine`, `ArrangementController` | Nein (nur Ideen) |
| UI (`ChordTrackBar`, `ChordProgressionEditor`, `DrumArrangementEditor`, `AccompanimentPanel`, `PianoRollComponent`) | `src/ui/arrangement/` | Nein (Compose neu) |
| VST3, MIDI-Geräte, NAM, Rubber Band | `src/audio/` | Nein |

Der Kern (Abschnitte 3 bis 6) ist reine Logik ohne JUCE-Bezug außer `String`, `Random` und `ValueTree`.

## 2. Vorgeschlagene Modulstruktur

Kotlin Multiplatform, damit Logik und Tests auf JVM laufen und die Web-/Desktop-Variante später möglich bleibt.

```
accompaniment/
  core/            (commonMain, reine Logik)
    model/         ChordSymbol, ChordSection, DrumSection, AccompanimentStyle, MidiNote, DrumPattern
    harmony/       Key, Mode, Degree, Progression, HarmonyLibrary, AutoHarmony
    chords/        ChordParser, ChordTones, ChordNaming
    generate/      PadGenerator, BassGenerator, ShimmerGenerator, Voicing
    drums/         DrumLanes, GrooveLibrary, DrumArranger, DrumEvents
    time/          TimeGrid, EventScheduler
  synth/           (DSP; commonMain oder androidMain+NDK, siehe Abschnitt 8)
    PolySynth, SynthPresets, DrumSynth
  detect/          (neu) AudioToChords
  android/         AudioTrack/Oboe-Ausgabe, optional android.media.midi
```

Regel aus dem Original, die erhalten bleiben soll: **Die Erzeugung ist deterministisch** (`humanise` nutzt einen Hash
statt Zufall). Nur die Auto-Modi (Tonart, Groove-Wahl) nutzen `Random`.

## 3. Datenmodell (Kotlin-Vorschlag)

```kotlin
/** Zeit in Takten ab Songstart (0.5 = zweite Takthälfte). Folgt so Tempo und Taktart. */
data class ChordSymbol(val bar: Double, val length: Double, val name: String) {
    val end get() = bar + length
}

data class ChordSection(val name: String, val firstBar: Int, val bars: Int, val text: String, val key: String = "")

data class DrumSection(
    val name: String, val firstBar: Int, val bars: Int,
    val grooveId: String?,            // Original: Mustername (String); besser stabile ID
    val fillId: String?,
    val fillEvery: Int = 0,           // 0 = nur letzter Takt, <0 = nie
    val crash: Boolean = true,
)

data class AccompanimentStyle(
    val layer: Layer = Layer.Pad,     // Pad, Bass, Shimmer
    val range: Int = 1,               // 0 tief, 1 mittel, 2 hoch
    val colour: Int = 1,              // 0 wie notiert, 1 dezent (add9), 2 reich (7, 9, 11, 13)
    val rhythm: Int = 1,              // Shimmer: 0 Viertel, 1 Achtel, 2 Sechzehntel
)

/** Zeiten in Viertelnoten ab Clip-Start (nicht Samples): folgen dem Tempo. */
data class MidiNote(val start: Double, val length: Double, val pitch: Int, val velocity: Int)

class DrumPattern(
    val id: String, val name: String,
    val steps: Int = 16,              // Sechzehntel, max. 64
    val swing: Float = 0f,            // 0..0.6
    val velocity: Array<IntArray>,    // [12 Lanes][maxSteps], 0 = aus
)
```

Invarianten von `setChord` (müssen erhalten bleiben): Liste sortiert nach `bar`, keine Überlappung, Mindestlänge
0.25 Takt; überdeckte Akkorde werden ersetzt, angeschnittene gekürzt und hinten wieder angefügt; leerer Name löscht nur.

Zeitbasis (`TimeGrid`):
- `samplesPerBeat = sr * 60 / bpm * 4 / beatUnit`, `samplesPerBar = samplesPerBeat * beatsPerBar`
- `samplesPerQuarter = sr * 60 / bpm` (MIDI-Noten, unabhängig von der Taktart)
- `quartersPerBar = samplesPerBar / samplesPerQuarter`
- Drum-Schritte: `stepsPerBar = beatsPerBar * 16 / beatUnit` (4/4 = 16, 3/4 und 6/8 = 12), `samplesPerStep = samplesPerQuarter / 4`

## 4. Harmonie (`Harmony.cpp`)

### 4.1 Tonart
`Key(tonic: Int /*0 = C*/, mode)`, 9 Modi mit Skalen in Halbtönen:

| Modus | Skala |
|---|---|
| Ionisch | 0 2 4 5 7 9 11 |
| Dorisch | 0 2 3 5 7 9 10 |
| Phrygisch | 0 1 3 5 7 8 10 |
| Lydisch | 0 2 4 6 7 9 11 |
| Mixolydisch | 0 2 4 5 7 9 10 |
| Äolisch | 0 2 3 5 7 8 10 |
| Lokrisch | 0 1 3 5 6 8 10 |
| Harmonisch Moll | 0 2 3 5 7 8 11 |
| Melodisch Moll (aufwärts) | 0 2 3 5 7 9 11 |

Notennamen: Kreuz oder b nach dem Parent-Dur (`tonic - parentOffset`). `parentOffset`: Ionisch 0, Dorisch 2, Phrygisch 4,
Lydisch 5, Mixolydisch 7, Lokrisch 11, Äolisch/Harm./Mel. Moll 9. Flats, wenn der Parent-Ton in {1, 3, 5, 6, 8, 10} liegt.
Tabellen: Kreuze `C C# D D# E F F# G G# A A# H`, Bs `C Db D Eb E F Gb G Ab A Bb H`. **B natural heißt „H“.**

### 4.2 Stufen auflösen (`resolve`)
Eingabe: Token wie `bVI`, `ii7`, `viiø7`, `i(maj7)`, `bIII+`, `V7`, `IV(m)`.

1. Optional `b` oder `#` (Alteration relativ zur **Dur**-Skala `0 2 4 5 7 9 11`).
2. Römische Zahl aus `I V i v`: Großbuchstabe = Dur, klein = Moll. Dann optional `°` (vermindert), `ø` (halbvermindert) oder `+`.
3. Rest: `""` (Dreiklang der Skala), `"7"` (Septakkord der Skala), sonst literal (`sus4`, `9`, `(maj7)`; Klammern fallen weg).
4. Grundton = `tonic + dur[degree-1] + alteration`.
5. Ist der Grundton eine Skalenstufe, kommen Terz, Quinte und Septime **aus der Skala**. Sonst gilt die Schreibweise
   (Groß = Terz 4, klein = Terz 3, Quinte 7, Septime 10).
6. Schreibweise überstimmt die Skala (geliehene Akkorde wie `V` in Moll oder `iv` in Dur), wenn die Terz abweicht oder
   `°`/`ø`/`+` geschrieben steht.
7. Suffix: Dreiklang → `""`, `m`, `dim`, `aug`; Septakkorde → `maj7`, `7`, `m7`, `m(maj7)`, `m7b5`, `dim7`, `7#5`, `maj7#5`.

Testwerte, die der Port erfüllen muss (aus `HarmonyTests`):

| Eingabe (Stufen, Tonika, Modus) | Erwartung |
|---|---|
| `i \| bVI \| bIII \| bVII`, A, Äolisch | `Am \| F \| C \| G` |
| `ii7 V7 \| Imaj7`, C, Ionisch | `Dm7 G7 \| Cmaj7` |
| `vii`, C, Ionisch | `Hdim` |
| `vii7`, C, Ionisch | `Hm7b5` |
| `i \| bII`, E, Phrygisch | `Em \| F` |
| `i7 \| IV7`, D, Dorisch | `Dm7 \| G7` |
| `I \| II`, F, Lydisch | `F \| G` |
| `I \| bVII \| IV`, G, Mixolydisch | `G \| F \| C` |
| `i° \| bII`, H, Lokrisch | `Hdim \| C` |
| `V7 \| i \| ii(m7b5) \| bVII`, A, Harm. Moll | `E7 \| Am \| Hm7b5 \| G` |
| `i(maj7) \| bIII+ \| IV7`, A, Mel. Moll | `Am(maj7) \| Caug \| D7` |
| `I(7) \| IV(7) \| IV IV(m)`, C, Ionisch | `C7 \| F7 \| F Fm` |
| `I \| IV \| V`, Es (3), Ionisch | `Eb \| Ab \| Bb` |
| `I \| IV \| V`, Ges (6), Ionisch | `Gb \| H \| Db` |
| `bVII7 \| vii7`, A, Äolisch | `G7 \| G#m7` (**vii ist relativ zu Dur**) |

### 4.3 Taktschreibweise (`splitBars`, `parseBars`, `apply`)
`|` oder Zeilenumbruch trennt Takte, Leerzeichen trennen Akkorde im Takt. 1 Akkord = ganzer Takt, 2 Akkorde = zwei halbe Takte.
`%` wiederholt den vorigen Takt, `-` ist Pause. `apply(section)` löscht die Takte der Sektion und wiederholt die Folge
darüber (`barIndex % bars.size`). Ein Takt mit mehr als 2 Akkorden schreibt nur die ersten beiden.

### 4.4 Bibliothek
108 Einträge (Zeilen mit `body(`/`cadence(`), nach Modus gruppiert (Kind: `body`, `cadence`, `halfCadence`, `deceptive`; 2 bis 16 Takte). Test
verlangt je Modus mindestens 8 Einträge, Längen 2, 4 und 8 vorhanden, insgesamt über 80, und dass **jede** Progression in
**jeder** Tonart gültige Akkordnamen ergibt. Die Texte stehen komplett in `Harmony.cpp` Zeilen 257 bis 384; sie lassen
sich als JSON-Asset ablegen (Name, Kind, Stufentext). Namen sind deutsch; IDs vergeben.

### 4.5 Auto-Modus (`autoFill(firstBar, bars, random, tonic?, mode?)`)
- Modus gewichtet (Summe 100): Ionisch 30, Äolisch 26, Dorisch 10, Mixolydisch 9, Harm. Moll 9, Lydisch 6, Phrygisch 5, Mel. Moll 4, Lokrisch 1.
- Tonika gewichtet (Summe 23, Index C=0): `3 1 3 1 3 2 1 3 1 3 1 1`.
- `bodies` = die ersten 2 Takte jedes geraden `body`-Eintrags; `finals` = Kadenzen; `halves` = Halbschlüsse; `deceptives` = Trugschlüsse (fehlen sie, ersatzweise `finals`).
- Pro Phrase (4 Takte): Eröffnung = `bodyA` (Rolle 0, 1 und 3) oder `bodyB` (Rolle 2), dann Schlussformel: letzte Phrase → `finals`; Rolle 1 → zufällig `deceptives` oder `finals`; sonst `halves`. Phrasennamen `A, A', B, A''`, ab 5. Phrase mit Zähler.
- Rest (`bars % 4`): 1 Takt = Tonika (`I`, `i°` bei Lokrisch, sonst `i`), 2 Takte = `finals`, 3 = Tonika + `finals`; Name „Schluss“. Letzter Akkord ist immer die Tonika (Test prüft das).

## 5. Akkord → Noten (`Accompaniment.cpp`)

### 5.1 Parser (`parse`)
Gültig laut Regex (`isChordName`):
`^[A-H](#|b)?(m|min|maj|M|dim|aug|sus|add|°|ø|\+|-|[0-9]|#|b|\(|\)|,)*(/[A-H](#|b)?)?$`, außerdem `N.C.` (liefert `null`, also Pause).
H und B sind beide B natural; `Bb` ist B-flat.

Token-Reihenfolge (die Reihenfolge ist wichtig, sie löst Mehrdeutigkeiten):
`maj`/`Maj`/`^`/`Δ` → Dur-7, `M` (nicht `Mi`) → Dur-7, `min`/`m`/`-` → Terz 3, `dim`/`°` → Terz 3, Quinte 6, `ø` → Terz 3,
Quinte 6, Septime 10, `aug`/`+` → Quinte 8, `sus2` → Terz 2, `sus4`/`sus` → Terz 5, `add2/9` → 14, `add4/11` → 17, `add6/13` → 21,
`b5` → 6, `#5` → 8, `b9` → Sept + 13, `#9` → Sept + 15, `#11` → Sept + 18, `b13` → Sept + 20, Zahlen: `5` = Powerchord (keine Terz),
`6` → 9, `7` → Septime, `9` → Sept + 14 (bei 6/9 nur 14), `11` → Sept + 14 + 17, `13` → Sept + 14 + 21. Unbekannte Zeichen werden übersprungen.
Septime: `maj` → 11, `dim` → 9, sonst 10. Ergebnis: `ChordTones(root, bass, intervals sortiert inkl. 0)`.

Testwerte (Pitch-Class-Mengen):
`C`={0,4,7}, `Am7`={9,0,4,7}, `Cmaj7`={0,4,7,11}, `G7`={7,11,2,5}, `F#m7b5`={6,9,0,4}, `Dsus4`={2,7,9},
`Bbmaj9`={10,2,5,9,0}, `H7`={11,3,6,9}, `Cdim7`={0,3,6,9}, `Eadd9`={4,8,11,6}; `G/H`.bass = 11, `Am/G`.bass = 7;
`N.C.` und `X7` → `null`.

### 5.2 Farbe (`coloured`)
Stufe ≥ 1: add9 (14), außer bei verminderten Akkorden oder wenn schon eine Erweiterung (>12) da ist. Stufe ≥ 2:
Dur ohne Septime → `maj7` (11); Moll ohne Septime → 10; Moll zusätzlich 11 (17); Dominante (Dur + 10, kein 20/21) → 13 (21).
Tests: `C` Stufe 1 → {0,4,7,14}; `Am` Stufe 2 → {0,3,7,10,14,17}.

### 5.3 Erzeugung (`generate(chords, style, quartersPerBar, fromBar)`)
Zeit in Viertelnoten ab `fromBar`. Zusammenhängende Läufe ohne Lücke; bei Lücke oder Pause wird alles freigegeben.
`overlap = 0.25` Viertel: ein Padton klingt so weit in den nächsten Akkord.

**Pad**
- Lage `padRange(range)`: 0 → 43..67 (Mitte 55), 1 → 50..74 (Mitte 62), 2 → 57..81 (Mitte 69).
- Klassen (`padClasses`): max. 5 Stimmen; bei mehr wird erst die Quinte (7) entfernt, dann von oben gekürzt.
- Stimmführung (`voice`): für jede Pitch Class alle Oktavlagen im Bereich; Brute-Force über alle Kombinationen. Drei Stufen `strictness 2, 1, 0`, die erste mit Ergebnis gewinnt:
  - immer: keine zwei gleichen Töne;
  - ab 1: keine Halbtonreibung (Abstand 1), Spannweite ≤ 21;
  - ab 2: unterster Abstand ≥ 5 (wenn tiefster Ton < 55) bzw. ≥ 3.
  - Kosten: `0.3·|Spannweite − 14| + (Basston ≠ Grundton ? 1.5 : 0)`. Ohne Vorgänger `+ |Mittel − Mitte|`; mit Vorgänger die Summe der Abstände zum nächsten Vorgängerton in **beide** Richtungen, plus `0.15·|Mittel − Mitte|`.
- Gemeinsame Töne klingen weiter (keine neue Note), die anderen enden bei `start + 0.25`.
- Velocity `74 + humanise(start, pitch, 5)`.

**Bass**: `low = range==0 ? 26 : range==2 ? 36 : 31`; `pitch = low + ((bass − low) mod 12)`; eine Oktave tiefer, wenn das näher am Vorgänger liegt
(und `pitch − 12 ≥ low − 3`). Gleiche Tonhöhe über zusammenhängende Akkorde wird verlängert. Velocity `92 + humanise(…, 4)`.

**Shimmer**: pro Pitch Class der erste Ton ab `67 + range·5`; sortiert, höchstens 4 Töne. Reihenfolge auf und ab ohne Wiederholung der Enden
(`0 1 2 3 2 1`). Schritt: `rhythm` 0 → 1.0, 1 → 0.5, 2 → 0.25 Viertel. Notenlänge `min(2.5·Schritt, end + Schritt − time)`.
Velocity: erste Note `66`, sonst `50`, jeweils `+ humanise(…, 6)`.

**`humanise(start, pitch, spread)`**: `hash = round(start·97)·31 + pitch·17`; Ergebnis `((hash mod (2·spread+1)) + (2·spread+1)) mod (2·spread+1) − spread`.

**`separate`**: sortiert nach (start, pitch); gleiche Tonhöhe darf nicht in die nächste Note derselben Tonhöhe hineinklingen (Länge ≥ 0.05).

Tests, die der Port erfüllen muss: Pad Am F C G (colour 0): in jedem Takt entsprechen die klingenden Pitch Classes dem Akkord, ≥ 3 Stimmen,
alle Töne in 50..74; mindestens 2 gehaltene Töne über den Taktstrich Am → F; jede neue Note ≤ 5 Halbtöne von einem klingenden Ton entfernt.
Bass: `{C halber Takt, G/H halber Takt}` ergibt 2 Noten (Pitch Class 0 und 11, zweite bei Viertel 2.0). Shimmer `Am` in 4/4, Achtel → 8 Noten.

### 5.4 Verknüpfte Spuren (`regenerate`, `update`, `signature`)
Nur nötig, wenn Nutzer Noten manuell bearbeiten dürfen. Idee: Signatur (Hash über Clips, Noten, Gain) zum Zeitpunkt der Erzeugung speichern;
weicht sie später ab, gilt die Spur als von Hand bearbeitet (`linked = false`) und wird nicht mehr überschrieben.
Clips pro zusammenhängendem Akkordlauf, IDs bleiben beim Neuerzeugen erhalten.

## 6. Drums

### 6.1 Lanes (GM-Noten)
`Kick 36, Snare 38, Rimshot 37, Clap 39, HiHat zu 42, HiHat Pedal 44, HiHat offen 46, Tom tief 45, Tom mittel 47, Tom hoch 50, Crash 49, Ride 51`.

### 6.2 Muster als Text
Pro Lane ein String, ein Zeichen pro Sechzehntel: `X` = 118, `x` = 92, `o` = 48, `-` = aus. Die Länge des längsten Strings ist `steps`.
Die 14 Genres: Rock, Pop, Funk, Disco/House, Hip-Hop, Metal, Blues/Shuffle, Jazz, Reggae, Latin, Punk, Country, Ballade, „3/4 & 6/8“
(61 Einträge, davon 16 Fills und 45 Grooves; `DrumStyles.cpp` Zeilen 63 bis 141, plus je ein Swing-Wert und `fill`-Flag). Tempobereiche (`tempoRange`, bpm):

| Genre | Von | Bis |
|---|---|---|
| Rock | 100 | 140 |
| Pop | 90 | 125 |
| Funk | 92 | 112 |
| Disco/House | 115 | 128 |
| Hip-Hop | 80 | 96 |
| Metal | 120 | 170 |
| Blues/Shuffle | 75 | 120 |
| Jazz | 110 | 180 |
| Reggae | 68 | 84 |
| Latin | 120 | 140 |
| Punk | 160 | 200 |
| Country | 100 | 140 |
| Ballade | 60 | 80 |
| 3/4 & 6/8 | 66 | 96 |

`find(genre, stepsPerBar, fills)` filtert nach Genre, Fill-Flag und Schrittzahl. Tests: je Genre ≥ 2 Grooves und ≥ 1 Fill für die passende
Schrittzahl (12 für „3/4“, sonst 16); alle Muster haben 12 oder 16 Schritte, sind nicht leer und haben eindeutige Namen.

### 6.3 Ereignisse (`collectPatternEvents`)
- Schrittzeit `step · samplesPerStep`; **Swing** verschiebt jeden zweiten Schritt (ungerader Index) um `swing · samplesPerStep`.
- Note-On bei `velocity > 0`; Note-Off nach `gateSteps = 16` Schritten (ein Takt), damit Becken ausklingen.
- Muster wiederholen zyklisch; `patternOffset` erlaubt, mitten im Muster zu starten.
- Sortierung (`sortEvents`): Note-Off vor gleichzeitigem Note-On.

### 6.4 Sektionen anwenden (`grooves::apply`)
1. Bereich löschen, angeschnittene Clips werden geteilt.
2. Je Takt ein Muster: der Groove; der Fill im letzten Takt (`fillEvery == 0`) bzw. jeden N-ten Takt (`(bar+1) % N == 0`), nur bei Sektionen > 1 Takt; Takt 0 mit `crash` bekommt `withCrash(groove)` (Crash auf Schritt 0 = 115, offene Hi-Hat und Ride dort 0, Name `<Name> + Crash`).
3. Aufeinanderfolgende gleiche Muster werden zu einem Clip zusammengefasst.

Test: Sektion `{Strophe, ab 2, 8 Takte, Rock, Rock-Fill, alle 4, Crash}` ergibt Clips: Crash-Takt (1), Groove (2), Fill (1), Groove (3), Fill (1); Ende bei Takt 10.

### 6.5 Auto-Modus
**Einfach** (`autoFill(firstBar, bars, steps, random, genre?)`):
- Nur Genres, die für `steps` Grooves *und* Fills haben. Genre zufällig oder gewünscht; `bpm` zufällig im `tempoRange`.
- Strophen-Groove und Refrain-Groove verschieden (bis 8 Versuche), je ein Fill.
- Schlusstakt (`ending`: Kick + Crash auf Schritt 0, 120/120) ab 5 Takten; Rest `body`.
- Phrasenlänge 8 bei `body ≥ 16`, sonst 4. Rollen: Strophe, Strophe, Refrain, Refrain (Index mod 4). Nur der Refrain mit ≥ 8 Takten bekommt einen Fill alle 4 Takte; Crash bei jedem neuen Teil (nicht der allererste, sofern kein Refrain).

**Akkordgesteuert** (`autoFill(parts, steps, random, genre?)`):
- Teile sortiert, leere Teile weg. Grundstil und Grooves wie oben für den gesamten Bereich.
- `partKind(part)`: Name ohne endende Ziffern, `'`, `’`, `′` und Leerzeichen, klein geschrieben. Ist er leer oder „teil“, gilt `"#" + Progressionstext ohne Leerzeichen`.
- Reihenfolge der Arten: 1. Art → Strophen-Groove, 2. Art → Refrain-Groove, weitere → anderer Groove + Fill des Genres. „schluss/ende/outro/coda“ behalten den Strophen-Groove.
- Lücken zwischen Teilen: Sektion „Zwischenspiel“ mit Strophen-Groove. Sich überlappende Teile: der frühere gewinnt.
- Fill alle 4 Takte nur bei der 2. Art und ≥ 8 Takten. Crash ab der zweiten Sektion.
- Schlusstakt: ab 5 Takten wird der letzte Takt der letzten Sektion eine eigene Sektion „Schluss“.

Tests: `A, A', B, A''` (8 Takte je) → 5 Sektionen, `A'` und `A''` haben denselben Groove wie `A`, `B` einen anderen; `A''` hat 7 Takte, „Schluss“ beginnt bei Takt 31;
Crash an `A` aus, an `B` an. Generische Namen („Teil 1/2/3“) entscheiden über die Progression; Lücke → „Zwischenspiel“.

## 7. Synthesizer (Details für den Port)

Beide Instrumente erhalten Events `(offset, note, velocity)`; `velocity == 0` ist Note-Off; Note `255` = alles aus.

### 7.1 `Synth` (polyphon, 16 Stimmen)
Pro Stimme: 2 PolyBLEP-Sägezähne (zweiter um `detune` Halbtöne höher, Phase 0.37), 1 Sinus-Sub eine Oktave tiefer, State-Variable-Tiefpass
(Cutoff `cutoff · 2^(drift + envAmt · level · (0.5 + 0.5·velocity))`, max. `0.45·sr`; `q = 1 − reso·0.9`), Amp-Hüllkurve
(1 Attack linear `dt/attack`; 2 Decay/Sustain exponentiell zu `sustain` mit `dt·4/decay`; 3 Release `level −= level·dt·5/release + dt·0.0005`, Ende bei < 0.0001).
Ausgang pro Stimme: `low · level · (0.35 + 0.65·velocity)`. Mix: `tanh(sum · gain · 1.6) · 0.7`.
Voice-Stealing: gleiche Note neu triggern, sonst freie Stimme, sonst die älteste. Optionaler Chorus (zwei Taps um 14 ms ± 4 ms, gegenläufig,
LFO 0.23 Hz, Delay-Line 50 ms, Wet = `chorus · 0.6`, Dry `1 − 0.3·chorus`). Filter-Drift: Sinus mit 0.09 Zyklen pro Sekunde, Tiefe `drift` Oktaven.

| Preset | attack | decay | sustain | release | cutoff | env | reso | detune | sub | gain | chorus | drift |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| pad | 0.6 | 1.5 | 0.8 | 1.8 | 900 | 1.5 | 0.15 | 0.12 | 0.2 | 0.20 | 0 | 0 |
| keys | 0.005 | 0.9 | 0.35 | 0.35 | 1400 | 2.5 | 0.1 | 0.04 | 0.1 | 0.24 | 0 | 0 |
| bass | 0.004 | 0.35 | 0.6 | 0.12 | 300 | 2.8 | 0.3 | 0.03 | 0.7 | 0.32 | 0 | 0 |
| lead | 0.01 | 0.3 | 0.75 | 0.25 | 2200 | 1.8 | 0.35 | 0.07 | 0.0 | 0.22 | 0 | 0 |
| atmo | 1.2 | 2.5 | 0.85 | 3.5 | 1000 | 0.8 | 0.2 | 0.16 | 0.12 | 0.17 | 0.9 | 0.6 |
| swell | 3.0 | 3.0 | 0.9 | 4.5 | 850 | 1.2 | 0.25 | 0.18 | 0.1 | 0.17 | 1.0 | 0.7 |
| sub | 0.08 | 1.0 | 0.9 | 0.9 | 180 | 0.6 | 0.05 | 0.02 | 0.9 | 0.30 | 0 | 0 |
| glass | 0.004 | 1.4 | 0.1 | 1.8 | 2600 | 1.0 | 0.15 | 0.06 | 0.0 | 0.14 | 1.0 | 0.3 |

Zuordnung der Begleitspuren: Pad → `atmo` (oder `swell`), Bass → `sub`, Shimmer → `glass`. Mixer-Vorgaben: Pad −3 dB, Bass −4 dB,
Shimmer −9 dB; Send an den gemeinsamen Hall „Atmo-Hall“: Pad 0.55, Bass 0.1, Shimmer 0.8.
Test: `atmo` mit zwei Noten (57 und 64) klingt, und linker und rechter Kanal unterscheiden sich (Differenz > 5 % des Pegels).

### 7.2 `DrumSynth` (32 Stimmen, kein Sample)
Gain pro Stimme: `(velocity/127)^1.5`. Zufallszahl: xorshift32. Pan je Lane: `0, 0, 0.1, 0, 0.25, 0.25, 0.25, −0.35, 0, 0.35, −0.4, 0.4`.
Hi-Hat zu oder Pedal schneidet offene Hi-Hats ab (6 ms Fade). Länge je Lane bestimmt, wann die Stimme endet.

| Lane | Klang (t in Sekunden seit Anschlag) | Länge |
|---|---|---|
| Kick | Sinus, Frequenz `48 + 120·e^(−t/0.03)` Hz, Hüllkurve `e^(−t/0.42)`, plus Rauschen `0.25·e^(−t/0.002)` | 1.6 s |
| Snare | Sinus 190 Hz + 0.6·Sinus 330 Hz, `e^(−t/0.08)`, ·0.45; Rauschen (Hochpass 0.86) mit `e^(−t/0.17)`, ·0.8 | 0.9 s |
| Rimshot | Sinus 1750 Hz `e^(−t/0.01)` ·0.6 + Rauschen `e^(−t/0.004)` ·0.35 | 0.15 s |
| Clap | Rauschen, Bandpass aus zwei Tiefpässen (0.35 minus 0.08), drei Bursts im Abstand 11 ms mit `e^(−t/0.005)`, dazu Schwanz ab 22 ms `0.7·e^(−(t−0.022)/0.13)`, ·2.2 | 0.9 s |
| HiHat zu/Pedal/offen | 6 Rechteckoszillatoren (205.3, 304.4, 369.6, 522.7, 540, 800 Hz, TR-808-Schaltung) ·0.7 + Rauschen ·0.3, Hochpass 0.55, Tiefpass 0.6; Zerfall 0.05 / 0.035 / 0.4 s, ·0.6 | 7× Zerfall |
| Tom tief/mittel/hoch | Sinus 98 / 132 / 176 Hz ·`(1 + 0.6·e^(−t/0.04))`, `e^(−t/0.3)` ·0.85, plus kurzes Rauschen ·0.1 | 1.6 s |
| Crash | Rauschen ·0.6 + Metall (Skala 2.2) ·0.4, Hochpass 0.7, `e^(−t/1.2)`, Attack 2 ms, ·0.55 | 5 s |
| Ride | Metall (Skala 3.1) ·0.5 + Rauschen ·0.2, Hochpass 0.75, `e^(−t/0.9)` ·0.45, plus Sinus 3300 Hz `e^(−t/0.25)` ·0.15 | 4 s |

Test im Original: jede Lane klingt; ohne Event bleibt es still.

## 8. Plattform: Audio und MIDI auf Android

Das Original rendert **blockweise in Echtzeit** (Events mit Sample-Offset im Block). Zwei Wege für Kotlin:

| Weg | Wann | Aufwand |
|---|---|---|
| A. **Offline rendern**, als PCM in `AudioTrack` abspielen | Vorschau, Export (WAV/M4A). Latenz egal. | gering: Port des DSP in Kotlin reicht, Rechenzeit ist unkritisch |
| B. **Echtzeit** per Oboe/AAudio im NDK | Live-Abspielen mit Tempoänderung, Transport | hoch: DSP als C++ (fast 1:1 aus dem Original, ohne JUCE), Kotlin liefert Noten und Takt |

Empfehlung: erst A, dann B. Der DSP-Teil hat keine JUCE-Abhängigkeit, außer `juce::MathConstants` und `FloatVectorOperations`; beides ist leicht ersetzt.
Auf der JVM sind GC-Pausen im Audio-Callback ein Risiko, deshalb Weg B nur im NDK.

MIDI: Das Begleitsystem kennt **keinen MIDI-Stream**, nur die interne Liste `(offset, note, velocity)`. Für Android genügt zunächst derselbe interne Strom.
Externe Geräte oder DAWs (`android.media.midi`, `.mid`-Export per Standard MIDI File) sind ein optionales Zusatzmodul; die `MidiNote`-Liste in Viertelnoten
lässt sich direkt in ein SMF überführen (PPQ 480, Tempo und Taktart als Meta-Events).

## 9. Neues Modul: Audio → Akkorde (nicht im Original)

Ausgabe-Vertrag, an den sich der Rest anschließt:

```kotlin
interface ChordEstimator {
    /** Mehrere Spuren (oder ein Mix) -> Akkorde in Takten, auf halbe Takte quantisiert. */
    suspend fun estimate(tracks: List<PcmAudio>, options: Options): Estimate
}
data class Estimate(
    val bpm: Double, val beatsPerBar: Int, val beatUnit: Int,
    val downbeatOffsetSeconds: Double,
    val key: Key?,                         // Tonart-Schätzung (Stufenlogik!)
    val chords: List<ChordSymbol>,         // bar/length in Takten
    val confidence: List<Float>,           // pro Akkord
)
```

Bausteine, aufsteigend nach Aufwand:
1. Tempo und Beats (Onset-Autokorrelation, Downbeat über Chroma-Wechsel oder Bass).
2. Chroma pro Beat (STFT oder Constant-Q, Tuning-Korrektur, Mittelung über Beats).
3. Akkord-Matching (Templates für die Typen aus dem Parser: Dur, Moll, 7, maj7, m7, sus, dim) und **Viterbi** über Beats; Übergangswahrscheinlichkeiten
   aus der Tonart (Stufen aus Abschnitt 4).
4. Glätten: Akkorde auf halbe Takte quantisieren, Wiederholungen erkennen (Sektionen `A`, `A'`, `B` aus gleichen Folgen), unsichere Stellen mit der
   Progressions-Bibliothek abgleichen.
5. Ausgabe als `List<ChordSymbol>` plus `ChordSection`s; daraus erzeugen `generate()` und die Drum-Auto-Modi die Begleitung.

Hinweis zu Lizenzen: Bei fertigen Bibliotheken und Modellen (z. B. NNLS-Chroma/Chordino, Essentia, madmom) ist die Lizenz einzeln zu prüfen; manche
sind GPL oder nichtkommerziell (Modelle). **Nicht geprüft.** Eine eigene Implementierung von Chroma und Viterbi ist unkritisch.

## 10. Portierungs-Hinweise und Stolperstellen

- **Namen als Schlüssel.** Im Original sind Groove-Namen (`"Rock: Standard"`) die Schlüssel (`section.groove`, `ensurePattern`). Für Kotlin stabile IDs verwenden und Anzeige­namen getrennt halten; die Namen sind außerdem deutsch lokalisiert (`text(...)`).
- **Schlusserkennung über Namen.** `partKind` erkennt „schluss/ende/outro/coda“ und „teil“ über deutsche Namen. Bei maschinell erkannten Sektionen greift der Fallback über den Progressionstext.
- **Zufall.** Tests mit `Random(42)`/`Random(7)` sind nicht 1:1 übertragbar (JUCE-Zufallszahlen). Als Eigenschafts-Tests schreiben (Bereich abgedeckt, Schluss = Tonika, Tempo im Bereich).
- **`vii` relativ zu Dur**, nicht zur Skala des Modus (Test `bVII7 | vii7` in A-Äolisch ergibt `G7 | G#m7`).
- **Taktart.** Fast alle Grooves sind 16 Schritte; nur „3/4 & 6/8“ hat 12. Andere Taktarten (5/4, 7/8) haben keine Grooves; der Code lässt dann nur wenige Genres zu. Für die App prüfen, was bei nicht unterstützter Taktart passieren soll.
- **Fließkomma.** Positionen in Takten sind `Double`; Vergleiche nutzen Toleranz `1e-6` bzw. `1e-9`. Beibehalten.
- **Kleine Auffälligkeiten im Original** (nicht kritisch, aber beim Port bewusst entscheiden): in `resolve` ist `seventh = upper ? 10 : 10` redundant; die Quinte wird beim Überstimmen immer auf 7 gesetzt außer bei `°`/`ø`/`+`.
- **Persistenz.** Das Original speichert per `juce::ValueTree`. In Kotlin `kotlinx.serialization` (JSON); Muster-Velocity als Hex-String (2 Zeichen je Schritt) lässt sich übernehmen.

## 11. Tests (Portierungsmatrix)

Die Tests aus `tests/ArrangementTests.cpp` sind die beste Vorlage:

| Original-Test | Kotlin-Entsprechung |
|---|---|
| „Whole and half bars replace and trim each other“, „Names are tidied and checked“ (Zeilen ca. 484 bis 540) | `ChordListTest` |
| „Chord symbols become notes“, „Colours…“ (544 bis 565) | `ChordParserTest` |
| „Pad: …“, „Bass plays the slash bass…“ (566 bis 612) | `GeneratorTest` |
| „Degrees become the chords of the key“ (689 bis 709) | `HarmonyResolveTest` (Tabelle in 4.2) |
| „Every progression … valid chords in every key“ (710 bis 729) | `LibraryValidityTest` |
| „Sections repeat…“ (731 bis 741), „Auto mode…“ (743 bis 778) | `SectionsTest`, `AutoHarmonyTest` |
| Drum-Tests (796 bis 896) | `GrooveLibraryTest`, `DrumArrangerTest`, `DrumAutoTest` |
| „Pattern events land on the sixteenth grid“, „Swing“ (Zeilen ca. 1491 bis 1516) | `DrumEventsTest` |
| „atmo pad is stereo“, „built-in kit sounds on every lane“ | `SynthSmokeTest` (RMS > Schwelle, Stereo-Differenz) |

## 12. Was in dieser Analyse nicht oder nur teilweise gelesen wurde

- **Gelesen:** `Harmony`, `Accompaniment`, `Synth`, `DrumStyles`, `Drums` (Muster, Events, DrumSynth), `Arrangement.h` (Datenmodell), `Arrangement.cpp` (nur `setChord`, `chordAt`, `tidyChordName`, `isChordName`), `AccompanimentPanel.cpp`, die Header von `ChordProgressionEditor` und `DrumArrangementEditor`, `ArrangementController::createAccompaniment`, Teile von `ArrangementEngine.cpp` (`collectMidiEvents`, `collectTrackEvents`), die Tests für Akkorde, Harmonie und Drum-Arrangement.
- **Nur überflogen oder nicht gelesen:** die `.cpp`-Dateien von `ChordProgressionEditor`, `DrumArrangementEditor`, `ChordTrackBar`, `PianoRollComponent`; das Mixing und Freeze in `ArrangementEngine`; `TunerPlugin`; die Persistenz in `Arrangement.cpp` (`toValueTree`, `fromValueTree`).
- **Nichts kompiliert oder ausgeführt.** Die Testwerte sind aus dem Testcode abgelesen, nicht durch einen Lauf bestätigt.
