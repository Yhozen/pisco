# Shadow of the Tomb Raider (2026-12-24)

A 64-bit Windows game of 2018 on Direct3D 11 or 12, by Eidos-Montréal and Crystal Dynamics, ported to the PC by Nixxes:
GOG's build of the Definitive Edition. It is the game after [Rise of the Tomb Raider](rise-of-the-tomb-raider.md) on the
same engine, and that page explains more of what the two share. This page says what the game is made of, what it asked of
PISCO that Rise did not, what was measured, and what is not known.

It is being brought up. **All runs on this page were made on 2026-12-24 on a branch of its own, not on main**, but for
`tests/run.sh sottr`, which ran on main's code. The machine is an M1 with 16 GB. The game's files, shader dumps and
disassembly stay outside the repository: this page holds names, counts and sizes only.

## The files

GOG's build 1.0.1.1. Installed, it is 216 files, 37,868,402,620 bytes. 104 of them are `.tiger` archives with
37,169,803,166 bytes. Every file had the MD5 that GOG's installer gives for it. The programs beside the archives:

| File | Size | What | Choice |
|---|---|---|---|
| `SOTTR.exe` | 39,940,096 | the game: 64-bit, linked on 2025-09-16, plain sections, not packed or wrapped | lifted |
| `msvcp140.dll`, `vcruntime140.dll`, `vcruntime140_1.dll` | 564,088, 96,144, 36,728 | Microsoft's C++ runtime | lifted |
| `bink2w64.dll` | 380,416 | Bink 2, the movies | lifted |
| `amd_ags_x64.dll` | 111,616 | AMD's GPU services | lifted |
| `AnselSDK64.dll` | 667,664 | NVIDIA's Ansel, loaded when it is first called | lifted, loaded on demand |
| `steam_api64.dll` | 2,673,152 | GOG's stand-in for Steam's API | lifted, run as shipped |
| `Galaxy64.dll` | 14,389,760 | GOG Galaxy's SDK | the library `galaxy`: nobody is signed in |
| `GfeSDK.dll` | 4,228,392 | GeForce Experience's SDK | the library `geforce`: no such program |
| `tobii_gameintegration_x64.dll` | 2,034,416 | Tobii's eye tracker | the library `tobii`: no tracker |
| `libxess.dll` | 15,275,688 | Intel's XeSS, loaded when it is first called | the library `xess`: the device is not supported |
| `EOSSDK-Win64-Shipping.dll` | 22,268,880 | Epic Online Services | not answered: the game is started with `-noepic` |
| `GFSDK_SSAO_D3D11.win64.dll`, `nvngx_dlss.dll`, `igxess.dll` and others | | graphics vendors' effects | not there for the game |

