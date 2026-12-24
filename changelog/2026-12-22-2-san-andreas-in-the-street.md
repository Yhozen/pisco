---
title: "Grand Theft Auto: San Andreas, from your own copy, in the street"
---
The PC version of 2004, built from the folder Steam installed on your computer, runs in Node and Chrome: the menu,
the opening scenes, then the game, on foot, on a bicycle and in a stolen car, with traffic, police and the radio.

- **Table fog by the pixel's depth.** It was drawn as vertex fog, so every person in the game was a flat shape of the
  fog's colour. By *w*, or by *z* where the projection leaves *w* alone.
- **Direct3D 9 draws more:** texture stages after the first, `D3DTOP_MULTIPLYADD` and `D3DTOP_LERP`, a vertex shader
  with the fixed stages after it, the stencil test, flat shading, DXT textures, `StretchRect`, `Reset`.
- **DirectSound's 3D buffers**, with distance, cones, panning and Doppler.
- **The current folder is one**: relative names, `C:name`, and reads at an `OVERLAPPED`'s offset.
- **A virtual clock goes on** for an app that waits for a sound thread by going over its sounds.
- **Not there:** the two films at the start, EAX. Loading a saved game was not tried, nor the pictures compared
  with Wine's. It was measured on a computer with no GPU: 7.3 ms a frame for the game's code in the first street.
