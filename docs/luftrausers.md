# LUFTRAUSERS (2026-12-25)

A 32-bit Windows game of 2014 by Vlambeer: a dogfight in four colours, drawn with OpenGL and GLSL shaders by an engine of
its own ("Dex"). Steam's version (app 233150; the exe was linked on 2014-03-21). This page says what the game is made of,
what it asked of PISCO, what was measured, and what is not known.

The game's files, shaders and disassembly stay outside the repository: this page holds names, counts and sizes only.

## The files

131 files, 83,967,497 bytes. The recipe takes `bin/` and `data/` but for three files:

| File | Size | What | Choice |
|---|---|---|---|
| `bin/Luftrausers.exe` | 7,272,448 | the game and its engine, with GLEW in it. Not packed or wrapped | lifted |
| `bin/SDL2.dll` | 691,200 | the window, the keys, gamepads | lifted |
| `bin/openal32.dll` | 456,704 | OpenAL Soft 1.13: the sound, played through DirectSound | lifted |
| `bin/libsndfile-1.dll` | 2,275,328 | reads the music and the sounds; built with MinGW, on `msvcrt.dll` | lifted |
| `bin/steam_api.dll` | 106,408 | Steam's own library | lifted, run as shipped |
| `data/` | | music (54 MB), sounds, pictures, fonts, shaders, tables in JSON | in the image |
| `msvcr100.dll`, `msvcp100.dll` | 773,968 and 421,200 | Microsoft's C and C++ runtime of 2010, which Steam installs apart | lifted; from Microsoft's own `vcredist_x86.exe`, by its address |

Left out: `bin/glew32.dll` (no program of the game imports it), `bin/steam_appid.txt` (the game runs without it), and
`data/sys/`, where the game writes its log. So a folder that was played from still matches the digest the recipe pins.

The exe reads `..\data`, so it has to start in `bin`: the recipe says so (`run.cwd`).

## Steam

Steam's library runs as shipped. It finds no Steam on the PC: `SteamAPI_Init` fails, the game writes "Steam:
SteamAPI_Init failed?!" to its log, and goes on. There are no achievements, leaderboards or cloud saves. PISCO says
nowhere that Steam is there or that the game is owned.

## The lift

| | |
|---|---|
| functions | 48,909 in 7 images, 1,441,334 instructions |
| imports | 1,211, of which 430 are between the images |
| jump tables | 664 recovered |
| instructions not lifted | 281, in bytes that are most likely no code |
| the module | 27.9 MB of wasm, wasm32 |

## What it asked of PISCO

None of it is for this game only:

- **OpenGL 2.1**: shaders in GLSL 1.20, framebuffer objects with a depth texture, buffer objects. The recipe asks for it
  (`[quirks] opengl = "2.1"`).
- **The C++ runtime of 2010**: a `cab` step reads Microsoft's setup program of that year
  ([recipe.md](spec/recipe.md#a-setup-program-of-2010)).
- **A function the lifter dropped**: it ended in a `throw`, with its jump table right after. The table was read as code,
  the code after it from the middle of an instruction, and the first flight stopped at "no lifted function".
- **`msvcrt.dll` as a MinGW library uses it**: `time`, `gmtime`, `_stat` and `_fstat` with a 32-bit time, and three
  variables read through the import table (`_winmajor`, `__mb_cur_max`, `__lc_codepage`).
- `SHGetSpecialFolderPathA` (OpenAL Soft looks for its settings), `SetConsoleTextAttribute`, `waveInStop`.
- **What SDL 2 asks of 32-bit Windows**, as [VVVVVV](vvvvvv.md) does: the keyboard's state, the character a key makes,
  DirectInput 8 made by COM.

## What runs

From the image `pisco build` makes, in Node and in Chrome (software WebGPU, and a graphics card, below), with `SW_STRICT=1`, which stops at
anything PISCO does not know:

- The first start: the notices, the opening scene, the title, the tutorial, its prompts to the end.
- Flights and fights: planes, boats, hits, combos, the score, a new best score, a lost plane.
- The results, the stats, the options, and the hangar. The game keeps the hangar shut until missions have won the first
  new part.
- Seven games in a row by a scripted pilot (7,800 frames in Node), three times with other keys: missions done, a level
  gained, new parts with their scene. Then three new parts fitted in the hangar in Chrome (the laser, the armour, the
  superboost) and flown.
- The save: a second start in the same browser skips the notices and has the score and the parts. Wine's game reads a
  save made on PISCO and shows the same hangar.

The most any of these runs used: 20 shader modules and 10 pipelines, with no WebGPU error.

## Beside Wine

The same scripted keys in Wine 11.22 at 1024x768. The part of pixels that differ by more than 16 of 255:

| Screen | Differ | Why |
|---|---|---|
| the notice | 0.02 % | |
| the opening scene | 1.00 % | it is animated |
| the title's carrier, a box of 680x210 | 0.00 % | (the whole title 27.55 %: the clouds are placed at random) |
| the hangar, six screens | 0.34 to 1.20 % | lines one pixel wide where the 600x400 picture is made larger, and blinking text |
| flights | 25 to 56 % | clouds and enemies are placed at random; the colours are the same |

The sound, 48 kHz, on the real clock in Node: its loudness over time follows Wine's (correlation 0.968), its level is
-15.2 dB (Wine's -15.3), and each band of the spectrum is within 0.4 dB.

## Speed

The game draws about 30 frames a second. PISCO's part of a frame is about 4 ms in Node (the x86 code, the OpenGL calls
and the shaders' translation, without a GPU). In headless Chrome with software WebGPU on 4 processors it makes 13 to 20
frames a second: there the picture is drawn by the processor.

On a graphics card (RTX 5080 Laptop, Windows' Chrome, 1024x768, the real clock, 2026-12-30) the session
`start.json` drew 30 frames a second from the title to its end, the game's own rate: 3,004 frames, 39,510 draws, 20 shader
modules, 10 pipelines, no draw left out, no WebGPU error. The notice, the opening scene, the title, the tutorial's flight
and a hit were looked at in its pictures. A second start in the same browser found the save: no notices, and
the opening scene at once. (That flight had won nothing, so no score was there to compare.)

## The test

`tests/run.sh luftrausers` runs the recipe's own steps, lifts and compiles the seven images with its choices, and plays
`recipes/luftrausers/sessions/start.json` in Node, strict, on the virtual clock. It needs the installed game
(`LUFTRAUSERS_DIR`) and Microsoft's setup program (`VC2010`), and is skipped without them. It asks that the keys have done
their work: the title draws with more pipelines than the notices, the save is there, and the game's log has the letters
of its combo counter, which it loads when the plane first hits something. A session without the keys of the flight fails.
The number of draws is another in each run (about 11,000 to 12,000 at `fire`), as clouds and enemies are placed at random.

## Not known

- A person at the keyboard: every run here was played by scripted keys. On a graphics card only the first flight was.
- A gamepad. The game reads one through SDL; none was tried.
- The later enemies, the other parts, the other modes and the end.
- Full screen at another size: the 32-bit desktop is 1024x768, and the game puts bars above and below its picture.
