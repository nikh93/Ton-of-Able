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
     in the chain.
- **Arrangement** and **Bibliothek** use the whole window below the top bar. The library has a
  search field per list.
- On large windows the rig is drawn enlarged (up to 140 %) instead of leaving empty margins.
- Native title bars use the dark system look (`useDarkTitleBar`).

## Verification

`"JamFoundry.exe" --design-preview="absolute output directory"` writes component snapshots of
every view at 1020, 1280, 1800 and 2560 px width, of the separate windows and of a real menu and
call-out, then quits. These are
rendering checks, not an OS DPI or audio hardware certification.
