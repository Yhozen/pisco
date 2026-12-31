# Super Hexagon (2026-12-27)

A 32-bit Windows game of 2012 (Terry Cavanagh; music by Chipzel), in the build Steam ships since 2022: SDL2, and FNA3D
on Direct3D 11. This page is its census, how it asks Steam whether it may run, what its libraries asked of the Windows
x86 runtime, and how they are tested without it. The game's files, lifted code, logs and pictures stay outside the
repository: this page holds names, counts, sizes and hashes only.

Where it stands: `pisco build` makes its image from the installed folder. Its `main` asks Steam whether it may run before
it makes a window, and `pisco` passes the question to the person's own Steam client ([below](#steam)). **With its yes it
plays**: on 2026-12-31, on a Windows 11 PC with an RTX 5080 Laptop, in Chrome, by scripted keys: the menu, the choice of a level, rounds
of Hexagon with the triangle turned and walls hit, the music, a record of 8:15 that is there after a restart. 60 frames a second, which is
the game's own pace, no WebGPU error and no draw left out; in Node, strict, no call without an answer. It has not been played by
hand. What it stands on is tested without it: a program of our own on the same libraries draws in Chrome what it draws under Wine, with
the game's own shaders too ([the stand-in](#the-stand-in)).

## The files

Steam's app 221640: 40 files, 22.7 MB. The recipe pins the ones it takes by one copy. No second copy was at
hand to compare it with. Its 22,708,311 bytes are the size a public list gives for Steam's Windows depot, 221641
(api.steamcmd.net, 2026-12-27).

