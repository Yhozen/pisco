# SteamWorld Dig (2026-12-25)

The Windows version of SteamWorld Dig (Image & Form, 2013), as Steam ships it: 32-bit, version 1.10b, on
`base/windows-x86:1`. It draws with OpenGL 2: shaders in GLSL, into textures. It starts,
plays its first mine to the pickaxe and digs, in Chrome, also on a graphics card, with its sound checked in Node. Nobody
has played it by hand yet. The game's files, logs and screenshots stay outside the repository: this page holds names and counts
only.

## Build

```sh
target/release/pisco build recipes/steamworld-dig --input game="<Steam>/steamapps/common/SteamWorld Dig"   # Windows' Steam: on Linux or a Mac see below
target/release/pisco run out/images/steamworld-dig
target/release/pisco open out/images/steamworld-dig
```

- **The game** is the installed folder, all of it, pinned by the digest of its files. Another version is refused: the
  recipe was checked with this one only. A game Steam has installed here is found without `--input game=`.
- **Microsoft's `msvcp100.dll` and `msvcr100.dll`** (Visual C++ 2010, 32-bit) are lifted with it. Steam installs them
  apart from the game, so the recipe takes them from Microsoft's redistributable, which `pisco` asks to fetch (9 MB).
- The image is 108 MB: 81 MB are the game's files, 26 MB the module.

### From Steam, and on a computer that has it

Steam has the game in three versions: Windows (depot 252411), Mac (252412) and Linux (252413). The recipe takes the
Windows one. On Windows, Steam's folder is `steamapps/common/SteamWorld Dig`. On Linux and a Mac, Steam installs its own
version there, which the recipe refuses. The Windows files come with this line in Steam's console (`steam://open/console`):

```
download_depot 252410 252411 826112832252820148
```

`pisco steam` says which folder it found. We have not tried the console. The numbers are from a public list of Steam's
apps (api.steamcmd.net, 2026-12-27). The folder that Steam on Windows installed on 2026-12-30 has the digest the recipe
pins, and the image was built from it.

```sh
target/release/pisco steam                                       # the folder it takes the game from, and why
target/release/pisco build recipes/steamworld-dig
SW_STRICT=1 target/release/pisco run out/images/steamworld-dig   # draws nothing: the first function without an answer names itself
target/release/pisco open out/images/steamworld-dig              # in the browser, to see and play it
```

Steam is needed for the files only. It does not have to run when the game does.

## The program

| | |
|---|---|
| `SteamWorldDig.exe` | 3,138,560 bytes, Visual C++ 2010, linked in September 2014, sha256 `cd180f99...69e5e54e`; 692,023 instructions |
| Beside it | `SDL2.dll` (the window, the keyboard, the pads), `OpenAL32.dll` (OpenAL Soft: the sound), `steam_api.dll` |
| Lifted | 36,434 functions of six images, 1.29 million instructions; 283 instructions are not lifted (none was reached) |
| Data | `BundlePC`: 73 MB of PNG, OGG, WAV, XML and text, and 11 GLSL shaders |

The game asks for OpenGL 2.1 through GLEW, and does not start without framebuffer objects. It has no Direct3D path.
[`[quirks] opengl = "2.1"`](spec/recipe.md) says so: without it the base answers 1.1, as the earlier games were
measured with.

**Steam** is not there, and nothing here says it is: `steam_api.dll` finds no client, `SteamAPI_Init` fails, and the
game goes on by itself. Nobody is signed in; there are no achievements and no leaderboards.

## What was missing

