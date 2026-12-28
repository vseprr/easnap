# ADR-044 — One icon set, aligned faces and frame-paced motion

**Status:** Implemented on `ui/visual-polish`; awaiting the owner's review  
**Date:** 2026-12-28

## Context

The islands worked but did not look finished. Icons mixed stroke widths,
filled and outlined shapes and off-grid coordinates, and some did not say
what they do (scissors for Scrollshot, a hand for the brush). Text, fields
and buttons of one window started at different edges. Buttons animated their
depth on a 15 ms timer while their colours switched at once.

## Decision

### Icons

- Easnap draws its own set on a 24-unit grid: 2-unit centred stroke, round
  caps and joins, centre lines on whole units between 3 and 21. Only things
  that are solid in reality (record, play, pause, stop) are filled.
- The normal size is 19 DIP, which is 24 pixels at 125 %, one pixel per unit.
  `PixelOffsetModeHalf` puts whole units on pixel edges.
- An icon shows its function: a camera for Screenshot, a long page with a
  vertical arrow for Scrollshot, a hanging lamp for Spotlight, a brush for the
  brush method, a bracket with an arrow for Set in and Set out, a waste bin
  wherever a button deletes.

### Layout

- The toolbar groups tools by kind: pointer; shapes and pen; text, tag and
  watermark; mosaic and spotlight; then the commands.
- Text, fields and button faces share their edges. A button's face lies
  `kButtonFaceInset` inside its window, so text is inset by the same amount.
- Commands centre icon and caption as one; choices keep theirs in a column,
  and radio and check markers are visible in both states.

### Colour

- The ink of primary buttons is the `focus` coral. The accent itself reached
  only 2.7:1 on the light face and 4.0:1 on the dark one; `focus` reaches 5.6:1
  and 6.5:1.
- The face of a selected choice leans 14 % towards the accent
  (`kSelectedTint`), because the recess alone is too faint to find the
  selected tool. `PaletteContrast` checks its ink at 4.5:1.

### Tooltips

- Tooltips are rounded and have an outline in the palette's colours. Their
  class shadow is off: Windows draws it in a separate window that cannot be
  excluded from capture, and `island_capture_exclusion` found it in pictures
  at the rounded corners.

### Motion

- Face, ink and marker colours are functions of the animated depth, so a
  button moves as one body.
- Frames are paced by the compositor (`DwmFlush` on one helper thread that
  posts `WM_TIMER`) and progress is read from the performance counter. If the
  compositor is unavailable a high-resolution timer paces them.
- Press 90 ms, release 220 ms, check 180 ms, hover 150 ms, ease-out cubic.
  High contrast and disabled client-area animation still switch at once.
- When a tool changes the layout of the property island, the island is
  unseen while its controls move, waits two composed frames, then fades in.
  Unseen is an alpha of 1, not 0: Windows hands the pointer over a fully
  transparent window to the one below (`annotation_editing_native`). Before,
  one composed frame showed the old outline, an empty size field and leftover
  swatches.

### Edges and placement

- Shapes drawn on a surface filled with `kChromeColorKey` (size readout,
  notice, scroll thumb, crosshair) use `FillRoundedOnKey` or whole pixels. A
  smoothed edge mixes with the key colour and stayed visible as a pink line.
- When Start replaces the recording options with the smaller control bar, the
  bar is placed for its own size, centred on the frame, unless the user moved
  the panel. The four strips of the recording frame close its corners.
- A combo box without the focus shows its value without a text selection.

## Validation

- `DwmFlush` on the owner's 60 Hz desktop, 200 calls without a window: 16.3 to
  17.0 ms, median 16.7 ms.
- In the lab VM the compositor delivers a frame every 31 ms (median), so the
  smoothness of the motion on a physical display is not measured there.
- The one-frame fault of the property island was seen in a 30 fps screen
  recording of the lab desktop and is gone from the recording made after the
  change, in the light theme and at 125 %.

## Consequences

- The recorded hashes of `ui_control_raster_parity` were renewed on purpose;
  `ui_material_raster_parity` is unchanged.
- An icon that is added follows the grid rules above.
