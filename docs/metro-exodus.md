# Metro Exodus (2026-12-29)

A 64-bit Windows game of 2019 by 4A Games, on Direct3D 11, 12 or Vulkan; here on Direct3D 11. GOG's build 1.0.8.39, linked by
Visual Studio 2017 (14.16). This is a first iteration: it starts, shows its videos and its menu, begins a new game and plays
the opening of its first level in Chrome on a real GPU. The game's files and its disassembly stay outside the repository.

## What works, and what does not

- **Runs:** the videos, the menu in 3D, a new game, the flight over Moscow and the first steps after it. The keyboard and the
  mouse are DirectInput 8's.
- **Not drawn:** tessellation (WebGPU has no hull or domain stage; the game asks once and goes on without). No ray tracing and no
  DLSS: they are Direct3D 12's.
- **Not known:** how far it can be played. Nobody has played past the opening. Nothing was compared with a picture from Windows.
- **Wrong:** the menu comes up in Ukrainian. The game chooses English at its start, from `user.cfg` and from our Galaxy's answer.
  When the menu loads, it sets Ukrainian itself, as a check of its own has not been passed; the same check also refuses to sell
  some resources. What it checks is not known (2026-12-29). It may be the game's protection of its copies: PISCO does not set its
  result by hand. It is not our Galaxy: with the game's own `Galaxy64.dll` the menu is Ukrainian too
  ([below](#with-gogs-own-galaxy64dll)). Next: the game from GOG's offline installer, and which language its menu has on Windows.
- **The image** was not made by `pisco build` yet: what ran is the module of `tools/build-app.sh` beside an installed copy.
- GOG Galaxy answers as on a PC without its client: nobody is signed in, and no download is said to be owned.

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
highest quality level (`r_quality_level 4`), 1920x1080, no vertical sync. Chrome on Windows 11, RTX 5080 Laptop, Core Ultra 9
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

## Building it

```sh
RECIPE=recipes/metro-exodus/recipe.toml WIDTH=wasm64 SPLIT=48 OPT="-O2 -mllvm -enable-gvn-memdep=false" \
  LOAD="$P/AnselSDK64.dll=AnselSDK64.dll $P/BugTrap.dll=BugTrap.dll $P/NvHairWorksDx11.win64.dll=NvHairWorksDx11.win64.dll" \
  tools/build-app.sh $P/MetroExodus.exe out/metro/wasm        # P: the installed game; about 105 s with 20 jobs
```

The record is found as `shaders/pipelines.txt` beside the exe, where `pisco build` puts it.
