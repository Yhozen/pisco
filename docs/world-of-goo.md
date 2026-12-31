# World of Goo (2026-12-25)

A 64-bit Windows game on SDL2 and OpenGL: World of Goo (2D BOY, 2008), the build Steam gives today (app 22000, depot 22001).
It is the first 64-bit OpenGL program PISCO was made ready for. This page says what the game is made of, what it asked of
PISCO, what was measured, and what is not known.

**Its first level plays**, with the owner's own copy and the Steam client running on the same computer (2026-12-31, a PC with an RTX 5080 Laptop,
Chrome): the title, a new player, the first chapter's map, and the level "Going Up", built to its pipe with the mouse by a script and finished.
The player and the finished level were there after a new start. Nobody has played it by hand yet, and no other level was tried.
Without Steam's yes ([below](#its-steam-check)) the game ends before it opens a window.

The game's files, shaders and disassembly stay outside the repository: this page holds names, counts and sizes only.

## Try it

These commands were run on Windows 11's Linux (WSL), with the game installed by Steam on Windows and a `pisco-steam.exe` beside `pisco`
([why](research/steam.md)). In a clone on a computer without Steam, both the
run and the page end with Steam's no.

**The files.** The recipe takes the Windows version. On a Mac or on Linux Steam installs the game's own version for that system, in a folder
of the same name. `pisco` passes over that one, and says the line that has Steam's console (`steam://open/console`) download the Windows one:

```
download_depot 22000 22001 1462139760387439166
```