| | |
|---|---|
| `SuperHexagon.exe` | PE32, 1,467,904 bytes, linked 2022-05-30, sha256 `72b0c26053c37edd3435def461e9027cd6ffad12032db2fd0b32c256fdbee6b9`. No section of a copy protection. FNA3D, MojoShader and FAudio are inside it |
| `SDL2.dll` | 2,041,856 bytes, sha256 `d78456c65b1e8bad7e17ce96ebf9de30bcd6c40ee753a069ee12b1521375d3e5`: SDL's own build of 2.0.22, the same bytes |
| `steam_api.dll` | 106,920 bytes, sha256 `0aa533ac3ab500992d9c21905c8194afe7695dd893ed2512033089d5165bcfe9` |
| `data/shader.fxb` | one Direct3D 9 effect, 1,208 bytes: a technique of two passes, `Color` and `Font`, sha256 `0a3a44a6cbb2f7934c4c29e9c4cb03b51868e1f02200d398ab027075781e9b25` |
| Imports of the exe | 280: SDL2 121, the Universal C runtime 63, MSVCP140 40, KERNEL32 29, VCRUNTIME140 16, steam_api 9, SHELL32 1, USER32 1 |
| Lifted | 5 images (the exe, SDL2 and Microsoft's three), 27,773 functions, 1,559,121 distinct instructions. `steam_api.dll` is the library `steam`'s |
| Imports of the five | 831: 607 the base's, 9 the library `steam`'s, 171 lifted with the app, `_iob` (a variable of `msvcrt.dll`, which the runtime has), 43 not implemented. `pisco build` says 121 and 94: it takes `_iob` and the 50 of Microsoft's two C++ DLLs, which are not beside the exe, for missing |
| `app.wasm` | 28.2 MB; the image took 10 minutes on 4 cores |

Of the 43, the exe asks for one, `_except1`, which its maths calls for a floating-point error. SDL2 asks for six (shaped
windows, the list of processes), the C++ runtime for nine (a thread pool's timers, links) and the HLSL compiler for 27.
`_except_handler4_common` of `msvcrt.dll` is one of those: a `__try` in the compiler that catches something has no handler.
These are the counts of this port. Two of SDL2's six, `CreateRectRgn` and `CombineRgn`, came later with
[SteamWorld Dig](steamworld-dig.md).

It loads three DLLs by name: `d3d11.dll` and `dxgi.dll`, which are the runtime's (the library `d3d11`), and Microsoft's
HLSL compiler, `d3dcompiler_47.dll`. FNA3D turns the effect into HLSL while the game runs and compiles it, so the
compiler is lifted with the game. It is a part of Windows and not in the game's folder, so the person gives the 32-bit one
of a Windows PC. The counts above are with the one of sha256
`2ad0d4987fc4624566b190e747c9d95038443956ed816abfd1e2d389b5ec0851`; another version has others. `msvcp140.dll` and `vcruntime140.dll` come from Microsoft's redistributable, which the recipe fetches.

## Steam

`main` calls `SteamAPI_Init` first. When that fails it calls `SteamAPI_RestartAppIfNecessary(221640)`. When that says no, it
shows a message box that says so, and returns -1; when it says yes, it returns at once. No window
has been made by then. Under Wine with no Steam, with the game's own `steam_api.dll` and the `steam_appid.txt` of this
copy beside it, the message box comes up, and nothing after it.

On PISCO the library `steam` answers for the DLL ([spec/platforms/windows.md](spec/platforms/windows.md#steam)): it asks the
Steam client signed in on the same computer, and only its yes starts the game ([research/steam.md](research/steam.md#a-game-that-asks-steam)).
On a computer with no Steam it is asked twice, for each of the two calls, and the game ends at once with no box (status 0):

```
pisco: Steam: app 221640: no: no Steam client is installed for this user
```

The game has an older SDK than Shadow Warrior's: a function for each interface, and `SteamUser017`, `SteamFriends014`,
`STEAMUSERSTATS_INTERFACE_VERSION011` and `STEAMREMOTESTORAGE_INTERFACE_VERSION012` by its DLL. It asks for the names of
players, two achievement calls, the leaderboards (find, download, read, upload) and whether Steam's cloud is on; with it on,
three calls for files. After a yes all of these answer as offline: no name, no leaderboard, no cloud.

## What it asked for

The game, SDL2 and the HLSL compiler import things few 32-bit apps had asked for, or none:

- **SDL2's start**: what Shadow Warrior Classic Redux ([shadow-warrior.md](shadow-warrior.md)) and VVVVVV
  ([vvvvvv.md](vvvvvv.md)) asked for too, and what its message box does: a text's extent and `DrawText`, as in POSTAL
  ([postal.md](postal.md)). `fixtures/desktop32` has them, as Wine answers.
- **A message box of a dialog's template** (`DialogBoxIndirectParam`), which is how SDL shows one. Its texts are printed, as
  `MessageBox`'s are, and the app is told that no dialog was made.
- **`d3d11.dll` by `LoadLibrary`** in a 32-bit app whose recipe has the library
  ([spec/platforms/windows.md](spec/platforms/windows.md#direct3d-11-and-dxgi)).
- **`msvcrt.dll`'s**, for the HLSL compiler: `_ftol2`, the `_s` ones that write text, the wide ones.
- **The lifter: a number that looks like an address.** A DLL that is moved has its pointers relocated. `SDL2.dll` goes to
  `0x800000`, where tables of small numbers hold words that look like addresses of its code. The lifter took them for
  pointers: 147 functions of the game's images were none, and five of SDL2's were missing, each read over by a false one
  that began a byte before it. Now a word is a pointer into a moved image only where a relocation says so
  ([how-it-works.md](how-it-works.md)).

## The stand-in

`fixtures/fna3d` is a program of our own on SDL 2.0.22, whose DLL is the game's byte for byte, and FNA3D 22.06, near the version the game has inside it. It opens a window and a sound
device, makes FNA3D's Direct3D 11 device, loads an effect, and draws a hexagon for 60 frames: six triangles in six
colours, every other one reading a half-bright texel. It then reads seven pixels back, one of each triangle and one
beside them. Its libraries are fetched from their publishers, each checked. With FNA's own `SpriteEffect.fxb`
it prints under Wine what `fixtures/fna3d/expected.txt` holds.

`D3DCOMPILER32=<d3dcompiler_47.dll> tests/run.sh fna3d`, strict:

| Part | |
|---|---|
| `--box` in Node | SDL's message box: its title and text are said |
| Node, no GPU | 60 frames to its end, and the sound device asks for sound |
| headless Chrome on SwiftShader | the seven pixels are Wine's |

By hand, with the game's `shader.fxb` in place of FNA's effect (`fna3d.exe shader.fxb 0` and `1`): both of its passes give
Wine's pixels in Chrome, strict, with no WebGPU error. The two passes and FNA's effect treat the half-bright texel in three
different ways, so the three lists of pixels differ.

## Running it

```sh
target/release/pisco build recipes/super-hexagon --input hlsl=<folder of d3dcompiler_47.dll>   # the game from Steam's library
SW_STRICT=1 target/release/pisco run out/images/super-hexagon   # draws nothing: the first function without an answer names itself
target/release/pisco open out/images/super-hexagon              # in the browser, to see and play it
```

Steam has to run, signed in, on the same computer: Windows, Linux, or a Mac, where asking it has not been tried yet. One from
Flatpak or Snap is not found, and the answer is then no. `pisco run` is the Node host: it draws nothing. `pisco open`
needs a browser with WebGPU; a click on the page gives it the keyboard.

Steam has the game in three versions: Windows (depot 221641), Mac (221642) and Linux (221643). The recipe takes the
Windows one. On Linux, Steam installs the Linux version. The Windows files come with `download_depot 221640 221641
3466647956312300491` in Steam's console, or with a Proton version chosen for the game (Properties, Compatibility). We
have tried neither. The numbers are from a public list of Steam's apps (api.steamcmd.net, 2026-12-27); that our copy is
this manifest's is told from its size only.
