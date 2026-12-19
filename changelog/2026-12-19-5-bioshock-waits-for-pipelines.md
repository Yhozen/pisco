---
title: "BioShock Remastered waits for its pipelines; keys, the mouse and sound in its level"
---
- **The recipe has no `pipeline_wait` any more**: a frame waits for the pipelines its draws need. Its clock is
  held while it waits (`[quirks] longest_frame`), so the player does not drown. Two runs each in Chrome on an M1's
  GPU: with 40 ms, 475 and 742 draws were left out in the 36 s after the film in the plane, and for about ten
  seconds the cloud of the crash, its bubbles and the sinking luggage were not in the picture; waiting, nothing is
  left out, and the longest wait for a pipeline was 0.2 s.
- **In the level**, by a session in Chrome: W, A, S, D and the space bar move the player at the surface and the
  mouse turns the view; the game's hint changes to "Use the MOUSE to LOOK around." The lighthouse is not seen yet:
  much of the scene is not drawn.
- **Sound, measured**: the page's audio context runs and no 3 s of the menu, the film or the level are silent
  (-32 dB at the menu, -19 to -24 dB in the level). Nobody has listened to it yet.

All of it is in `docs/bioshock.md`.
