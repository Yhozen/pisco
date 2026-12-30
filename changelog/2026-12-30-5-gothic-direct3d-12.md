---
title: Gothic 1 Remake on Direct3D 12
---
The demo of the Gothic remake runs with its own default, Direct3D 12 and shader model 6, on the native host: Unreal Engine 5's Nanite
geometry, Lumen light and virtual shadow maps. A new game goes through the first conversation into the first camp, at the game's highest
settings in 1920x1200.

- **Compared with the real game on the same PC.** The menu is the same picture. In the camp the average pixel is 5 to 7 of 256 steps
  from the real one's. It runs at 25 to 32 frames a second there and in the conversation, on an RTX 5080 Laptop.
- **A shift to the right that keeps the sign is one.** Every DXIL shader had such shifts as unsigned ones, which took the shadows from Unreal's
  bounced light: a camp at the bottom of a canyon was lit as if by the sun.
- **Dispatches of more than 65,535 groups run** on the native host. Unreal's field of distances needs them.
- **New for DXIL:** 64-bit atomics on textures, vectors in buffers that start anywhere, and geometry shaders that pass a triangle on to a
  layer or to each face of a cube.

Four geometry shaders that put fog into Unreal's fog volume are not translated yet. The image of `pisco build` still uses Direct3D 11.
