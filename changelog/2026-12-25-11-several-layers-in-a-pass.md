---
title: Several layers in a pass
---

A game may draw into the slices of a volume at once, as Unreal Engine does with the light in its fog. The browser draws
into one slice a pass, and each pass has a price even when little is drawn in it. Draws that only add to what is there
now go into up to 8 slices a pass, four with two volumes at once.

- Measured on an M1 with a test of our own, 14 draws into two volumes of 320x180x200: 12.1 to 16.3 ms on the graphics
  card before, 2.9 to 4.3 ms now. Of 64x64x64: 4.5 to 4.9 ms before, 1.2 ms now.
- Draws that replace what is there, have a depth buffer, or could cover many pixels are drawn as before.
