---
title: Gothic 1 Remake on Direct3D 12
---
The demo of the Gothic remake runs with its own default, Direct3D 12 and shader model 6, on the native host: Unreal Engine 5's Nanite
geometry, Lumen light and virtual shadow maps. From a new game or a save it goes into the first camp, at the presets "High", "Gothic" and
"Alkimia Overdose".

- **It looks like the real game.** From the same save on the same PC a picture is as bright as the real one's within 2 %, and a sixteenth of its
  width within 3 to 8 %. Two pictures of the real game differ from each other by as much.
- **It is slower than the real game:** 28 to 29 frames a second at 2560x1600 on an RTX 5080 Laptop, where the real one makes 45. The laptop
  shares its power between the processor and the GPU, and the recompiled game needs more of it on the processor.
- **Shaders are translated while a game runs** on the native host, and kept for the next start. Before, what no translation was made for was not
  drawn: black shadows, missing materials, ghosts behind the player.
- **New for shader model 6:** geometry shaders that make their own triangles, elements of 8 and 16 bits written from pixel shaders, 64-bit atomics on
  textures, and vectors in buffers that start anywhere.
- **Dispatches run side by side** on the native host where a Direct3D 12 game asks for no wait between them, and one may have more than 65,535 groups.
- **A shift to the right that keeps the sign is one.** Every DXIL shader had such shifts as unsigned ones.
- **A game is told the GPU's real memory** on the native host. At "High" Gothic's textures stayed blurred with the 4 GiB said before.

The image of `pisco build` still uses Direct3D 11.