It then finds the downloaded folder itself, beside an installed version too (tried with folders laid out as Steam's, not with Steam).
Below Steam's folder that should be in `ubuntu12_32/steamapps/content/` on Linux and in
`Steam.AppBundle/Steam/Contents/MacOS/steamapps/content/` on a Mac (not checked on either).

On Linux there is another way: choose a Proton version for the game in Steam (Properties, Compatibility), and Steam installs the Windows
version. We have not tried it.

**The commands**, with Steam running and signed in to an account that has the game, in a clone of this repository (Rust and Node 24, as the
[README](../README.md) says). No file outside Steam's folder is needed:

```sh
tools/setup-toolchain.sh wasi
cargo build --release -p pisco -p pisco-lifter
target/release/pisco steam                          # world-of-goo's line says what Steam has here
target/release/pisco build recipes/world-of-goo     # finds the folder itself
SW_STRICT=1 SW_EXIT_FRAMES=600 target/release/pisco run out/images/world-of-goo    # in Node, unseen: 600 pictures, or the first call not answered
target/release/pisco open out/images/world-of-goo   # in Chrome: to see it and play
```

A folder elsewhere: `--input "game=<the folder that holds Win64 and game>"`.

## The files

2,920 files, 253 MB: `Win64` with the programs, `game` with the pictures, sounds and levels.

| File | Size | What | Choice |
|---|---|---|---|
| `WorldOfGoo.exe` | 3,653,120 | the game: 64-bit, MSVC with its C runtime inside, not packed or wrapped | lifted |
| `SDL2.dll` | 1,331,712 | SDL 2.0.9, built with mingw | lifted |
| `SDL2_mixer.dll` | 123,904 | the sound | lifted |
| `libogg-0.dll`, `libvorbis-0.dll`, `libvorbisfile-3.dll` | 52,224, 251,904, 69,632 | Ogg Vorbis, which every sound of the game is; SDL2_mixer loads them | lifted, loaded on demand |
| `steam_api64.dll` | 319,584 | Valve's | the runtime's library `steam` answers for it |

## The recipe

[recipes/world-of-goo](../recipes/world-of-goo/recipe.toml): the folder of Steam's Windows version, pinned by its tree digest, the
base `windows-x64` with the libraries `opengl32` and `steam`, and the three Vorbis DLLs under `[code] load`. No quirk, no registry value.
The Steam app beside the digest, 22000, is the one the local Steam client is asked about.
The digest is of one download of the depot (2026-12-25). Its 253,396,141 bytes are the size Steam's public list gives for the depot's manifest
1462139760387439166 (api.steamcmd.net, 2026-12-27), so the recipe names that one. A folder that Steam itself installed on Windows has the
same digest (2026-12-31).

## The lift

| | |
|---|---|
| functions | 11,795 in 6 images, 1,019,236 instructions |
| imports | 814, of which 164 are between the images |
| jump tables | 220 recovered; 214 `jmp reg` left as indirect calls |
| instructions not lifted | none |
| the module | 16.0 MB of wasm |
| the build | 4 min 37 s on four cores; 4 min 29 s with six jobs on the PC above |

## How it draws

OpenGL 2.1 through SDL2 and glad. One GLSL 1.20 program (a texture times a colour), vertices from the program's memory,
RGBA textures of one level, one framebuffer object with a 16-bit depth buffer, `glDrawArrays`. No buffer objects, no
fixed-function calls.

The 64-bit runtime had no OpenGL. The 32-bit one (`rt/windows-x86/opengl32.c`) then was the fixed-function pipeline and ARB
programs of two id Tech engines, which this game uses nothing of, so the 64-bit one is new:

- `rt/windows-x64/opengl32.c`: contexts, shaders and programs, attributes from memory or buffer objects, textures of 8-bit formats with mipmaps,
  framebuffer objects, blending, the depth test, culling, the scissor, `glReadPixels`, on the same GPU records as Direct3D 9's. What is not
  there (a draw without a program, the stencil test, other texture targets) is said once in the log and stops a strict run.
- `rt/windows-x64/gl_glsl.c`: GLSL 1.10 and 1.20 to WGSL, when a program is linked. A text it does not take is refused with its line.
- A window has a DC of its own, and pixel formats, when the recipe names the library.

## What else it asked

- **The recompiler**, in 64-bit code: `pushfq` and `popfq` (SDL2 looks for CPUID with them the first time it converts sound), `fsin` and
  `fcos` (mingw's `sin` and `cos`, libvorbis' tables), `rcl` and `rcr` (the exe's `powf`). 32-bit code had them.
- **WASAPI** with `AUDCLNT_STREAMFLAGS_RATEADJUST`: SDL2 plays 44.1 kHz so.
- **hid.dll** with every function SDL2's joystick code looks up: without one of them `SDL_Init` failed.
- **Its folder**: SDL2 looks for the program's path with `psapi.dll` loaded by name. While that load failed the game said "Could not find game data".
- **Exceptions**: the exe has its own `setjmp` and `longjmp` inside, and frames whose unwind records are chained. The recompiler now knows such a
  `setjmp` by what it stores, and `RtlUnwindEx` goes to the place in the jump buffer (`tests/run.sh longjmp64`).
- 45 functions of user32, gdi32, kernel32, imm32, setupapi, shell32 and winmm, most of which say that a thing is not there.

## Its Steam check

At its start the exe asks `SteamAPI_RestartAppIfNecessary(22000)` and ends with exit status 1 when Steam is to start it again. Then it
starts Steam's API, and ends with a "Steam error" and the same status when that fails. Valve's own DLL, run as shipped, finds no Steam client from inside PISCO, whether one is running or not.

So the runtime answers for the DLL (the library `steam`, `rt/windows-x64/steam.c`), by the rule of
[research/steam.md](research/steam.md#a-game-that-asks-steam): the Steam client running on the computer is asked whether it
accepts its account for app 22000, and only its yes is one. Both calls ask, each for
itself. Without Steam, or on a web site, the game ends at the first, with no message of its own: PISCO's log says why.

After a yes the game is told it is offline: no achievements, no statistics, no text field of a Steam Deck. It uses four of Steam's interfaces
(`ISteamUser`, `ISteamUtils`, `ISteamUserStats`, `ISteamApps`), 17 methods in all, read from its code. The language it asks
`ISteamApps` for is always English.

## What was measured

- In Chrome on the graphics card, 1920x1080: 59.8 and 61.6 frames a second over two films of 75 and 98 seconds, from the title through the level.
  No WebGPU error, no draw left out. The films have the game's sound; it was not compared with Windows' own.
- In Chrome with no graphics card (SwiftShader): the same pictures to the eye, at about 26 frames a second.
- The save: `pers3.dat` in the user's local app data, 43 bytes with a new player, 125 to 147 after the level. After closing Chrome and starting
  again, the player is in the list and the map has the next level open.
- In Node, strict: the session `recipes/world-of-goo/sessions/going-up.json` plays the same from a first start, on the host's clock: 7,164
  frames, 1,155,256 draws, none of the GPU's records inconsistent, exit status 0, and a save with the level in it. It needs the host's clock: under
  `SW_CLOCK` the loading screen takes longer in the game's time, and the session's clicks come too early.
- On a computer without Steam: PISCO says that app 22000 was not accepted and the game ends with exit status 1, no function missing on the way there.
- The library `steam`, on a program of our own with the calls this game makes (`tests/run.sh steam64`): the lines after a no, and after a
  stand-in's yes to app 1, which is no game. No stand-in was used with this game.
- SDL2, SDL2_mixer and the Vorbis DLLs of the game, driven by a small program of ours in the place of the exe, in Node and in
  headless Chrome (SwiftShader): the window, an OpenGL 2.1 context, the swap interval, 90 frames shown, full screen and back,
  and a music file of the game played. In Node on the host's clock the recorded sound has no gap, and three pieces of it match
  FFmpeg's decode of the file at a correlation of 0.99998 or more, at the same level.
- The game's two shaders translate, and naga accepts the WGSL.
- OpenGL, on a program of our own (`tests/run.sh opengl64`): 55 lines of pixels and states in two scenes, worked out by hand, and
  seen in Chrome (SwiftShader). At `scale=2` two of them differ, as they should: lines and points are thinner there, and a small
  rectangle reads a finer level of its texture.

## Not known

- Everything past the first level: the other levels and chapters, the films between them, the end.
- How it plays by hand, and in other browsers.
- Whether its pictures and sound are Windows' own to the pixel and the sample: they were looked at and listened for, not compared.
- Two COM classes it asks for are not here (`CoCreateInstance` says so in the log). Nothing was seen missing for it.
