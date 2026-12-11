# UI design

Current design (December 2026): warm charcoal layers with one amber accent, the system UI
typeface (Segoe UI on Windows), cards with a soft shadow and a lit top edge, recessed wells
for displays, machined knobs. Everything is drawn in code: `AmberTheme` holds the palette and
the surfaces (`drawCard`, `drawInsetCard`, `drawWell`, `drawCaption`, `drawLed`),
`StudioLookAndFeel` the controls (buttons, knobs, sliders, combo boxes, rounded menus,
call-outs, alerts, tooltips, progress bars).

## Structure

- **Top bar**: brand, navigation (RIG / ARRANGEMENT / BIBLIOTHEK) as a segmented pill, the audio
  device as a status chip (click: audio settings), keyboard shortcuts, settings.
- **Status bar**: messages on the left; latency, load, dropouts and the diagnostics switch on the right.
- **Rig**, top to bottom:
  1. sound bar: one selector for own sounds and factory sounds (the complete rigs; choosing
     loads at once, the sound before goes to the other A/B slot), Speichern, a menu
     (Speichern unter, Umbenennen, Löschen), A/B;
  2. the signal chain: it is the navigation, a block's LED its only switch;
  3. amp (model › configuration › cabinet, the five main knobs between the input and output
     meters) above the level history, and on the right the editor of the one block selected
     in the chain. (Phase 52; before: effect cards, a WAV player and a quick recorder here.)
- **Arrangement** and **Bibliothek** use the whole window below the top bar. The library has a
  search field per list.
- On large windows the rig is drawn enlarged (up to 140 %) instead of leaving empty margins.
- Native title bars use the dark system look (`useDarkTitleBar`).

## What changed against the previous design

- The procedural wood panels, the green glass surfaces and the mixed panel styles are gone;
  one set of surfaces is used everywhere, including the separate windows.
- Presets moved from a two-row panel in the middle to one row at the top. "Speichern" without a
  selected preset asks for a name; the rarer actions live in the menu.
- The rig selector lost its own row and its info text (now the selector's tooltip and the info button).
- Effect cards are a single header row when closed (the preset selector moved into the card), so
  all seven fit without scrolling; knob rows are centred.
- WAV transport uses icon buttons; the live hint is one line and the card shows the level history.
- "Einstellungen" became the gear button; the shortcut overview moved from the arrangement toolbar
  to the top bar, so it is reachable from every view.
- Meters are vertical LED columns beside the knobs.

## Verification

`"JamFoundry.exe" --design-preview="absolute output directory"` writes component snapshots of
every view at 1020, 1280, 1800 and 2560 px width, of the separate windows and of a real menu and
call-out, then quits. Snapshots of the current design are in `docs/design-2026-12`. They were taken on Windows before the rename; the JamFoundry logo in
their top bar was inserted afterwards from a Linux snapshot. These are
rendering checks, not an OS DPI or audio hardware certification.
