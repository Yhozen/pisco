# Metro Exodus Enhanced Edition (2026-12-30)

A 64-bit Windows game of 2021 by 4A Games, on Direct3D 12 alone. It lights its scenes with ray tracing and does not start on a GPU
without it, so it runs on the [native host](native-host.md) and not in a browser. GOG's build 3.0.8.39, from its offline
installer. This is a first iteration, as [the 2019 game's](metro-exodus.md) was: it starts, shows its menu, begins a new game and
plays the opening of its first level, to its first tunnel. The game's files and its disassembly stay outside the repository.

## What works, and what does not

- **Runs** on Windows 11 with an RTX 5080 Laptop, over Vulkan: the menu in 3D, a new game, the film at its beginning, the flight over
  Moscow, the first steps, the fall into the tunnel. Its light is traced by the card's ray tracing hardware (`RayQuery`, DXR 1.1).
- **A save of the real game is loaded** and goes on in the tunnel.
- **Played by scripts only**, and not past the first tunnel. How far it can be played is not known.
- **Compared with the real game** on the same PC: the tunnel by number, the rest of the opening by eye ([below](#next-to-the-real-game)).
- **Tessellation is off** (`r_dx11_tess 0` in the game's `user.cfg`, a setting of its own): WebGPU has no hull or domain stage. The
  real game was compared with the same setting.
- **Not there:** variable rate shading (`RSSetShadingRate` is answered with "not implemented"), DLSS, ray tracing's reflections (the
  setting was off here), three pairs of shaders with a geometry shader that makes points or lines.
- **Its texts are Ukrainian**; the real game, from the same files, shows English. It is [the debt of the 2019
  game](metro-exodus.md#open-debt-its-texts-are-ukrainian): a check of the game's own is not passed here. Left open.
- **One start in five was slow:** 73 seconds to the menu, not about 26, with single frames of up to 13 s while shader files were read. The next
  one was as fast as the others. Why was not found.
- **The image** was not made by `pisco build`: what ran is the module of `tools/build-app.sh` beside an installed copy, and its
  shaders translated by `tools/shader-prep.mjs`.

## Next to the real game

The tunnel, from a save, at 1920x1200, the "High" quality (`r_quality_level 3`), no tessellation. Two pictures of ours and three of
the real one, 1 to 14 seconds after the gun is drawn; the hands and the snow move, so no two are the same. Each picture as 48 by 30
blocks, the difference of their averages in steps of 256:

| | Mean difference | 95th percentile |
|---|---|---|
| ours and the real one (6 pairs) | 2.2 to 4.0 | 8 to 17 |
| the real one and itself, seconds later (2 pairs) | 1.8, 2.0 | 8, 10 |
| ours and itself, seconds later | 2.7 | 16 |

The average colour of ours is 27.1, 35.4, 44.0 and 28.1, 36.2, 44.7 (red, green, blue), of the real one 28.0, 36.0, 44.4 to 29.2, 37.2, 45.7.
The menu, the flight and the fall were looked at next to the real one's pictures: the same places in the same light.

## Its speed

Frames a second in the tunnel (2,370 draws, 79 dispatches), full screen, 14 seconds each:

| | At | |
|---|---|---|
| first | 1920x1080 | 28 to 30 |
| the GPU's calls on a thread of their own | 1920x1080 | 32 to 33 |
| one bind group for constants that move, uploads without a copy on the page's thread | 1920x1080 | 50 to 51 |
| the size it asks for | **1920x1200** | **49.5** |

In a new game's opening, at 1920x1080: 38 to 59, and 68 in the menu.

**The real game's speed is not known.** Windows lets an administrator alone count another program's frames (PresentMon), and it was not
run as one. What is known: the card is 99 % busy with it and draws 95 W, and with ours 85 % and 64 W. Counting changed
pixels gave "at least 32", which is as often as that way could look. An estimate from the two loads is about 65.

What each was:

- **The device waited in the page's thread.** Encoding, submitting, unmapping and showing a frame were 8.3 of 14.7 seconds of it, in a window.
- **1,228 bind groups were made in every frame**, nearly all because a constant buffer had moved within its buffer. A DXBC shader's
  pipeline has a layout with dynamic offsets for that ([rendering.md](rendering.md#constants)); a DXIL shader's constants are
  floats where the DXBC's are integers, and so were passed over. Now 2 groups are made in a frame.
- **An upload buffer was allocated anew** at each use, and all of it copied, however little had been written.

**What is left.** The page's thread was idle for 30 % of the time after that, and another of the game's threads busy for 98 %: the limit is
now in the game's own code as it is lifted.

## What it asked for

- **Its shaders are DXIL 6.5**, 48,631 in one set and 18,044 in the one without tessellation; all of them are translated. New for it: 16-bit floats
  and integers, questions to a wave, a `discard` in the middle of a block, descriptors indexed at run time
  (`web/gpu/dxil-prep.js`, `tests/dxil.mjs`).
- **The light shaft in the tunnel was missing.** In the shader of the fog every light after the first read as 0. The WGSL and the SPIR-V were right, and
  on Direct3D 12 the same shader was too. wgpu puts a counter of its own into every loop, so that none is endless, and
  with it NVIDIA's Vulkan compiler (driver 621.47) lost the values. The native host leaves the counter out.
- **It asked for 1920x1200 and got 1920x1080:** the display had the modes of the recipe's size, though the host had
  said the screen is larger, and `ResizeTarget` was not there for a 64-bit app. Both are there now.
- **Direct3D 12 as wgpu's back end does not run it:** naga 31 stops at a float made a 16-bit integer when it writes HLSL.

## Run it

```sh
tools/build-native-gpu.sh windows
RECIPE=recipes/metro-exodus-enhanced/recipe.toml WIDTH=wasm64 SPLIT=48 tools/build-app.sh <MetroExodus.exe> out/metro-ee/wasm
SW_GPU=native SW_WINDOW=full SW_SAVES=<folder> SW_GPU_PIPELINES=<file> node web/run-node.mjs out/metro-ee/wasm/app.wasm <the installed MetroExodus.exe>
```

The translated shaders are read from `shaders/` beside the exe; `SW_SHADER_DUMP=<folder>` writes those the game makes at its start, and
`tools/shader-prep.mjs` translates them. A second start is quicker with `SW_GPU_PIPELINES`, which keeps what was drawn with.
