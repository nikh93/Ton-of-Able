# UI components

The classes in this folder are small, reusable JUCE widgets. They do not depend on
`MainComponent`, the audio engine, or the CMake target.

## `AmberTheme`

`AmberTheme` provides the palette (warm charcoal layers, one amber accent), the shared
surfaces (`drawCard`, `drawInsetCard`, `drawWell`, `drawCaption`, `drawLed`), the fonts and
`applyTo(juce::LookAndFeel_V4&)` for configuring a JUCE look-and-feel. `StudioLookAndFeel`
draws the controls, menus, call-outs and alerts. `useDarkTitleBar` gives a native window
the dark system title bar (Windows).

Corners are continuous-curvature (G2) rather than circular arcs: use `roundedShape`,
`fillRounded` and `strokeRounded` instead of JUCE's `*RoundedRectangle` calls. A corner then
starts `1 + cornerSmoothing` radii before the corner point; with nested shapes, keep the inner
radius roughly the outer radius minus the gap between them.

## `HeaderControls`

`SegmentedTabs` is the main navigation (a recessed pill with one raised segment);
`StatusChip` a status light with a line of text that acts as a button.

## `RotaryParameterControl`

`RotaryParameterControl` combines a title, rotary slider and value readout. Set its
range with `setRange`, optionally supply `setValueFormatter`, and connect
`onValueChange` to a UI-to-parameter handoff. `slider()` is available when a JUCE
attachment is preferable.

## `AudioMeter`

`AudioMeter` accepts a pointer to an audio-thread-owned `std::atomic<float>` peak
value. The audio callback only writes that atomic; the component polls it at 30 Hz
on JUCE's message thread and performs drawing there. Peak values are expected in
the linear `[0, 1]` range.

`LevelHistory` (same header) shows the last seconds of two such peak values as a
scrolling graph; it only polls while it is showing.
