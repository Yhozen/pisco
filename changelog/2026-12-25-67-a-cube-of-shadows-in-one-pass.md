---
title: A cube of shadows in one pass
---

A Direct3D 11 game can draw the shadows around a lamp into the six faces of a cube with one draw: its vertex shader says
which face a triangle goes to. WebGPU has no such thing, so the page drew everything six times and left out what belonged
to another face. Where only depth is drawn, all faces now lie one under the other in one texture, are drawn once, and are
copied into the cube.

- the first conversation of Gothic 1 Remake: Nyras Prologue, at 1280x720 and medium settings on an M1: 12.7 frames a second with
  a pass a face, 16.4 over a strip, and 70 and 53 ms of the GPU's time a frame (one run that switched between the two ways, twice
  each). A picture of each way showed no difference but the people's own movement
- 30 draws of 1,000 triangles a face into each of five cubes of 512 pixels take 3.4 to 4.5 ms of an M1's GPU, and took 8.6
  to 8.7. At 1024 pixels it is 4.8 to 4.9 ms, and was 8.7 to 8.8
- at 1024 pixels it gains nothing with small meshes: 30 draws of 300 triangles take the same time, or up to a fifth more. It loses where the
  same places are drawn over and over: with every face covered 30 times, 9 ms became 12
- it is done only for depths a shader has read, as a map of shadows is, and not where little is drawn or where the game
  compares other things with the same depths while drawing. A game that begins with that late, after two frames, sees pixels
  missing until it draws those depths again
- the depths are not the same to the last bit: they differ by up to 1/256 of a triangle's change from one row to the next, and a few pixels
  at edges are another triangle's
