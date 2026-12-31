# Duke Nukem 3D: Megaton Edition, its own engine (2026-12-25)

Megaton (2013, Steam app 225140) is the 1996 game on a newer engine: `bin/duke3d.exe`, a 32-bit Windows program with
OpenGL, SDL 2.0.3, libRocket for its menus, Vorbis and DirectSound. This page is about that program, on
`base/windows-x86:1`.

**It plays, with its owner's Steam:** on 2026-12-31, on a Windows 11 PC with an RTX 5080 Laptop, in Chrome, by scripted keys: its two
films, its menus, the first level of L.A. Meltdown walked and shot in, a game saved, the page loaded again and the game
gone on with. 84 to 89 frames a second at 1024x768, no WebGPU error and no draw left out. Without Steam's yes it stops where the
game itself stops. It has not been played by hand.

## Build

```sh
target/release/pisco build recipes/duke-nukem-3d-megaton         # finds the game in your Steam library
SW_STRICT=1 target/release/pisco run out/images/duke-nukem-3d-megaton   # draws nothing: the first call without an answer names itself
target/release/pisco open out/images/duke-nukem-3d-megaton       # in the browser, to see and play it
```

- The inputs are the two parts Steam ships: `data`, depot 225141, the game's folder with `gameroot` in it, and `engine`, depot
  225142, its folder `bin` for Windows. By hand: `--input data=<the game's folder> --input engine=<the game's folder>/bin`. On Linux and
  a Mac Steam installs `gameroot` with that system's own program; `pisco` then names the line for Steam's console that
  fetches the other part. 1,492 files are taken, each by its name, and pinned: the program
  and ten DLLs of `bin`, and 1,481 files of `gameroot`, 371 MB. The engine writes saves and settings into `gameroot`, and
  those stay out. The recipe says there that the files are Steam's app 225140, and that is the app the Steam client is asked
  about ([spec/recipe.md](spec/recipe.md#a-game-that-asks-steam)).
- `steam_api.dll` is in the image and is not run: the library `steam` answers for it, and reads in it which versions of
  Steam's interfaces the game was built for ([spec/platforms/windows.md](spec/platforms/windows.md#steam)).
- Left out: `steam_appid.txt`; the crash reporter's sender, `CrashRptProbe1402.dll`, its texts and `dbghelp.dll`; the level
  editor with its `names.h`; `cmdtool`, which uploads to the Workshop; `SDL2_mixer.dll` and `libwinpthread-1.dll`, which nothing placed
  imports; the debug symbols; DOSBox and `gameroot/classic`, which is the DOS game.
- The two folders are placed as Steam has them, and the program starts as Steam starts it: `bin\duke3d.exe`, with
  `gameroot` as its current folder.

## Steam

`main` installs the crash handler and then calls `SteamAPI_Init`. When that says no it shows "Could not initialize Steam.
Please check that your Steam client is up and running." and returns. No window of the engine, no file of the game and no
sound comes before it, so nothing of the engine runs without a yes.

The DLL is of an SDK of 2014: a function for each interface, and older tables than the ones Shadow Warrior Classic Redux
uses. `rt/windows-x86/steam.c` has both. The places of the methods were read in the program and set against Proton's
`lsteamclient`: all 51 it calls are where the program calls them. After a yes the game is offline, as every game is here:
no achievements, no cloud, no Workshop, no lobbies. Single player is what is left.

Run here on 2026-12-27, on a Linux computer without Steam (`pisco run`, the program as Steam ships it). The lines about
Steam, without the crash handler's:

```
pisco: Steam: app 225140: no: no Steam client is installed for this user
pisco: steam_api: the game was told that Steam did not start: only a yes of the Steam client on this computer starts it
pisco: message box: Could not initialize Steam. Please check that your Steam client is up and running.
```

and it ends with -1, as its `main` does.

## What it took to get there

- **A function the lifter had lost.** `RocketCore.dll` and `RocketControls.dll` carry Intel's `memcpy`, whose jump table of
  nine entries has its code right after it. What followed the table was taken for data, and one of the functions there runs
  before `main`. The lifter ends such a table where its relocations end now (changelog 81).
- **`CharNextW`**, for the crash handler. It then says that its sender is not there, and the game goes on.

- **The processor's caches.** `RocketCore.dll` copies with the `memcpy` of Intel's compiler, which asks the processor for the
  size of its cache (`cpuid`, leaf 0x80000006) and takes a copy that is larger for a big one. Our processor said that it knew the
  leaf and gave 0, so a text of 100 bytes was a big one, and the copy jumped by a table past its end, right after the engine
  had its window. `cpuid` tells the caches now, the ones Windows' own functions tell of (`tests/run.sh win64api`).

## What the engine stands on

No stand-in is used for a real game, so before a run after a yes only this could be tried:

- **SDL.** A program of ours drives the game's own `SDL2.dll` in the order the engine does: start, desktop mode, controllers,
  a window with OpenGL, the mouse held, 30 frames, full screen and back. Under Wine 11.22 it goes to its end. Here it ended at
  its first call, "No displays available". With what Shadow Warrior Classic Redux and VVVVVV brought to `base/windows-x86`
  it goes to its end in Node, strict, with a null GPU. Its controllers start with the
  library `dinput8`, and DirectInput has none. XInput, by which SDL finds the host's gamepad, was not tried with one.
- **OpenGL.** The program names 69 functions, 38 of them imported. All are there. It asks for no shader. Its
  pictures look right in the menus and the first level; they were not set beside the original's.

## Not done

- Played by hand, and past the first level's roof.
- Its pictures and sound beside the original's.
- The game plays no demo behind its menu: it says that `demo1.dmo` is "of an incompatible version (117)", then an empty
  "Quit message", and goes on. Whether the original says so too was not looked at.
