# Shadow Warrior Classic Redux (2026-12-25)

General Arcade's edition of 3D Realms' Shadow Warrior (1997), given out by Devolver Digital in 2013: the Build engine
drawn with OpenGL, in a 32-bit Windows program. Steam sells it. It is the first game here that asks Steam at its start
whether it may run, and the reason for that rule ([research/steam.md](research/steam.md#a-game-that-asks-steam)).

The recipe is `recipes/shadow-warrior-classic-redux`, on `base/windows-x86:1` with `dsound`, `opengl32` and `steam`.
The game's files, logs and pictures stay outside the repository: this page holds names and counts only.

## Where it stands

- **It builds** from the folder Steam installs, with Microsoft's two C++ runtimes.
- **It starts**, strict, in Node: its crash reporter, both C++ runtimes and its log, up to its question to Steam.
  On a computer with no Steam it says that Steam did not start, and ends.
- **Past the question it goes as far as its first film.** On its owner's computer, with Steam signed in, it was accepted,
  read its data, set 1024x768 and stopped at an instruction the lifter did not have
  ([below](#past-steams-question-2026-12-25)). No menu and no level was seen yet.

A run past the question is its owner's: no stand-in's yes is used with the game, not even to test. So what comes after is
tried first with programs of ours that call what the game imports, listed [below](#checked-without-the-game).

## Play it

```sh
pisco install shadow-warrior-classic-redux    # finds the game in your Steam library; fetches Microsoft's runtimes
pisco open shadow-warrior-classic-redux       # with Steam running and signed in
```

A folder elsewhere: `--input game=<the folder with bin/ and gameroot/>`. Steam does not install the Windows version on a
Mac, nor on Linux without Steam Play; its console can download it
([spec/recipe.md](spec/recipe.md#steam): app 225160, depots 225161 and 225162).

## The files

Steam's build 16799383 (December 2024), version 1.1.9.

| File | Size | What it is |
|---|---|---|
| `bin/sw.exe` | 2,220,032 | the game: PE32, Visual C++ 14.29, not packed; sha256 `4c04867e...d8011d0` |
| `bin/SDL2.dll` | 779,776 | SDL 2.0.4: the window, the input, the OpenGL context |
| `bin/RocketCore.dll`, `RocketControls.dll`, `RocketDebugger.dll` | 930,304, 233,472, 190,976 | libRocket, which draws the menus |
| `bin/libvorbisfile.dll`, `libvorbis.dll`, `libogg.dll` | | the music (Ogg Vorbis) |
| `bin/CrashRpt1402.dll` | 147,968 | a crash reporter. Its sender (`CrashSender1402.exe`) is not in the image, so no report leaves the computer |
| `bin/steam_api.dll` | 266,336 | Steam's API: not lifted, the library `steam` answers for it |
| `bin/msvcr100.dll`, `msvcp100.dll` | | Visual C++ 2010's runtime, for the Vorbis libraries |
| `gameroot/SW.GRP`, `stuff.dat`, `data/`, `tiles/`, `hires/`, `maps/`, `addons/`, `video/` | | the 1997 game's data, the Redux art, the two add-ons |
| `gameroot/classic/`, `launcher/`, `bin/build.exe`, `bin/sw.pdb` | | the 1997 game in a DOSBox, Steam's launcher, the level editor, the debug symbols: left out |

The game writes its settings, log and saves into `gameroot/`, so the recipe names the files it takes, and its hash
is of those alone: what is written beside them does not change the input, a file added to one of the folders does.
Visual C++ 2013's runtime (libRocket's and CrashRpt's) and 2015's (the game's) are not in the folder, because Steam
installs them apart. The recipe takes them out of Microsoft's own installers, each named by its sha256.

## The first run (2026-12-25)

- **Built:** 85 objects, a module of 25.2 MB, the game's layer 166.8 MB.
- **Steam's question** comes before the game opens a window or reads its data. With no Steam installed the log says
  `Steam: app 225160: no: no Steam client is installed for this user`, and the game shows its
  own message that Steam could not be started, and ends.
- **Off on purpose:** achievements, the Workshop, Steam's cloud and its overlay. The game is told it is offline.
- **Kept out of it:** `gameroot/steam_appid.txt` is not read. The app asked about is the recipe's.

## Past Steam's question (2026-12-25)

Two rounds on Linux with a signed-in Steam, each in Node (strict) and in the page. Steam accepted the game each time.

| It stopped at | Why | Now |
|---|---|---|
| `SteamUtils()`, a null pointer | the headers ask for that interface as no user's (user 0), and the runtime gave it to user 1 only | fixed (#586): the next start went on |
| `0x413d4b`, `pmaddubsw` on MMX registers | the films are VP8, and libvpx takes SSSE3's instructions, which the lifter had on XMM registers only | lifted (#587); the game was not started with it yet |
| nothing: no line at all, with an option such as `-level1` (seen without Steam) | `CommandLineToArgvW` gave a 32-bit program pointers of 8 bytes, and SDL's loop over them never ended | fixed: it gets to its question |

Before the film it had read `SW.GRP`, found its mouse and its OpenGL, and presented 12 frames. The one picture taken of them is black.

## What it brought to the runtime

- **SDL 2 on 32 bits:** the display's modes and monitor in the wide forms, raw input (a mouse kept in the window moves
  by its counts), cursors and icons made from bits, the pixel format as `GetDIBits` tells it, a window's class and
  title, files dropped, a window's leaving. `.ini` files are now read the same way on both Windows bases.
- **Visual C++ 2013 and 2015:** descriptors, searches and shared opens of the C runtime, the maths functions called with
  SSE2 registers.
- **OpenGL:** a window that changes its size gets buffers of the new size at its next frame (full screen and back).
  `glPushAttrib` and `glPopAttrib`, with which the game sets its menus' drawing apart, and `glGetTexImage`, with which
  its menus read pictures the engine has loaded.
- **Recipes:** a cabinet step may read any of the recipe's inputs, a run may start in a folder of its own (`run.cwd`),
  and `files` of a folder input may name whole folders ([spec/recipe.md](spec/recipe.md)).

## Checked without the game

| Test | What it checks |
|---|---|
| `tests/run.sh win32sdl` | what SDL 2 asks of Windows before the first frame, against what Windows documents; the lines that do not depend on the PC also against Windows itself (`.github/workflows/answers-windows.yml`) |
| `tests/run.sh belowroot` | an image whose recipe takes folders by name and a file out of an archive of its own, started in its `run.cwd` |
| `tests/run.sh rawinput` | raw input as a 64-bit and as a 32-bit program reads it |
| `tests/run.sh opengl` | OpenGL's state put aside and back, and textures read back, in Node and in Chrome |
| `tests/run.sh steam` | the question to Steam, with a program and an app id that are no game's |

By hand, and not kept: a small program of ours on the game's own `SDL2.dll`, in Node and in headless Chrome. It made its
window and OpenGL context, went to full screen at 640x480 and back, and read keys, clicks and the mouse's movement.

## Not done

- A run past the first film: menus, a level, sound, saves.
- Imports without an answer: none of the game's exe's own from Windows. SDL has five: its software frame buffer
  (`BitBlt`, `CreateRectRgn`, `CombineRgn`), the size of a message box's text and the text of a sound error.
- Game controllers: not tried. The base now has what SDL needs for one ([vvvvvv.md](vvvvvv.md#what-it-asked-for)): XInput
  1.3 with the host's gamepad, and notices when it comes or goes. DirectInput 8 through COM needs the library `dinput8`,
  which this recipe does not name; SDL goes on without it.
- `glPolygonMode` is drawn filled. The game's MIDI music has no device; its Ogg music does not need one.
