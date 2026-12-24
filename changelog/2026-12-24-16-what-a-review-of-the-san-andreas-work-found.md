---
title: "What a review of the San Andreas work found"
---
A second, deeper review of what San Andreas brought to the runtime, each finding confirmed by a second reader. None was
seen in the game itself; they are what another game would have met.

- **Draws that were left out** (Direct3D 9): a first texture stage that is disabled (the draw is the vertex's colour
  now), and a strip with 32-bit indices, which the browser refused with its whole pass.
- **What a draw costs**: `DrawPrimitiveUP` made and dropped a GPU buffer for every draw after a frame's first, 122 in 60
  frames of our test scene in Chrome, none now. The table that finds a draw's bind group had 64 places, and two
  textures whose numbers are 64 apart, drawn in turn, missed at every draw. It grows now, to 4,096.
- **Frames in flight** went from three to one after four presents that waited 20 ms, and where the page's own work was
  part of that wait there was no way back: in a model, 38.7 ms a frame where three in flight gave 25.0. It takes 100 ms
  now, and 50 ms to go back.
- **Files**: a file copied or renamed onto itself was emptied or lost, a kept save too. A folder renamed left its files
  behind. A log opened to append was written over from its start. A large file opened for writing with no memory left
  for it wrote over the runtime's stack. Temporary files kept their memory after they were deleted. A relative name
  opens what its full name says after the current folder has moved, and names beyond ASCII come back whole.
- **3D sound**: deferred settings wait for their commit, a sound set to be silent past its greatest distance is, one
  straight to a side comes from that side alone, and a buffer whose size is no whole number of frames no longer turns
  all sound into noise.
- **Windows and the mouse**: the desktop's size is back once a full-screen device is released, a style written while
  full screen keeps the client area the mode's, and a window hears the mouse again after an exclusive DirectInput mouse
  is released without being unacquired.
- **The CPU**: `popfw` gives NT back, which a program reads to tell an 80286 from a 386.
- **Smaller**: `StretchRect` between two plain surfaces, the display's mode as a full-screen device set it, a `Reset`
  that is refused leaves the display as it was, linear table fog whose start is its end.
