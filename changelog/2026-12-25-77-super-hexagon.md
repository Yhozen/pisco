---
title: Super Hexagon, which asks your Steam
video: super-hexagon-video-2026-12-31
---

Super Hexagon has a recipe: `pisco build` makes its image from the folder Steam installed. The game asks Steam at its
start whether it may run, and the runtime passes the question to the Steam client on the same computer. Without a yes it
ends. With it the game plays: rounds of Hexagon by scripted
keys, on a PC whose signed-in Steam has the game (2026-12-31, the video).

What the game stands on works. A program of our own on the game's own SDL 2.0.22 and on FNA3D 22.06, 32-bit, opens its window
and its sound device, compiles its shaders with Microsoft's HLSL compiler, lifted with it, and draws through Direct3D 11
in Chrome what it draws under Wine. So do both shaders of the game.

- **A message box SDL shows** is printed, as `MessageBox`'s is
- **`d3d11.dll` by `LoadLibrary`** is found in a 32-bit app when its recipe has the library
- **`msvcrt.dll`** has what Microsoft's 32-bit HLSL compiler asks of it
