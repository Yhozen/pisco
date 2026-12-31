# Crimsonland (2026-12-25)

A 64-bit Windows game of 2014 by 10tons, on their own engine and Direct3D 11: a top-down shooter, the makers' own remake of
their game of 2003. Steam's version 1.3.5.2 (app 262830, depot 262832). This page says what the game is made of, what it
asked of PISCO, what was measured, and what is not known.

It plays: the title, the menus and the first quest, played to its end; the next quest is open after the page is loaded
again. Every picture here is from headless Chrome with no graphics card (SwiftShader). The game's files, shaders and
disassembly stay outside the repository: this page holds names, counts and sizes only.

## The files

88 files, 113,707,500 bytes. The recipe takes 18 of them:

| File | Size | What | Choice |
|---|---|---|---|
| `Crimsonland.exe` | 2,618,368 | the engine: windows, Direct3D 11, sound, files. Not packed or wrapped | lifted |
| `prog.dll` | 1,758,720 | the game, with Lua in it; loaded by name | lifted |
| `module-steam.dll` | 205,312 | the engine's link to Steam; loaded by name | lifted |
| `steam_api64.dll` | 290,536 | Steam's own library | lifted, run as shipped |
| `data-*.pak`, `prog.xml`, `manifest-data.xml`, `announcements/` | | the game's data, five languages, the makers' advertisements | in the image |

Left out: `Crimsonland-D3D11.exe` (the same bytes as `Crimsonland.exe`), `Crimsonland-OpenGL.exe`, the game of 2003 (a
32-bit program in a folder of its own) and the soundtrack. None of them was tried.

The game writes `language-new-strings-en.xml` beside its exe each time it starts, under Wine too. So the recipe names its
files one by one: the digest it is pinned by is of those 18, and a folder that was played from still matches.

## Steam

Steam's library runs as shipped. It finds no Steam on the PC, as it does under Wine without one: `SteamAPI_Init` fails, the
library asks the system to open `steam://run/262830` (the log says so; nothing is started), and the engine writes "Steam
Init failed." to its log and goes on with its own stand-ins. There are no achievements, leaderboards or cloud saves. PISCO
says nowhere that Steam is there or that the game is owned.

## The lift

| | |
|---|---|
| functions | 8,754 in 4 images, 796,814 instructions |
| imports | 474, of which 13 are between the images |
| jump tables | 186 recovered; 39 `jmp reg` left as indirect calls |
| instructions not lifted | 6 (`rcr`) |
| the module | 13.7 MB of wasm, wasm32 |

`pisco build` makes the image in 174 seconds on 4 cores: 160 of them compile the lifted C.

## What it asked of PISCO

None of it is for this game only:

- **32 Windows functions** the base did not have, half of them the ANSI forms of ones it had: a window's class, title,
  messages and procedure, a named mutex opened, the access list of an object everyone may open (Steam's library), `bcrypt`'s
  random numbers by a provider, the display's mode, NetBIOS with no adapter, and the "open" and "save as" dialogs, answered
  as cancelled. `fixtures/win64api` prints what most of them answer; Wine 11.22 prints the same, but for one error code.
- **A state made twice is one object.** The game makes its depth state again in every frame. Direct3D 11 gives the same
  object for the same description; ours made another, and a pipeline state is kept for the objects it names. So two more
  came with every frame: 3,996 after 2,000 frames. Now the session below has 3 ([rt/windows/d3d11.c](../rt/windows/d3d11.c),
  `state_made`; `fixtures/d3d11-pipes`).
- **The pointer.** The game shows Windows' own pointer in its menus and its own crosshair in play. A browser hides the
  pointer of a page that has the mouse, and nothing drew it: the menus were chosen from blind. The page now draws an arrow
  where the program's cursor is, while the program shows one
  ([windows.md](spec/platforms/windows.md#the-pointer)).

## What runs

In headless Chrome: the title screen, the menu, Play, Quests, the first chapter, and its first quest. It was lost twice and
then won, by scripted keys and mouse: the zombies die, power-ups lie where they fell, the "The Reaper got you" screen and
"Try again" work, the won quest gives the assault rifle and its tally. The profile is kept by the browser: with the page
loaded again, quest 1 has its star and quest 2 is open. Exit ends the program. No WebGPU error was seen.

- **Beside Wine:** the session ([start.json](../recipes/crimsonland/sessions/start.json)) was played in both. The title
  screens differ by 1.3 to 2.0 of 255 on average, 4.4 % of the pixels by more than 16. The menu, the chapters and the quests
  have the same text and layout to the eye; behind them zombies walk at random, so their pixels say nothing.
- **Its log** is Wine's line by line, but for the processor, the graphics card, the memory and the times.
- **Its sound** plays: the title's music, the menu's, shots. It was not checked against Wine's: Wine's recording on this
  machine has gaps for two thirds of its time, so the two cannot be set side by side. The title's music is 2,269,096 bytes of
  44,100 Hz stereo, 12.9 seconds, and ours lasts about 13. Nobody listened to ours.
- **Speed:** about 5 frames a second at 1920x1080 on 4 cores with no graphics card. On an RTX 5080 Laptop (Windows 11,
  Chrome, 2026-12-31) about 65, its first quest played by scripted keys until the player died; no WebGPU error, no draw left out.

`CRIMSONLAND_DIR=<the installed game> tests/run.sh crimsonland` builds the code and plays the session in Node, strict, on the
host's clock. On the virtual clock (`SW_CLOCK`) the frames take no time, and the thread that loads the game's pictures is
outrun: after 45 seconds of the game's time, a few of the computer's, the menu was not there yet.

## Not known

- Anything past the first quest: survival, perks, the other chapters.
- Options, and more than one player ("Press fire to join"). The engine asks XInput for gamepads; none was tried.
- The other languages.
- The OpenGL program, and the game of 2003.
