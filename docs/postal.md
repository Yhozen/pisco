# POSTAL (2026-12-25)

A 32-bit Windows game of 1997 (Running With Scissors), as Steam gives it away today: the publisher's build of 2017,
which draws and plays its sound through SDL 2. This page says what is taken from Steam's copy and what is not, what the
game asked of the Windows x86 runtime, and how far it runs. The game's files, its source, lifted code, logs and pictures
stay outside the repository: this page holds names, counts, sizes and hashes only.

Where it stands: **its menus, its first level, a game saved and the way out run in strict mode with nothing left
unanswered**, in Node (`tests/run.sh postal`), with sound, and all but the way out was looked at in headless Chrome.
At the checkpoints of its sessions the pictures are Wine's by eye: the same menus, titles and level, with the people in it
elsewhere, as in any two runs. It was not played by hand, and no level after the first was entered. On an
RTX 5080 Laptop (Windows 11, Chrome, 2026-12-31) the first level runs at 59 frames a second, with no WebGPU error and no draw
left out.

## The program is built from its source

The program Steam ships, `Postal Plus.exe`, starts by asking Steam's client (`SteamAPI_Init`) and ends with "Can't
initialize Steamworks, aborting..." when there is none. (This is read in the program's source; the shipped program was
not run here.) PISCO never answers that call in Steam's place. It can pass on the answer of the person's own Steam client
([research/steam.md](research/steam.md)), but then the game needs that client at each start. A program built without
Steam's library asks nothing and needs none. The shipped program with the client's answer was not tried.

The publisher released the program's source under the GPL, version 2, and ships the licence with the game. So
`tools/build-postal.sh` builds the program from that source, with the publisher's own configuration that has no Steam in
it ("Release" in `Postal Plus.vcxproj`: `WITH_STEAMWORKS=0`, otherwise the settings of the one that ships). The recipe
takes everything else from the person's copy: the data and `SDL2.dll`.

- **What is different for a player:** no achievements, no saves in Steam's cloud. Saves go to the game's own
  `savegame` folder.
- **Where the source comes from:** the publisher's repository (`bitbucket.org/gopostal/postal-1-open-source`) no longer
  answers. The script fetches a copy on GitHub at its last commit, `1b5d7b9f` (2017-11-27, the day the shipped program was
  linked), and checks its sha256. That says the copy did not change, not that it is the publisher's: there is no original
  left to compare with. One file of it that Steam ships too, `hoodcraft.py`, is the same.
- **The compiler is another one:** clang (llvm-mingw) where the publisher used Visual C++ 2013. The bytes of the program
  depend on it, so the recipe does not pin them.

## The files

| | |
|---|---|
| Steam | app 232770, free; 567 files, 494 MB |
| `Postal Plus.exe` | 1,324,544 bytes, sha256 `1e084c5734aca49694b898b78106aa07c28fa9b0837a2408ac53f6e130ca880c`; not used |
| `SDL2.dll` | 2.0.4, 776,192 bytes, sha256 `5b72201d72d876972a1e4a6710258d193dbc655af31a61ca23322ca9e9fbf8e8` |
| Lifted | `Postal.exe` and `SDL2.dll`: 16,185 functions, 646,228 distinct instructions, 8 not lifted (data read as code) |
| Imports | 475; 6 of them came with this port, and 23 are not implemented and were not called |
| `app.wasm` | 13.5 MB; a first build takes 5 to 9 minutes on 4 cores |
| Libraries | `d3d9` and `dsound`, which SDL loads itself |

The game draws every pixel itself into one picture 480 lines high, as wide as the desktop's shape makes it (640 at 4:3),
and SDL gives it to Direct3D 9 as one texture: 1.2 MB and one draw a frame.

## What it asked for

- **Text-mode files.** `POSTAL.INI` has CR LF line ends and is opened with `"rt"`. The runtime translated no line ends, so
  the paths read from it ended in a CR and the game found none of its files. `fopen`, `_open`, `_setmode` and `_set_fmode`
  now do what Windows does ([spec](spec/platforms/windows.md#text)). `fixtures/ucrt/text.c` prints what it prints under Wine.
- **A function the lifter missed.** A landing pad ended in a call that does not return, with another function's jump table
  right after it. The table was read as instructions, and its last ones ran into the function behind it, a virtual one that
  only a table of pointers names. A table that any function's `switch` uses is now data to all of them.
  `fixtures/crt32` has the case.
- **SDL 2's start.** What it calls came with [Shadow Warrior Classic Redux](shadow-warrior.md) and [VVVVVV](vvvvvv.md).
  SDL's message box also measures a wide text (`DrawTextW`), and the game tells a time as text
  (`_ctime64`). `fixtures/win32api/sdl.c` calls these, and prints what it prints under Wine. Some answers about bitmaps
  were not Wine's and are now: how many rows `GetDIBits` says there are, and what `GetObject` tells of a bitmap that is
  no DIB section (the bytes of a row, no address of its bits).
- **Winsock 1's blocking hook**, which the MULTIPLAYER menu sets. There is no network, so nobody is found there.

## Play it

```sh
tools/setup-toolchain.sh wasi mingw
tools/build-postal.sh                              # the program, from its source: out/postal/exe/Postal.exe
target/release/pisco build recipes/postal          # finds the game in your Steam libraries, or:
target/release/pisco build recipes/postal --input game="<...>/steamapps/common/<the game's folder>"
target/release/pisco open out/images/postal
```

W A S D moves, the mouse aims, the left button or Ctrl fires, the number keys pick a weapon, Esc is the menu. The
settings (`POSTAL.INI`) and the saves are kept in the browser. The game's input is not pinned, because it keeps both in
its own folder.

The game is violent and says so itself: its first screen is a warning, for ages 17 and up.

## Checks

`tests/run.sh postal` (`POSTAL`: Steam's folder, default `~/games/postal`) builds the program and the image, and runs
three sessions in Node on the virtual clock, strict. Each checkpoint must come at its frame (`recipes/postal/traces/`):

| Session | Does | Then |
|---|---|---|
| `menu` | the warning and the title pictures play out; the main menu; START GAME | |
| `level` | a new campaign, into the first level, Home; walks, fires, pauses, saves | the saved game is there |
| `exit` | EXIT, yes, a key at the last picture | the settings are written and the program has ended |

It does not look at the pictures. Those were compared by eye, Chrome's beside Wine's (11.22) for the `level` session's
first six checkpoints. A game saved in one page was loaded in the next: the game
starts the saved level again. Under Wine the game needs a sound device: with none it crashes.

| Measured on 4 cores, with no GPU | |
|---|---|
| Node, null GPU, the `level` session | 3,147 frames (52 s of its time) in 3.8 s |
| headless Chrome on SwiftShader | 26 to 31 frames a second on the virtual clock; the game's thread waits 97 % of the time |
| its sound in Chrome | the opening's peaks within 0.2 dB of Wine's |

## Not there

- **Achievements and cloud saves**, as above.
- **SDL's message box.** Dialogs are not made: an error the game would tell in one is printed in the log, not shown.
- **Multiplayer**: its menus open; there is no network behind them.
- **Not tried:** the other campaigns, the levels after the first, the demo to its end, a gamepad.
- **Another screen shape.** The desktop is 1024x768, so the game is 4:3. It can be wider, up to the desktop's shape.
