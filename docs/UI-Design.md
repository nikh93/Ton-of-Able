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
- **Amp picture**: a thumbnail beside the AMP caption; a click unfolds it into the left side of
  the amp card (at most 40 % of its width), another click or the button in its corner folds it
  again. The card has two layouts (`ampCardLayout`), and `layoutAmpCard` places every control
  between them: the fields slide over first, the picture grows into the room they leave, and
  where the remaining width is short the cabinet drops below the amp and the knobs form two rows
  (tone above the two levels) before they travel sideways, so nothing crosses. A spring drives
  the movement, so a click in mid-flight turns it around. The caption on the picture names the
  amp and credits TONE3000 and the creator (click: the tone's page); a right-click offers an own
  picture, a new search and the settings. Without a picture the panel says why.
- **Arrangement** and **Bibliothek** use the whole window below the top bar. The library has a
  search field per list.
- On large windows the rig is drawn enlarged (up to 140 %) instead of leaving empty margins.
- Native title bars use the dark system look (`useDarkTitleBar`).

## Verification

`"JamFoundry.exe" --design-preview="absolute output directory"` writes component snapshots of
every view at 1020, 1280, 1800 and 2560 px width (the amp picture at 25, 50 and 75 % of its way
and open), of the separate windows and of a real menu and call-out, then quits. These are
rendering checks, not an OS DPI or audio hardware certification.
