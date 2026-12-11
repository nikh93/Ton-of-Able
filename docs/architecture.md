# Echtzeitregeln des Rig-Pfads

Stand September 2026 (vor dem Arrangement und der umsortierbaren Kette; die Regeln gelten weiter).

## Audiopfad

`AudioEngine` besitzt den einzigen JUCE-`AudioIODeviceCallback` und führt einen vorallokierten
Arbeitsbuffer durch die Kette (`RigChain`, `ChainNodes`). GUI-Komponenten ändern keine
DSP-Objekte direkt, sondern rufen die thread-sicheren Setter von `AudioEngine`; Parameter werden
in den Prozessoren geglättet, Bypass läuft über kurze Rampen. Bibliotheks-, Preset- und
Dateivorgänge bleiben auf dem Message- oder einem Worker-Thread.

## Im Audiothread

Erlaubt: vorallokierte Buffer, vorbereitete Prozessoren, lockfreie oder atomare Parameter- und
Meterübergaben.

Verboten: Allokationen, Dateizugriffe, Laden von Modellen oder IRs, JSON, GUI-Zugriffe, Mutexe,
Logging auf die Festplatte.

## Modelle und IRs

`NamProcessor` lädt `.nam`-Dateien außerhalb des Audiothreads (`nam::get_dsp`) und
veröffentlicht vorbereitete Modelle über lockfreie SPSC-Queues. Der Audiothread übernimmt ein
fertiges Modell nur an einer Blockgrenze; alte Modelle gibt der Loader-Thread frei.
`nam::DSP::Reset` kann vorwärmen und ist im Audiocallback nie zulässig. IRs lädt JUCEs
asynchroner Convolution-Loader.

## Zustand

`SoundState` ist der vollständige, serialisierbare Klangzustand. Presets und A/B verwenden
denselben Typ und enthalten nur Dateiverweise und Metadaten, keine Modell- oder Audiodaten.
Fehlende Pfade bleiben gültige Bibliothekseinträge mit Status `missing` und lassen sich neu
verknüpfen.