The game is run unmodified. What it is told of the stores is what a PC without their clients is told, as for
[Rise](rise-of-the-tomb-raider.md#the-stores).

`SOTTR.exe` imports 941 functions from 41 DLLs, 15 of them as delay imports (Ansel 8, XeSS 7). Its sound is Wwise, over
XAudio2, where Rise's was FMOD.

## The recipe

[recipes/shadow-of-the-tomb-raider](../recipes/shadow-of-the-tomb-raider/recipe.toml) holds the choices above, and:

- The arguments `-nolauncher`, `-noepic` and `-nodriverwarning`.
- `EnableDX12 = 0`, `Tessellation = 0` and `FirstRun = 0` in the game's registry key. The first two are for WebGPU, the
  third is taken over from Rise. What the game does without it was not tried.
- `display = "1280x720"`: the game draws its scene at that size. Its window and its swap chain are 1920x1080.
- wasm64, the C in 32 files, as Rise.
- `[quirks] pool_work_first = 100`, for the speech ([below](#the-speech-that-was-missing)).

The installed folder is not pinned yet: its tree digest was not measured. `pisco build` has not made the image.

## The first lift

Built from the installed folder with the recipe's choices:

| | |
|---|---|
| functions | 81,294 in 8 images, 4,886,052 instructions |
| imports | 1,665, of which 265 are between the images |
| jump tables | 877 recovered; 190 `jmp reg` left as indirect calls |
| AVX instructions lifted as traps | none |
| not lifted | 38 instructions |
| `app.wasm` | 85 MB |
| the build | 188 s with 4 jobs (an earlier one, without Ansel) |

157 of the imports have no answer. The runs below called none of them.

## What it asked for that was not there

All of this is on main now:

- I/O completion ports: the game has libuv in it (`tests/run.sh ioport`).
- The answers of an older C program and of libuv's start, `D3DGetInputSignatureBlob`, and a DLL known by the beginning
  of its name (`win64api`, `ucrt`).
- Windows' Network List Manager, which it asks about five times a minute whether there is internet, and
  `CharLowerW`, `VerifyVersionInfoA` and `_mbspbrk`, which it calls at its start (`win64api`, `ucrt`). It ran without them.
- The libraries `xess` and `geforce`, and Tobii's second DLL (`win64libs`).
- XAudio2's callbacks: Wwise gives its sound in the engine's callback. Without them the game was silent (`xaudio2`).
- Two vertex shaders that place a vertex at the same depth. The game lays the depth down first and then draws where the
  depth is equal. Without it there were black triangles on clothes and straps
  ([spec/shaders.md](spec/shaders.md#the-same-position-in-two-shaders)).
- A buffer that one draw writes and the next one reads, vertex elements and storage textures of another kind of number,
  and block-compressed volumes ([spec/shaders.md](spec/shaders.md)).

### What it asked of the page

These are WebGPU's side, so the run in Node does not need them ([spec/shaders.md](spec/shaders.md),
[rendering.md](rendering.md)):

- A vertex layout that names one input twice: the first counts. WebGPU refuses the pipeline otherwise, and its draws are
  left out.
- A target of another kind of number than the pixel shader's output gets the bits. Likewise.
- An input of the pixel shader that the vertex shader does not give reads as zeros. Likewise.
- More constant buffers than the device allows at dynamic offsets: some are read as storage buffers.
- A sampler that filters, used with a texture that WebGPU cannot filter: a sampler that does not filter is bound. In one
  build the game's compute shaders were refused for it, and the mist between the trees was gone.
- Less memory and less work for the page: one table for the bind groups, copies of depth textures level by level and only
  where WebGPU needs one, and compute passes shared by the dispatches that follow each other.
- The runtime's slots for small buffers, given in order, so that a frame's constants go to the GPU in fewer writes
  (`rt/windows/d3d11.c`): 1,269 a frame at the dig site, where it was 3,263. The frame rate gained little there, 31.2 to
  31.4 for 30.6 to 30.7.

## The start in Node

`tests/run.sh sottr` builds the game with its recipe and starts it in Node, strict, on the virtual clock, with the back end
that has no GPU. It skips without the game (`SOTTR_DIR`). It passed on 2026-12-24 on main's code (9b52b434) with this recipe: 900
frames in 9 seconds. The longer run below was made by hand on the branch:

- Tobii finds no tracker. Galaxy's sign-in fails as without a client, and the game goes on. XeSS says that the device is
  not supported, and GeForce Experience that it is not there.
- The game makes its Direct3D 11 device and a swap chain of 1920x1080, format 28 (`R8G8B8A8_UNORM`), 1 buffer.
- It ran 1,500 frames, 25 seconds of its time. No function without an answer was called, and 0 of the GPU's records were
  inconsistent. 1,009 vertex and 2,135 pixel shaders were made.
- 1.3 MB a frame were sent to the GPU, and its buffers took 125 MiB.
- The game shows one message box, a warning that it finds no display adapter. The runtime answers OK, and the game goes on.
  Where it looks for the adapter was not found out.

That run had the registry of earlier runs. A run of that length with nothing kept was not made.

## In Chrome: numbers of 2026-12-24

These are of headless Chrome on the M1 (16 GB), with the branch's builds of that night. The scene is 1280x720, tessellation
is off, and the clock is the real one. Lara stands still. Where two numbers stand, they are two measurements one after
the other.

| Place | Frames a second | Tab / GPU process |
|---|---|---|
| at the stone wheel in the garden, after the town | 33.4 | not noted; 4.6 to 4.7 / 5.3 GB on the build before |
| the first aim with the bow | 30.1 to 30.3 | 4.7 / 5.3 GB |
| the cliffs over the sea | 29.4 to 29.9 | not noted |
| the temple, the steps before the sixth bell | 34.5 to 34.6 | 9.3 GB together after a fresh load |
| the dig site, above the second group of guards, after 57 minutes | 31.4 to 31.5 | 5.3 / 6.1 GB |
| the same place, just loaded, on the night's last build | 31.6 to 31.7 | 4.5 / 5.4 GB |

The last row's build has the runtime and the page as they are in the repository since. That run took 6 minutes. The other
rows are of builds before it.

- At the open views the GPU is the limit: it was busy 99 % of the time at the bow, with about 2,270 draws a frame. Caves
  and small rooms gave 40 to 60.
- **Memory over time.** The longest run took 57 minutes, from the temple to the dig site. The two processes together took
  9.3 GB after the load, and 11.8 GB at the most. Five deaths with their reloads cost the GPU process 38 MB. On the build
  before, each cost about 96 MB: copies of depth textures outlived their textures.
- **The game's own benchmark** went through twice on an earlier build: 20 and 21 frames a second on average. It took up to
  14.1 GB, the two processes together. On builds before that one it was stopped twice, at 14.4 and 14.5 GB, before its
  end.
- **Settings.** At the bow, the preset Lowest gave 35 to 41 frames a second where the settings as found gave 30, and
  shadows off gave 35. Volumetric light, ambient occlusion, or depth of field with reflections, each switched off, gave
  no more than 1 frame a second.
- **Stops.** The longest gap between two frames was 2.0 s in the run of 57 minutes, and 2.9 s in the one of 52 minutes
  before it. On earlier builds it was 6.1 s, while the benchmark loaded.
- **Played**, by keyboard and mouse through the browser's debugging port: from the start through the first caves, the town,
  the cemetery, the excavation, the garden with the stone wheel (a silent takedown, the bow, a death and a reload), the
  cliffs, the ruins, the temple with its bells and the dagger, the dig site with its two groups of guards (bow, pistol,
  rifle, shotgun, fire bottles, grenades and a red barrel that explodes), the film after it, and the flood through the
  town. The game saved at its checkpoints, and Continue took a save up again.
- **Refused there**: one pipeline, whose pixel shader reads a value that its vertex shader does not give. Its draws were
  left out for moments, when Lara dodged close to the camera. The last build draws them: its record of pipelines has the
  pair.
- **The first visit.** With the shaders and the record of pipelines of earlier runs beside the exe
  ([the record](spec/shaders.md#the-pipelines-record)), a new browser profile waited 1.6 s for shaders up to the first
  step in the first cave, 0.1 s at the longest. Without them it was 11.3 s, and 0.9 s at the longest. The price is a
  menu that comes after about 35 s and not 23, and a stop of 3.8 s at the start and not 2.4. One run each, both on a
  Mac that had compiled these shaders before: macOS keeps them whatever the browser profile, so neither is a first
  visit on another machine, where making the pipelines ahead takes longer: here it took 27 to 37 s (seven runs, about
  4,240 pipelines). The files come from the game's own shaders, so they are not in the repository.
- **Seen**: the agent that played looked at pictures all along the way. They were not compared with the game on Windows.
  The faults it found are in the lists above.
- **Heard**: the menu, the town, the temple, the films and the fights have sound. It was recorded and its level measured,
  not compared.

## The speech that was missing

Music and effects played, mouths moved, and nobody was heard. The game had left out the archives that hold the speech.

**The cause** is a race in the game (addresses of `SOTTR.exe`):

- The game mounts an archive that belongs to a language only if the language is in its list of installed languages (the
  count is at 0x141485680).
- While it handles its first package it has a task fill that list (0x140622648, `std::async` through `msvcp140.dll`, which
  ends in `SubmitThreadpoolWork`). It mounts the base archives at once (0x14062271a), and waits for the task only at the
  end of the function.
- In the page the list was always late. The game went past the English archives within 1.4 ms of giving the task. The
  task's thread took 5.5 to 6.7 ms to its first instruction (26 tasks in 13 starts; 4.1 to 6.6 in the three starts under
  load below), most of it to make its WebAssembly instance. The task itself takes 0.6 ms, once 1.2.
- So `bigfile_alltxt_english_allplt.000.tiger` and `bigfile_english_allvo_allplt.000.tiger` were asked for and never
  read. The archives of the three updates are mounted later, when the list is full: the menu's texts are English for that
  reason.

Players report missing speech in this game on Windows too. Whether theirs is this race is not known.

**The fix** is the recipe's `[quirks] pool_work_first = 100` ([Windows](spec/platforms/windows.md#work-given-to-the-thread-pool)):
the call that gives a task to the thread pool returns when the task has returned, or after 100 ms. The list is full before
the game looks at it. Measured in headless Chrome on the M1, each start with a new browser profile:

| | starts | that read both archives |
|---|---|---|
| without the quirk | 3 | 0 |
| with it | 10 | 10 |
| with it, and 16 busy processes on the 8 cores | 3 | 3 |

These starts, and the run below, were of a build that also logged the times of each task. The code as committed, without
those lines, was started three times more, and each start read both archives.

- The game gives two such tasks, both in the first seconds. In the ten starts the call for the first took 6.4 to 6.9 ms,
  for the second 5.7 to 6.4 ms, and with the busy processes 4.2 to 6.7 ms. None ran into the 100 ms, which leave
  room for a slower computer.
- No other piece of work was given in a run of 11 minutes (35,000 frames): the menu, a new game, the first film, the
  crawl out of the rocks and the way to the first wall. So it costs a start 12 to 13 ms and that play nothing. Later
  parts of the game were not counted.
- That run's sound was recorded from the first second. In the film and after it the spectrograms show voices where a run
  without the fix shows none, at the same moments of the film and of the same shape as in a run in which each start
  of a thread held the thread that asked for it for 30 ms. Nobody has listened to it.

**In a build without it**: in the main menu, Options, Audio and Languages, set Text Language to another language, confirm,
and set it back to English the same way. The game mounts its archives again, now with the list full, and a new game has
speech. It should hold only until the game is closed, since the archives are mounted anew at each start; a second start
after it was not tried.

## Not known

- How the game does in Chrome from main itself: the last run was on the same runtime and page, on the branch.
- How far it can be played. Nothing after the flood was seen.
- Whether two fires should show flames. A barrel with burning wood at the dig site's yard shows lit wood, sparks, light
  and a halo. Its flame is drawn: four small pictures of a flame, centred on the barrel's rim, so that the wood and the
  barrel hide them. The shaders' steps, the flame's textures and the depth were read back and are as expected. Screenshots
  of that barrel in three public walkthroughs (PlayStation 4 and PC, all from a distance) show the same: lit planks and
  nothing above them. A heap of rubble where Lara lands after the flood gives light and smoke, and its frame holds no
  flame: no public picture of that heap was found. The other fires seen have flames: candles, a lamp, burning soldiers,
  the explosions, and wrecks and piles in the flood, which look like those in the walkthroughs' pictures.
- Whether its pictures and its sound are those of the game on Windows: there is no oracle for it. A few places were
  compared by eye with public screenshots (the dig site's yard, the flood).
- Tessellation on: not tried. WebGPU has no hull and domain shaders.
- Direct3D 12 beyond the menu and the benchmark: see [below](#direct3d-12).
- How many shaders the archives hold, and how many of them translate: not counted.
- A computer with less than 16 GB, another GPU than the M1's, another browser than Chrome.
- A gamepad.
- Where the message about the display adapter comes from.

## Direct3D 12

The game has a second renderer, on Direct3D 12. The setting is `EnableDX12` in its registry key; Direct3D 11 stays the
recipe's. Since 2026-12-24 the second one draws in headless Chrome on the same M1: the logos, the menu, whose display page
says that DirectX 12 is on, and the whole of the game's benchmark. The runs were made on a branch.

- **The benchmark**, with the settings as found, by its own result screen: 3,834 frames, 24 a second on average. Direct3D
  11 had 3,556 and 23 with the same build right after it. One run each, so the two are level. Neither had a draw left out
  or a WebGPU error.
- **Its pictures.** One or more of each of the four scenes was compared by eye with Direct3D 11's from an earlier run of
  the benchmark, at nearly the same moment: no difference was seen but the moment's.
- **The story**, tried once, in Peru, where the player's plane has crashed: Continue loaded a save made on Direct3D 11. A
  rope was cut, the goal moved on, and the map and the camp's screen were drawn. The save the camp wrote was loaded by both
  renderers after it, with the same view. Standing at the camp it had 25 frames a second, Direct3D 11 the same there on
  an earlier build. That run of six minutes left no draw out and took 10.8 GB at the most.
- **What made it slower.** The first whole run had 16 a second. In the village the page was idle 53 % of the time, at 15
  frames a second where Direct3D 11 had 24. The game copies something to a read back heap once a frame, and the page
  waited there until the GPU was done. Now the fence after the list waits instead ([host.md](spec/host.md#rings)). The page
  also made about one bind group a draw, 2,300 a frame, as each draw's constants are at a new place. They are set by
  offsets now, as Direct3D 11's ([rendering.md](rendering.md#constants)).
- **What the first runs lacked** were rules of Direct3D 12's views: buffers' views that start anywhere, views of nothing,
  written views side by side, a level drawn from the one above ([host.md](spec/host.md),
  [shaders.md](spec/shaders.md#structured-and-raw-buffers-that-start-anywhere)). Before them 1.17 million draws were left
  out in 100 s.
- **What its start asked for** beyond the front end as it was: command signatures, `ClearUnorderedAccessViewUint`, the
  array slices of depth views, and the event for a changed memory budget. `ExecuteIndirect` is there too; the one frame
  looked at, 295, has none. The game finds no ray tracing, as the device says.
- **Six small shaders** for its swap chain are compiled from text at the start. A browser has no compiler for them, so the
  runs had compiled copies beside the exe ([images.md](images.md)). They come from the game's text and are not in the
  repository. Without them the picture does not reach the screen.

`tests/run.sh d3d12gfx` checks these rules on a program of our own, in headless Chrome.

Not known: the rest of the story on this renderer, a new game from its start and the fights among it. Its swap chain is made
with 1921x1081 pixels, where Direct3D 11's is 1920x1080: why was not looked into.
