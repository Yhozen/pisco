# Metro Exodus (2026-12-29)

A 64-bit Windows game of 2019 by 4A Games, on Direct3D 11, 12 or Vulkan; here on Direct3D 11 and 12. GOG's build 1.0.8.39, linked by
Visual Studio 2017 (14.16). This is a first iteration: it starts, shows its videos and its menu, begins a new game and plays
the opening of its first level, to its first tunnel, in Chrome on a real GPU. The game's files and its disassembly stay outside the repository.

## What works, and what does not

- **Runs:** the videos, the menu in 3D, a new game, the flight over Moscow and the first steps after it. The keyboard and the
  mouse are DirectInput 8's.
- **Both renderers:** `r_api` in the game's `user.cfg` chooses: 2 is Direct3D 11, 3 is [Direct3D 12](#on-direct3d-12), as GOG
  installs it.
- **Not drawn:** tessellation (WebGPU has no hull or domain stage). The game's "Tessellation: off" is what is seen, on both
  renderers. No DLSS. Ray tracing is there on the native host only ([below](#lit-by-rays)).
- **Played** (2026-12-29, by scripts, on Direct3D 12): the first tunnel, some minutes of it. Walking, looking about, the torch, the gun,
  the mask, dying for want of air, the pause menu, its settings, back to the main menu, where "continue" is offered then, and a quit.
  By hand too, for 4 minutes: 63 frames a second on average, menus included.
- **Not known:** how far it can be played. Nobody has gone past the first tunnel, and no save was loaded.
- **Its settings are kept** when the player quits in the game's menu, which is when it writes `user.cfg`. A window that is only closed
  keeps the progress, not the settings.
- **Compared with Windows** (the game itself on the same PC, Extreme, 1920x1080, Direct3D 12, tessellation off): the first
  45 seconds of the level by number and the tunnel by eye ([below](#next-to-the-real-game)). The rest is not compared yet.
- **Wrong:** its texts are Ukrainian; on Windows, on the same PC, they are English. Left open: [the debt](#open-debt-its-texts-are-ukrainian).
- **The game lowers its own settings at its very first start.** Its menu measures the speed, and under 60 frames a second it takes a
  lower quality, no tessellation and a smaller picture. With a profile from an earlier start it does not measure, and has the
  settings of `user.cfg` (as installed: `r_quality_level 4`, called Extreme in its menu). Seen in two starts on one browser
  profile. A test that begins with an empty profile measures the lower settings, unless it is told not to.
- **The image** was not made by `pisco build` yet: what ran is the module of `tools/build-app.sh` beside an installed copy.
- GOG Galaxy answers as on a PC without its client: nobody is signed in, and no download is said to be owned.

## Open debt: its texts are Ukrainian

Left open on 2026-12-29: the first iteration is done without it. Its menu, hints and settings are in
Ukrainian. What has been played, to the first tunnel, plays as on Windows. Later it may matter more: see the resources below.

**What is seen.** The game chooses English at its start, from `user.cfg` and from our Galaxy's answer. When its menu loads, its own code sets
the texts and the voices to Ukrainian, as a check of its own has not been passed. The same check refuses to sell some resources (read in
its code, not met in play). No plain code that sets the check's result was found. English chosen in the game's options does not hold: the hints of the level started after it
were Ukrainian, and so were both settings when the menu had loaded again.

**What it is not.**

- Not our Galaxy library: with the game's own `Galaxy64.dll` it is the same ([below](#with-gogs-own-galaxy64dll)).
- Not the copy: in GOG's offline installer of the same version, the exe, `Galaxy64.dll` and the six other files compared are the same, byte
  for byte.
- Not the settings: `user.cfg` says English when the game starts.
- Not the renderer: Direct3D 11 and 12 do the same.

**What it may be.** Guesses, none of them tested, the cheapest test first:

1. **Nobody is signed in to GOG.** On Windows GOG's client was running each time we looked. Here nobody is signed in, with our library and
   with GOG's own. *Test:* the game on Windows with the client closed. If it is Ukrainian there too, this is what the game does, and there is
   nothing to repair.
2. **Windows is asked something that we answer in another way.** *Test:* the calls the game makes from its start to its menu, with their
   answers, on Windows and here, and the first that differs.
3. **We run some of its code wrong, or never.** A lifted instruction may give another result, or the code that sets the result may be
   reached in a way the lifter does not follow. *Test:* the jumps and calls the run-time path takes until the menu, and whether the
   instructions around the check are among those proved (`tools/proofs`).
4. **The game's protection of its copies looks at the program itself:** its code in memory, or how long it takes. A recompiled program does not
   look as it does on Windows. *Test:* which reads of the exe's code section happen before the menu.

**What is not done:** setting the check's result by hand, changing the game's files, or saying that someone is signed in who is not. If it
is 2 or 3, the repair is ours and helps other games. If it is 4, it may stay.

## With GOG's own Galaxy64.dll

The game ships GOG's SDK 1.139.2. The recipe has our library answer for it. On 2026-12-29 the shipped DLL ran in its place, lifted
as it is, so that every answer about GOG was GOG's own. To build that: leave out `galaxy` from the recipe's `libraries` and the
`"galaxy64.dll"` line from `[dll]`.

- **It runs**, strict, in Node and in Chrome: the videos, the menu, a new game and the first level. It looks for its client's service
  and for its port on this computer, finds neither, and says that nobody is signed in.
- **The menu is Ukrainian with both** (looked at in Chrome on the RTX, four runs with each).
- **What the runtime lacked** is in it now, for any app: exceptions of a DLL with the C++ runtime linked in, calls queued to a thread,
  connections between an app's own sockets, `getaddrinfo` of what needs no server, a service control manager with no service
  ([the spec](spec/platforms/windows.md#the-network)). A failed sign-in takes GOG's code 15 seconds, in the background.
- **Its answers and ours** to what the game asks (`fixtures/win64libs/galaxy_own.c`) are the same but for three: GOG names the error
  of a refused call `GalaxyUnauthorizedAccessError`, not `UnauthorizedAccessError`; its overlay's state is 0, ours 1; and it says "english"
  with an error where ours has none.
- **It costs** a module of 143.3 MB, not 110.3. No cost in speed was seen, and a small one could not have been: another game ran on
  the same GPU. The level's first 60 seconds, three runs each in turn: 36.5, 23.6 and 40.0 frames a second with GOG's DLL, 22.6,
  37.2 and 35.7 with ours.

The recipe keeps our library: the same menu, with a smaller module.

## Its speed

Measured on 2026-12-29: the first 60 seconds of the first level, the same camera flight each time, from a new game. The game's
highest quality level (`r_quality_level 4`), no vertical sync, at **1280x720**: this page said 1920x1080 at first, which was wrong.
The recipe named a display of 1280x720, and the game fell back to that size after it had asked for 1920x1080
([at 1920x1080](#on-direct3d-12)). Chrome on Windows 11, RTX 5080 Laptop, Core Ultra 9
290HX Plus, on mains. Frames a second:

| | Menu | Level, 60 s | Worst second | Last 10 s (4,700 draws) |
|---|---|---|---|---|
| in the morning | 11.1 | 4.5 | 0 | 5.3 |
| the full screen it asked for is said | 61.1 | 14.1 | 0 | 14.2 |
| 12 processors, its memory order kept (3 runs) | 69.5 to 70.5 | 14.4 to 19.0 | 0 to 1 | 10.9 to 11.9 |
| a compare counts for the reports before it (6 runs) | 81.2 to 94.4 | 20.1 to 24.5 | 0 to 1 | 12.8 to 17.1 |
| the pipelines of a run before, made as the shaders come | 83.2 | 43.2 | 6 | 28.7 |
| the pipelines of seven runs before (5 runs) | 62.1 to 93.7 | **41.7 to 48.1** | 13 to 32 | 31.8 to 43.3 |

Each row has what the rows above have; each run began with nothing kept by the browser. The averages of the last row's five runs:
42.5, 48.1, 45.7, 47.6 and 41.7. Of the last three runs' 180 seconds, 9 had fewer than 30 frames. The record was made on this same
flight: a place it has not seen makes its pipelines as before, in the middle of the play.

What each was:

- **The swap chain was made again at every frame.** The game compares `GetFullscreenState` with its setting each frame. The 64-bit
  runtime took `SetFullscreenState` and went on saying "windowed", so the engine reset its device: 568 swap chains in a run, each
  with some 60 textures.
- **One processor.** The recipe said nothing, so the game was told of one, and its engine had one worker. With 12 it stopped in its
  own `int3`: a render command read before it was written. Its threads hand data over with plain stores, whose order the
  compiler does not keep ([the spec](spec/platforms/windows.md#order-between-threads)). `cpu.ordered` keeps it.
- **Two vertex buffers of 8 MiB** are appended to with 48 maps a frame, each reported whole. The page compared them again in each part
  of a frame, 8 ms. A compare that began after a report was published has seen it (`web/gpu/sent.js`, `seen`).
- **Pipelines were made in the middle of the play:** about 87 % of the time of the level's long frames (80 ms and more). The game keeps its shaders in archives, so
  an image has no translation of them, and the record's pipelines were passed over. It makes all of them at its start, about 80 s
  before the level: the page now makes the record's pipelines then (`web/gpu/pipelines.js`, `LateShaders`).

Two guesses were wrong first. More processors alone changed nothing (4.5 and 4.5), as the resets hid it. And a kept browser
profile seemed to change nothing (24.0 and 23.1), as each run had a new port, so a new origin and empty stores: `PORT=` fixes it.

**What is left.** A frame waits for the one before it: the game reads a small depth picture of the last frame to leave out what is
hidden, so its render thread waits for the page and the GPU, 14 to 19 ms a frame. The GPU was 11 to 26 % busy. The page's thread
works about 25 ms a frame at 4,700 draws, most of it bind groups.

**A native host was not needed for this.** Dawn runs in Windows' Node on this GPU through Direct3D 12 (npm `webgpu` 0.6.2) with the
features the page's back end asks for, so [hosts.md](hosts.md)'s way out of the browser is open. It was not measured with this game.

Of ideas from others: Blood-borne (github.com/bentsignal/Blood-borne, a port of a PS4 game) waits in a read back for the work that
wrote it and no more, and names the cause of each wait. The first is what the read back at the copy does here. The second is
`&hitches=`, which found the pipelines.

## On Direct3D 12

Direct3D 12 starts, and draws the videos, the menu and the first level's opening (2026-12-29). Its shaders are the ones Direct3D 11 has.
The first 60 seconds of the level again, one run each, at **1920x1080**, `r_quality_level 4`, no other work on the PC, frames a second:

| | Average | Median | Worst second | By 10 seconds |
|---|---|---|---|---|
| Direct3D 12 | 60.7 | 56 | 45 | 72.5, 67.9, 57.2, 52.4, 50.7, 63.3 |
| Direct3D 12, a second run | 61.5 | 60 | 49 | 73.1, 69.8, 58.7, 53.1, 50.1, 64.2 |
| Direct3D 12, with the menu's check of the speed, nothing kept from before | 60.4 | 56 | 48 | 71.9, 67.3, 56.4, 52.0, 50.3, 64.2 |
| Direct3D 12 with Direct3D 11's record of pipelines (2 runs) | 58.5, 59.9 | 55, 56 | 28, 42 | 72.3, 67.1, 53.9, 50.8, 47.3, 59.6 (the first) |
| Direct3D 12 before upload heaps were compared | 39.4 | 40 | 27 | 41.8, 41.1, 37.8, 36.9, 38.1, 40.4 |
| Direct3D 11 | 44.5 | 41 | 27 | 57.4, 51.0, 41.0, 39.0, 34.7, 43.7 |

**What the 20 frames were.** The game writes a frame's constants and vertices into a few upload buffers, and its 18 lists a frame each
read most of them. The page sent what a list reads before each: 88 MiB a frame, where Direct3D 11 sends 7. Now it keeps a copy and
sends the 4 KiB pages that differ: 6 MiB, and 45 frames a second. Then 30 % of the page's time was that compare, 18 times over the
same bytes. What a list reads is written before it is submitted, so what a compare saw is not looked at again for the lists that
were there when it began. The menu went from 51 to 100 frames a second.

**The worst second** was pipelines made in the middle of the flight. The recipe's record was Direct3D 11's, and Direct3D 12 needed about 110
more. The record has both now, with the first tunnel's, walked and with the torch on: 1,449 pipelines, made in 27 s while the
videos and the menu are shown. 6 are left for the flight. In the tunnel, 73 frames a second were
counted over 5 s of walking (one run; 140 in the next 5 s, which end at a wall that fills the view).

**2027-01-02: a slow fill for each draw.** Since 2026-12-30 (#663, sets of descriptors remembered) the page cleared a small list with `fill` for each draw whose set is
not one it remembers, and V8 makes a slow call of that. The first 30 seconds of the level, Direct3D 12, in turn: 68.3 and 69.6 frames a second with a loop in its place, 60.1 and
58.6 before, and 63.8 and 63.4 with the page before #663. The page's work for a draw's bindings went from 2.1 to 0.7 ms a frame. Direct3D 11, one run each: 49.1, and 48.5
before. Gothic 1 Remake, one each: 20.3, and 20.4 before.

Rows without that note are of a build that leaves out the menu's check of the speed, as in a second start (above). The check lowers the
quality where the menu makes fewer than 60 frames a second. It makes 89 to 100 now, and the third row's draws are those of the first two: the
quality stays as it was. The game itself, on Windows, showed 134 frames a second in the same minute with Direct3D 12 (counted from the
screen while it was filmed, so a little low).

What was wrong, each found by comparing with Direct3D 11 here or with Windows:

- **It was never tried.** `RtlGetVersion` refused a structure of a size it did not know, so the game took the system for one without
  Direct3D 12.
- **The menu's loading stopped.** `GetPrivateData` said "not found" for what the game had set, so it took a new upload buffer each
  time, until it waited for memory with a lock held.
- **Surfaces were red, green or blue, another colour each run.** `GetCopyableFootprints` told the levels of a compressed texture below
  4x4 as 1x1 texels. The game copies a quarter of the height in rows, so none, and the sky's last level, which is its ambient
  light, was what lay in memory.
- **The ground had no snow.** The terrain's mask is made with 0 levels, which means all, and `GetDesc` said 0. The game draws as many
  levels as that says.
- **Some rubble was missing.** It is sent as patches of 3 points with a hull and a domain shader. They are drawn as triangles now
  ([the spec](spec/shaders.md#the-values)).
- **The dead bodies on the ice and the cables over the street were missing**, on Direct3D 11 too. In their place were grey
  smudges. The game's shaders declare the matrices of 4 bones and read those of all, and WGSL held them to the 4
  ([the spec](spec/shaders.md#the-rows-of-a-constant-buffer)). It was found by asking which draw changed each fourth pixel of one frame. It costs
  nothing that can be measured: 39.4 frames a second on Direct3D 12 and 44.8 on Direct3D 11 after it.
- **Pipelines of 6 pairs of shaders were refused**, as their vertex shaders have more than 16 inputs. The page asks the device for
  more now.

Not done: 2 geometry shaders make points and lines (on Direct3D 11 too), and tessellation.

### Next to the real game

Our pictures against films of the game on Windows on the same PC, 1920x1080, `r_quality_level 4`, tessellation off (2026-12-29): each
picture against the nearest frame of the film, the mean difference of the colours, of 255.

| Second of the level | Ours to Windows | Windows, Direct3D 11 to 12 | Windows, tessellation on to off |
|---|---|---|---|
| 5 to 25 | 2.1 to 2.9 | 1.3 to 1.6 | 4.4 to 4.9 |
| 30 | 3.4 | 1.9 | 4.0 |
| 35 | 5.9 | 4.0 | 3.7 |
| 40 | 9.9 | 6.0 | 8.2 |
| 45 | 6.3 | 6.5 | 5.6 |

From 35 s on snow and dust drift before the camera, other ones each run. The film is wider than ours by 10/9: `r_aspect_ratio_mode 0`
takes the screen's shape, 16:10 on this laptop, and the page's is 16:9. That was taken out first. Ours is about 2 brighter, most where
there is fog. The first place one plays, the tunnel, was compared by eye: the light, the gun, the watch, the counter and the drops on the
mask are the same. Left alone there the player runs out of air, as on Windows.

## Lit by rays

2026-12-30, on the [native host](native-host.md) over Vulkan, RTX 5080 Laptop. With `raytrace 2` (Ultra) and `r_api 3` in `user.cfg`, which is how GOG
installed it here, the game asks the device for ray tracing and lights the level with it. A page says it has none, and the game goes without.

**What the game does.** At its start it compiles a library of three shaders (ray generation, miss, closest hit) from HLSL with its own
`dxcompiler.dll`, which is lifted with it, and makes a state object of them. Each frame it dispatches half the picture's columns, 960 by 1200 rays,
which look first in the depth buffer and the height map and then in the structures of its geometry.

| The tunnel, full screen, 1920x1200, Extreme, ray tracing Ultra, no tessellation | |
|---|---|
| ours, 14 seconds, two runs | 60.8 and 58.8 frames a second |
| the real game, which had DLSS on | at least 32: as often as that way of counting looks |

**Next to the real game**, from the same place, blocks of 48 by 30, in steps of 256: ours and the real one differ by 2.0 to 4.2 on average (16 pairs),
two pictures of the real one by 1.6 to 3.5, two of ours by 1.8 to 3.1.

**One difference is known.** When the player breathes out, the mist on the mask has dark dots and streaks. In ours they are plain to see, in the
real one faint, with ray tracing and DLSS and without either. Why was not found. It comes and goes with each breath.

**What it asked for:**

- `CreateStateObject`, shader identifiers, `SetPipelineState1` and `DispatchRays` ([how](native-host.md)).
- Copies between buffers from any byte: it puts the 16-bit indices of its meshes one behind another. WebGPU copies whole words, and refused the
  whole list of commands. Such copies go through a compute shader now (`web/gpu/copy-bytes.js`), and a copy whose length is no multiple
  of 4 no longer writes over the bytes after it.
- `msvcp140.dll` and `vcruntime140.dll`, which a PC has in its system folder: `SW_DLLS=<folder>`.

Run it as [the Enhanced Edition](metro-exodus-enhanced.md#run-it), with `dxcompiler.dll` and those two in `LOAD`, `SW_DLLS`, and `SW_SHADERS=<folder>` for the one shader
translated ahead: a first start with `SW_SHADER_DUMP=<folder>` writes the pipeline as `<digest>.rays`, and `tools/shader-prep.mjs` makes it.

## Building it

```sh
RECIPE=recipes/metro-exodus/recipe.toml WIDTH=wasm64 SPLIT=48 OPT="-O2 -mllvm -enable-gvn-memdep=false" \
  LOAD="$P/AnselSDK64.dll=AnselSDK64.dll $P/BugTrap.dll=BugTrap.dll $P/NvHairWorksDx11.win64.dll=NvHairWorksDx11.win64.dll $P/NvHairWorksDx12.win64.dll=NvHairWorksDx12.win64.dll" \
  tools/build-app.sh $P/MetroExodus.exe out/metro/wasm        # P: the installed game; about 105 s with 20 jobs
```

The record is found as `shaders/pipelines.txt` beside the exe, where `pisco build` puts it.
