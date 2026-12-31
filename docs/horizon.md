# Horizon on the Windows x64 runtime (2026-12-29)

[Horizon](https://github.com/Yhozen/horizon) is Minecraft: Java Edition 26.3 written again in Rust. It draws through
wgpu, and runs on Windows, macOS and Linux. It also has a build for browsers of its own, made from the same source with
Rust's wasm target and WebGPU. So it is the first app here that can be compared with its own port: the same scenes, the
same display, the same machine.

The goal was that the Windows program, recompiled, is faster than that port. It is, in both scenes measured
([below](#against-its-own-browser-build)).

The program and its data stay outside the repository (rule 4). The data is made by Horizon from the user's own
Minecraft. The recipe is [recipes/horizon/recipe.toml](../recipes/horizon/recipe.toml).

## The build

`MINGW=<llvm-mingw> recipes/horizon/source/build.sh <Horizon's source> <folder>` makes `horizon-client.exe` and
`data.bin`. Then `pisco build recipes/horizon --input game=<folder>`. Three things differ from a plain Windows build:

- **Marked atomics.** On x86 an atomic load or store is a plain `mov`, and Rust writes no list of them as Visual C++
  does. On an ARM host the order is lost. The Rust library is built from a copy with
  [atomic.patch](../recipes/horizon/source/atomic.patch): its loads and stores carry a DS prefix, which does nothing on a
  PC, and the lifter keeps those in order ([windows.md](spec/platforms/windows.md)). `fixtures/order` checks it.
- **Packed data.** The prepared resources are 23,000 small files. Opening each took 30.6 s of the start in Chrome; read
  as one file of 158 MB, 4.2 s. This is the feature `packed-data` of Horizon.
- **No sound and no controllers** (`--no-default-features`), as in the build it is compared with.

The recipe's `[run]` has a display of 2560x1440. The game's 48 shaders are translated ahead with `tools/hlsl-prep.mjs`
(`--app <folder>`) from a run with `SW_SPIRV_CAPTURE=1`.

## What was missing

| What was seen | Why | Now |
|---|---|---|
| The lifter stopped at a jump it could not follow | Rust's `match` as a table of offsets that nothing bounds, with holes, or with its target kept on the stack | three more shapes of table, each with a test |
| Imports without an implementation | the Rust library's own (`ruststd.c`) | there |
| A black canvas | winit draws in `WM_PAINT`, asked for with `RDW_INTERNALPAINT`, and none came | `WM_PAINT` comes when no posted message is left |
| No terrain, only sky and water | its vertices have a `uint16`, which the page took for four floats | every one and two component format of 8 and 16 bits |
| Shaders refused | an unsigned minimum of a signed value: SPIR-V allows it, naga does not | a bitcast before it |
| Fewer frames shown than the browser build, with vsync on | see below | |

## The display's refresh

With vsync off the game drew 180 frames a second, and with it on 46 of the display's 60 refreshes had a new frame: worse
than the browser build. No thread was busy (the page's 11 %, the game's 20 %). Two causes:

- **The clock.** A waiting present went by a timer of 16.667 ms with no tie to the display. Some refreshes got two frames
  and the next none. The page now counts the display's refreshes in the ring's header and the present waits for that.
- **The timestamps.** The last list of each frame copies 16 bytes of timestamps to a buffer the app reads. The page
  waited for the GPU to have done the whole frame before it went on to the present. Now such a buffer's bytes come before
  the fence that follows, as Direct3D 12's read back heaps' do, and the present does not wait.

Refreshes with a new frame, a second, vsync on (one run each):

| | village | forest |
|---|---|---|
| Before | 45.7 | 45.3 |
| Refreshes counted | 55.0 | 51.8 |
| and timestamps later | 56.3 | 55.2 |

## Against its own browser build

Horizon's `--benchmark` flies over a world for 12 s. A MacBook with an M1, on power, Chrome in a visible window,
2560x1440, 8 chunks of distance, 60 Hz, no shader pack; the two one after the other, 2026-12-29. The benchmark turns
vsync off. *Shown* counts, for each refresh of the display, whether it had a new frame: a page cannot show more.

| | Browser build, village | PISCO, village | Browser build, forest | PISCO, forest |
|---|---|---|---|---|
| Frames a second, shown | 47.9 | 57.8 | 46.7 | 57.7 |
| Slowest 1 %, frames a second | 17.1 | 20.4 | 17.7 | 20.3 |
| 95th percentile, ms | 45.9 | 19.4 | 46.0 | 19.4 |
| 99th percentile, ms | 52.4 | 40.2 | 51.3 | 40.9 |
| Longest, ms | 73.5 | 65 | 69.0 | 57.7 |
| Frames a second, drawn | the display's | 179 | the display's | 172 |
| The scene loaded, s | 39.8 | 10.5 | 32.4 | 12.6 |

In other runs that day the slowest 1 % and the longest frame were about even (17 to 21 against 17 to 18 frames a
second, 57 to 107 against 64 to 65 ms), and the rest as here. So the average and the usual frame are better, and the
rare long frame is at best a little better.

## Fewer long frames

(2026-12-30.) After that, 2 to 3 % of the refreshes still came after more than 33 ms. In a profile of the forest's flight
those frames were not the page's or the GPU's work:

- **The heap.** The game's thread waited 14 % of them for the heap's locks, which the workers for terrain held. A thread
  now keeps its small blocks ([memory.md](memory.md#small-blocks-of-a-64-bit-app-2026-12-30)).
- **The workers.** The game makes two fewer than the processors it is told of: six, on a Mac with four fast cores, beside
  the page and the browser's GPU process. The recipe says 6 processors now, so there are four.

The forest, runs in turns, vsync off:

| | Shown, a second | Slowest 1 % | Over 33 ms | The scene loaded, s |
|---|---|---|---|---|
| Before (2 runs) | 56.9, 56.3 | 20.6, 19.7 | 2.5, 3.0 % | 13.0, 10.6 |
| The heap (3 runs) | 57.7, 58.6, 58.3 | 23.1, 23.6, 22.0 | 1.3, 1.0, 1.3 % | 8.4, 9.1, 8.1 |
| and 6 processors (2 runs) | 59.3, 58.7 | 28.4, 25.2 | 0.6, 0.3 % | 9.1, 10.1 |

The village (1 run): 59.5 shown, the slowest 1 % at 33.5, 0.1 % over 33 ms, the longest 34 ms. With vsync on (1 run each)
59.3 there and 58.2 in the forest, where it was 56.3 and 55.2.

5 processors were as good in the flight, and the scene took 13 s to load.

Two things that made other games faster have nothing to give here. The page sends 0.3 MiB of buffers a frame, so there is little
to compare (Metro Exodus sent 88). It makes 14 pipelines in all, for 39 ms, so a record of them would save little.

## Shader packs

(2026-12-30.) Horizon draws OptiFine and Iris shader packs: it makes the pack's shaders into SPIR-V while it runs.
The page translates only a DXBC shader then. A SPIR-V or DXIL one it has from the image, or not at all, and what is
drawn with it is missing: with Complementary Unbound r5.10.1 the world was black.

With the pack's 109 modules taken from a run (`SW_SPIRV_CAPTURE=1`) and translated into the image, it is drawn.
That took four things, none of them Horizon's own:

- **Eight outputs, and buffers and images beside them.** `maxFragmentCombinedOutputResources` was 8, which wgpu
  shares out, so a pass had 3 color targets. It is 20.
- **A logical and of vectors.** naga refused 23 of the modules for one ([shaders.md](spec/shaders.md#what-is-changed-in-a-spir-v-module)).
- **A derivative where the pixels of a quad may part.** Chrome refused three.
- **The fence of the next image** waited for all the work before it. wgpu gives it a second, and one pipeline took
  1.1 s, so Horizon ended.

A pack of the player's own needs the translator in the page. So does any Vulkan or Direct3D 12 app that makes a
shader no run before has shown: from a mod, a graph of its own, or an update's files. An app that only compiles what
it ships is not one of these.

## What having the source gave

(2026-12-30.) This was the first port here with the app's whole source, a browser port of the same source, and a harness
that checks its game rules against Java Minecraft (its oracle). How much time each saved was not measured: this is a
judgement.

- **The source helped most to find causes.** Horizon ended with "surface acquisition failed validation". Followed through
  Horizon into wgpu, that is a fence waited for one second ([above](#shader-packs)). The limit of 3 color targets was
  found the same way.
- **It let the app change.** The marked atomics and the packed data ([the build](#the-build)) are changes to the program.
  For a closed one the runtime has to do such things itself.
- **It explained a setting.** Horizon makes two fewer workers than processors, so the recipe says 6.
- **Its own benchmark** flies fixed scenes with a fixed seed and writes a report, so runs could be compared. This
  probably saved the most, and it does not need the source.
- **The browser port** was a number to beat, on the same machine, and showed what this browser can do with the game.
- **The oracle was not used.** It checks the game's rules, and the faults were in graphics, threads, memory and files. It
  could show whether the recompiled program computes what the native one does, in world generation for one. That has not
  been tried, so it is not known here.

Most repairs were still in the runtime, and a closed app that uses the same calls would have needed them too. The source
made them quicker to find.

## On the native host

(2026-12-30.) The image runs on the [native host](native-host.md) without a change, on an M1 over Metal, and its benchmark ends with its report.
Give it `--in-frame`: without it the flight begins before the land is there. `SW_DEBUG_RUN` records such a run ([debug-runs.md](debug-runs.md)).
The report's `gpu_ms` is not the GPU's time here: a timestamp of Vulkan's is answered with the processor's.

### Ray traced shadows

Horizon's own, off by default (its `docs/ray-tracing.md`). They need a build of its `main` from 2026-12-30 on, and the shaders with rays in them,
which a run hands out:

```sh
SW_GPU=native SW_ENVIRON=HORIZON_RAY_TRACING=1 SW_SHADER_DUMP=<dump> node web/run-node.mjs <image> --resources 'C:\Game\data' --world W --creative
node tools/shader-prep.mjs <dump>/*.spv --out <folder>/shaders     # then the image is built again
```

**The picture is native Horizon's.** The same place with a low sun, 2560x1440, against its macOS build: of the pixels looked at (right of the
chat, below the sky) none differs with rays off, and 0.2 % with them on, where the two suns are a few ticks apart. "Differs" is by more than 8 of 256.

What it asked for:

| What was seen | Why | Now |
|---|---|---|
| It would have ended at its first structure | its structures are compacted; Vulkan's two calls for that were not there | there (`rt/windows-x64/vulkan_rays.c`) |
| No shader with rays was translated | wgpu gives a ray query to functions | they are put in place of their calls |
| 17 of 20 ms a frame waited for the GPU | the instances were read back from it at each build, twice a frame | known from the copy that put them there |
| and still 15.6 of 18.5 | the first timer query of a frame waited until the last frame's times had come home | a query waits for bytes at its own place only |
| Now and then something cast no shadow | wgpu on Metal does not order the builds | a patch ([native-host.md](native-host.md#the-parts)) |

The forest's flight, 2560x1440, 8 chunks, no window, an M1 on power, frames a second (one run each):

| | Rays on | Rays off |
|---|---|---|
| Before the two waits went | 42 | 254 |
| Now | 50 | 446 |
| Native Horizon | 63 | 762 |

An M1 has no hardware for rays. An M5 Pro has (macOS 26.7.3, on power, the same day; two runs each, their mean):

| | Rays on | Rays off |
|---|---|---|
| Pisco | 281 | 1097 |
| Native Horizon | 316 | 2617 |
| Pisco, the slowest 1 % | 65 | 124 |
| Native, the slowest 1 % | 187 | 526 |

`vkrays` was right in 20 of 20 runs there. 1.1 % of the pixels compared differ from native Horizon's with rays on, 0.1 % with them off. It was also played for
50 s in full screen at 120 Hz: once the land was there, half of the frames came within 8.33 ms and 95 % within 8.54. 
An RTX 5080 Laptop with Windows 11 (NVIDIA 621.47, a Core Ultra 9 290HX Plus). Beside Pisco is the very same `horizon-client.exe` on Windows itself, over
Vulkan. Two runs each, their mean; Pisco over Direct3D 12 one run each:

| | Rays on | Rays off |
|---|---|---|
| Pisco, Vulkan | 512 | 967 |
| Pisco, Direct3D 12 | 509 | 999 |
| Windows itself | 753 | 2285 |
| Half of the frames within, ms: Pisco, Vulkan | 1.39 | 0.69 |
| and Windows itself | 1.29 | 0.41 |

`vkrays` was right in 20 of 20 runs over each. With rays on, half of the frames are nearly as fast as on Windows itself; the mean is held down by slow ones.
Those of more than 5 ms come 50 ms apart, which is the game's tick: with `--in-frame` the world's work is done in the frame. That it is the tick was
not proven. In play the world has a thread of its own.

Seen in play, in both and in native Horizon: with rays on, a quad that lies on another shows its see-through texels (a firefly bush is white, a grass block's
side all green). That is Horizon's, not Pisco's.

A mob's shadow was not looked at.

## What is not done

- It was not played by hand: a new world was opened and looked at, and the benchmark's scenes.
- A display of more than 60 Hz shows 60 frames a second: the app is told of one of 60 Hz.
- Its server thread was looked at in play. The benchmark runs without it (`--in-frame`), as the numbers of the browser
  build do.
- No sound.
- A shader pack of the player's own is not drawn (above).