- **OpenGL 2.1** ([the platform's page](spec/platforms/windows.md#opengl)): GLSL as WGSL (`gl_glsl.c`), programs,
  uniforms and attributes, framebuffer objects, blend equations, generated levels, and texels packed in 16 and 32
  bits. The game links 7 programs. A frame of its first mine is 43 draws in 9 passes, 8 of them into textures or back
  from one: its light and its bloom.
- **What SDL 2 asks of Windows**: nearly all of it came with [Shadow Warrior Classic Redux](shadow-warrior.md) and
  [VVVVVV](vvvvvv.md). New are regions (`CreateRectRgn`, `CombineRgn`), `GetClassInfoA`, `PostThreadMessageA` and
  `CreateNamedPipeA`, which makes no pipe. `SetWindowRgn` takes the region it is given, as Windows does: before, each
  one stayed. `tests/run.sh win32sdl` calls each; Wine prints the same, but that it makes the pipe.
- **The picture's shape**: the game takes the desktop's size, and the base's desktop is 4:3. The recipe writes the
  game's own setting (`Screen.FullscreenSize`, 1280x720) into its settings file. A size chosen in the game stays. The
  32-bit base's list of display modes has no 1280x720, and the picture that is shown is 1280x960: the intro has bars above
  and below, the mine fills it.

### Four functions the lifter did not find

The game stopped in its first mine at a function that was not lifted. The lifter finds functions called through a
table by reading the bytes at the address: if they do not decode as code, there is no function. This one ends in a
call that does not return, and its switch's table is right behind the call. The table's bytes were read as code, and
the function was turned down.

`LIFTER_DEBUG=1` lists the addresses turned down. Of those in the six images, four were functions: three of the game's
(`0x4aaa00`, `0x4e8e60`, `0x50e180`), and `_except_handler4` in `msvcr100.dll`, behind a text. The recipe named them at
first. The lifter finds all four by itself now ([its change](../changelog/2026-12-25-81-functions-behind-jump-tables.md)),
and the recipe names none.

## Checked

- **In headless Chrome** (WebGPU on SwiftShader), strict: the menu, the options, the intro, a new game, the pause menu,
  and the session `first-mine.json`: the first dialogues, over the platforms, the pickaxe taken, two blocks dug. No
  WebGPU error and no draw left out. Each step was read from its picture: a session of keys ends with status 0
  wherever the player got to, and the first one written had fallen off a platform.
- **In Node**, strict, on the host's clock and with no GPU: a new game into the mine, walking and jumping, every record
  consistent and no call unanswered. In the mine it makes about 240 frames a second on 4 cores, so the game's own code
  takes about 4 ms of a frame. *Exit* in the menu ends the program with status 0.
- **The speed in Chrome** here is 5 to 6 frames a second at 1280x720 and 15 to 17 at 640x360: a graphics card done in
  software.
- **On a graphics card** (RTX 5080 Laptop, Windows' Chrome, 1280x960, strict, on the real clock, 2026-12-30): the same
  session to its end, 240 frames a second in the mine, which is that display's own rate. 1,016,332 draws in 23,379
  frames, 16 shader modules, 16 pipelines, none left out, no WebGPU error. In its pictures the player has the pickaxe, and
  the two blocks before him are gone.
- **Further, and a saved game** (the same card and day, keys sent step by step with `tools/steer.mjs` and each picture looked
  at): from the pickaxe back to the girl, down through the earth to a lever, out of the first mine into the big one
  (Archaea), and up its ladder to the town. There the game writes `savegame_0.dat`. With the page loaded anew the menu has
  that game (slot A, 8 minutes, 2 m), and *Play* goes on in the town with the pickaxe.
- **Against Wine** 11.22 (Mesa's software OpenGL, 1280x720), the same line of the first dialogue: 95.2 % of the values
  within 2 of 255, 2.2 % more than 8 apart. All of those are what moves: the speaker breathes, the lamps flicker.
- **Sound**: the menu's music, recorded from the mixer in Node, is the game's `menu.ogg` in every second of it
  (correlation 0.98 to 0.999), with no gap over 23 s.
- **OpenGL by itself**: `tests/run.sh opengl` draws with each new part in a program of our own and reads the pixels
  back; `tests/run.sh glglsl32` translates shaders of our own, and any given to `tests/gfx/gl-glsl-x86.sh`. The game's 11
  shaders pass it.

The recipe has two sessions, `menu.json` and `first-mine.json`. The second is for `SW_CLOCK=33333`: its jumps are timed
for 30 frames a second, and it took 12 minutes here:

```sh
SW_STRICT=1 SW_CLOCK=33333 target/release/pisco run out/images/steamworld-dig --chrome --session recipes/steamworld-dig/sessions/first-mine.json
```

In Node a virtual clock runs ahead of the thread that loads the level, and in Chrome on a graphics card it does too: there
the session ended after 4 seconds, with status 0, in the intro. The host's clock (no `SW_CLOCK`) is the one to use in both.
The jumps, timed for 30 frames a second, came out right at 240 in the one run of it; the same keys sent from outside the page
(`tools/steer.mjs`) once missed a platform.

## Not done

- Played by a person, and past the first steps in the town: its shops and the bosses. No session of the recipe gets past
  the first mine. In it the game writes no saved game (under Wine neither).
- **A gamepad.** The base has one since [VVVVVV](vvvvvv.md), and the game knows many. The two were not tried together.
- Sound in Chrome was not recorded; in Node only the menu's music was compared.
