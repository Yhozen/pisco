---
title: "Direct3D 9: what a review of the San Andreas work found"
---
A second, deeper review of what San Andreas brought to the runtime, each finding confirmed by a second reader. None
was on the game's own path.

- **Draws that were left out**: a first texture stage that is disabled (the draw is the vertex's colour now), and a
  strip with 32-bit indices, which the browser refused with its whole pass.
- **`DrawPrimitiveUP`** made and dropped a GPU buffer for every draw after a frame's first: 122 in 60 frames of our
  test scene in Chrome, none now.
- **Frames in flight** went from three to one after four presents that waited 20 ms, and where the page's own work
  was part of that wait there was no way back: in a model, 38.7 ms a frame where three in flight gave 25.0. It takes
  100 ms now, and 50 ms to go back.
- **The table that finds a draw's bind group** had 64 places: two textures whose numbers are 64 apart, drawn in turn,
  missed at every draw. It grows now, to 4,096.
- **Smaller**: `StretchRect` between two plain surfaces, the display mode a full-screen device set, a `Reset` that is
  refused leaves the display as it was, linear table fog whose start is its end.
