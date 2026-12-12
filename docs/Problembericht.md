# Problembericht

Klingt etwas falsch (Knacken, Aussetzer, Rauschen, Stille), macht JamFoundry daraus **eine
ZIP-Datei zum Verschicken** – per E-Mail oder als Dokument über WhatsApp. Verschickt wird nichts
von selbst; die Datei landet in `Dokumente/JamFoundry/Problemberichte`, der Ordner öffnet sich.

Die Knöpfe liegen im Fenster **Diagnose** (unten rechts in der Statusleiste):

| Knopf | Wofür |
| --- | --- |
| **Soundproblem aufnehmen** | Starten, das Problem vorführen, **Aufnahme beenden**. Höchstens 3 Minuten, danach endet sie von selbst. Währenddessen setzt **Jetzt ist es zu hören** eine Marke an die Stelle. |
| **Die letzten 30 s melden** | Das Problem war gerade eben da und lässt sich nicht wiederholen: JamFoundry schreibt immer die letzten 30 Sekunden mit und speichert sie. |
| **Nur Protokoll exportieren** | Ohne Ton: Protokoll, Zustand und Rechnerauslastung, etwa bei Fehlern beim Laden. |

Während der Aufnahme steht oben rechts halbtransparent **Problem-Report: Aufnahme** mit der
laufenden Zeit und den Knöpfen **Abbrechen** (verwirft) und **Report speichern** – das
Diagnose-Fenster kann dabei zu sein. Danach nennt ein Fenster den Speicherort und bittet, die
Datei mit einer kurzen Fehlerbeschreibung an den Entwickler zu schicken. Rückblick und
Protokoll-Export fragen vor dem Speichern nach einer Notiz.

## Was in der Datei steckt

| Datei | Inhalt |
| --- | --- |
| `LIESMICH.txt` | Zusammenfassung: wahrscheinliche Ursache, Auslastung, was am meisten Rechenzeit brauchte, Zeitpunkte von Aussetzern und Marken |
| `gehoert.flac` | was zu hören war (Stereo, verlustfrei) |
| `eingang.flac` | das trockene Signal am Eingang des Rigs – damit lässt sich das Problem nachstellen |
| `bloecke.csv` | jeder Audioblock: Position in den Audiodateien, Rechenzeit, Anteil von Live-Rig und jeder Spur, zu spät abgeholt, übersteuert, ungültige Werte, Wiedergabe/Aufnahme, Marke |
| `system.csv` | zweimal je Sekunde: Last je Prozessorkern, Anteil von JamFoundry, Prozessortakt (Drosselung), Grafikkarte, freier Speicher |
| `zustand.txt` | Version, Rechner, Audiogerät mit Treiber, Puffer und Latenzen, Live-Rig, Projekt mit allen Spuren und Ketten; unter Windows auch Energiesparplan und Grafiktreiber |
| `protokoll.log` | das Programmprotokoll |

Alle Zeiten in `LIESMICH.txt`, `bloecke.csv` und `system.csv` sind Sekunden ab dem Anfang der
Audiodateien; der Bericht nennt dazu die Uhrzeit, mit der sich das Protokoll zuordnen lässt. Die
CSV-Dateien öffnen sich in einer deutschen Tabellenkalkulation direkt (Semikolon, Dezimalkomma).

## So liest man das Ergebnis

- **Überlast** – Blöcke wurden nicht rechtzeitig fertig. Der Bericht nennt, wer die Zeit brauchte
  (Live-Rig, eine Spur, das Mischen). Abhilfe: Spur einfrieren, größerer Puffer. Lief der Prozessor
  dabei gedrosselt, steht das dabei (Energiesparplan, Kühlung).
- **Zu spät abgeholt** – JamFoundry war pünktlich, aber Treiber oder System holten den Block zu
  spät: Treiber, USB, andere Programme (stehen mit ihrer Prozessorzeit im Bericht).
- **Ungültige Werte / Übersteuerung** – ein Rechenfehler in einer Kette oder zu viel Pegel.
- **Keine Aussetzer** – das Problem steckt im Signal selbst: in den Audiodateien nachhören.

Die Anzeige **Aussetzer** in der Statusleiste zählt seitdem auch jeden Block, der länger rechnete,
als er dauert; das Protokoll nennt dazu höchstens einmal je Sekunde Dauer und Verursacher.

## Grenzen

- Kein automatisches Hochladen: Dafür müsste ein Zugang in der App stecken, den jeder auslesen
  könnte. Der Bericht ist so gebaut, dass später ein Hochladen über einen eigenen Dienst dieselbe
  Datei verwenden kann.
- Größe: etwa 7 bis 10 MB je Minute. Volle 3 Minuten liegen bei 20 bis 30 MB und sind für viele
  E-Mail-Postfächer zu groß – dann als Dokument über WhatsApp oder über einen Link schicken.
- Der Bericht enthält die Tonaufnahme, die Namen laufender Programme und Dateipfade des Rechners.
- Die Spurzeiten gibt es für die ersten 16 Spuren. Prozessortakt und Grafikkarte misst nur
  Windows; fehlt ein Wert, bleibt die Spalte leer.
