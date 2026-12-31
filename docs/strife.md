# Strife (2026-12-25)

A 32-bit Windows game of 2015 on Direct3D 11 (S2 Games' multiplayer online battle arena, on their K2 engine). This page
is its census, what it asked of the Windows x86 runtime that no app had asked before, and how far it runs. The game's
files, lifted code, logs and pictures stay outside the repository: this page holds names, counts, sizes and hashes only.

It plays: the practice match against nine bots starts, draws and takes the keyboard and the mouse in headless Chrome with no
graphics card. On an RTX 5080 Laptop it draws 50 to 59 frames a second at 1280x720 as the match starts, and 33 to 37 after some
minutes. Until 2026-12-31 it stopped a minute or two into the match, its 4 GiB full; what filled them was the runtime's, and is
[mended](#its-memory).

## The files

Version 1.1.3.0 as Steam ships it (its programs were built again on 2026-03-01): 88 files, 2.27 GB, of which one archive,
`game\resources0.s2z` (a zip of 44,080 files), is 1.9 GB. `bin\strife.exe` is a PE32 of 671,744 bytes, sha256
`271db51ace6c6d1b8f8872fa08df38429801d8b6a643f0cf9ca9cfca7da8a4f3`; the engine is `bin\k2.dll`, 10,198,016 bytes, sha256
`3c6b6ea2e6af8f54e3d6198c7eb8441664c23d0c2f36bc3c43f0edf5181aeb9b`.

| | Size | Choice |
|---|---|---|
| `strife.exe`, `k2.dll`, `game_shared.dll` | 0.7, 10.2, 8.1 MB | the start, the engine, the rules: lifted |
| `vid_d11.dll`, `cgame.dll`, `game.dll` | 1.1, 2.4, 0.5 MB | the Direct3D 11 driver, the client, the server, loaded by name: lifted |
| `physx.dll` and four of PhysX 3's | 6.4 MB | loaded by name; the engine ends without them ("Couldn't load physx"): lifted |
| 17 libraries (FMOD, OpenSSL, libcurl, libxml2, Lua, Bink, ...) | | imported: lifted, run as shipped |
| `vid_d9.dll`, `vid_gl.dll`, `libcef.dll` (Chromium), the APEX modules, the editor | | not lifted. The match does not load them |

Three files are Microsoft's and not among the game's: `msvcr120.dll` and `msvcp120.dll` (Visual C++ 2013) and
`d3dx10_43.dll` (DirectX, June 2010). The recipe takes the person's own copies as its input `redist`.

## The practice match

The game was played on S2's servers. Its practice match needs none: started with `-practice`, the program runs the match's
server itself, with bots for the free places. A batch file for this ships beside the game. The recipe does not hold its
text: it passes arguments of our own, the fewest the match was seen to start with.

| Argument | What for |
|---|---|
| `-vid_d11` | the engine's own default is Direct3D 9, whose shaders here are all of shader model 3, which the base's Direct3D 9 does not translate |
| `-parted` | the main menu stays away. Without this word it opens, and the start ends at an exception of Visual C++'s concurrency runtime (`scheduler_resource_allocation_error`) |
| `-practice practice` | the practice match |
| `map:strife botfill:true` | the map, and bots for the nine other places |
| the player, as JSON | a team and a hero (`Hero_Ace`). No pet and no items: the match does not ask for them |

- **Steam.** The engine calls Steam only when it is started with `-steam`. The recipe does not pass
  it: `steam_api.dll` is lifted as it is shipped and is never called. Nothing answers for it, and nothing was patched.
- **Its client and server talk over UDP** on `127.0.0.1`, inside the one process. The base now carries
  datagrams between an app's own sockets ([windows.md](spec/platforms/windows.md#the-network)).
- **Its services** are asked for by name (`prod.s2ogi.strife.com`) every few seconds. No name is found, and the match does not
  mind; Wine without a network says the same.

## The lift

| | |
|---|---|
| functions | 232,240 in 31 images, 9.0 million instructions |
| imports | 6,761, of which 4,564 are between the images; 111 of the system's are not implemented; none of them stopped the strict run in Node |
| jump tables | 2,611 recovered; 835 indirect jumps left unresolved |
| the module | 168 MB of wasm, wasm32 |

`pisco build` lifted it in 149 seconds and compiled the 32 files of C in 33 minutes on a machine of two free cores. Each
compiler takes up to 1.7 GB of memory.

## What it asked of PISCO

- **Functions the lifter missed.** Three were hidden behind a text or a jump table between the functions, one of them in
  Microsoft's `msvcr120.dll` (changelog 81).
- **Arguments with quotes.** One of the six is JSON, one a list with a space. The command line now has their quotes and
  backslashes written as Windows programs read them back (`rt/process.c`; `fixtures/loopback`).
- **Nineteen functions of the 32-bit Windows runtime:** the display's modes, drag and drop and the memory a process uses
  among them. `fixtures/win32api` prints what the ones it can compare answer, the same as Wine 11.22.
- **Addresses above 2 GiB in Node.** The game's memory grows past 2 GiB, and the Node host took such an address for a negative
  number (changelog 93).
- **The size it draws at.** The engine takes its saved size only when the depth and the refresh rate are saved beside it; else
  it takes the desktop's mode, here the first of the list, 640x480. The recipe places a settings file of three lines, which
  the game replaces with its own when it saves.

## What runs

In headless Chrome, from the image `pisco build` made: the loading screen, then the match at 1280x720. The camera stands on the
player's hero in the base; the bots buy items and walk out. All of it was done by scripts: nobody has played it by hand.

- **Beside Wine** (11.22): the first view has the same scene, lighting, interface and numbers to the eye, on
  another of the base's five places. The game's log has
  the same steps in the same order, from the start to "New: 7-game". The files it says are missing are missing under Wine too.
- **The pointer:** while the page holds the mouse it draws its arrow over the match, where the game has the pointer. The game's own
  drawn cursor is not shown.
- **The mouse and the keyboard:** a right click sends the hero there, the pointer over the health shows its explanation, Tab
  shows the ten players, Shift+Q learns the first ability, F10 opens the menu, Enter and a letter write in the chat.
- **Its sound** (Node, what the mixer mixed, beside a recording of Wine's with the same arguments): the first minute is as
  long in both, and 51 of its 60 seconds are the same wave (correlation 0.98 or more). The sounds of the match itself were
  not lined up: the two play them at other times.
- **The shop** did not open with its key, B. Under Wine it did not either.
- **Memory:** the page took 5.2 GB and Chrome's GPU process 1.4 GB, on a machine whose GPU is its processor. In Node the
  process took 5.7 GB at most, as the match began, and 4.0 GB after it (measured with a player who had a pet and items).
- **Loading** took 9 to 10 minutes in Chrome and 5 in Node, on two cores; 2 to 4 under Wine.

`STRIFE_DIR=<the installed game> REDIST_X86=<the three DLLs> tests/run.sh strife` builds the code and starts the match in Node,
strict, until the player is in it.

## On a graphics card (2026-12-31)

Windows' Chrome on an RTX 5080 Laptop, 1280x720, the real clock, from Steam's installed copy, played by scripted mouse:

- **50 to 59 frames a second** in the match's first minute, 35 to 43 in the next four and 33 to 37 after them, with the player
  standing in the base while the bots play and nothing else running on the computer. No WebGPU error, no draw left out. Why it
  falls was not looked for: the long frames wait for the app's own thread. The player is in the match some four minutes after the page was opened.
- **It went on** until the runs were ended, ten minutes of the match and more, past the 1:13 of the game's clock where it had stopped.

### Its memory

With the module's memory at its most, 4,096 MiB, a `HeapAlloc` was refused and PhysX said "User allocator returned NULL" without
end: the picture stood still, 348 s after the page was opened, and so in Node without a GPU. `SW_D3D11_STATS=1` says what was in it:

| MiB | when it stopped | now, ten minutes into the match |
|---|---|---|
| the game's own blocks | 783 | 818 |
| a copy of `game\resources0.s2z` | 1,833 | none: the parts it looks at |
| stacks of threads that had ended | 998 | about 40 |
| the runtime's table of the game's 4 million blocks (`HeapSize`) | 192 | 192 |
| the rest: images, the runtime's data, the other mappings, slabs, free blocks | some 290 | some 260 |
| in all | 4,096 | 1,308 |

- **The archive.** The engine sees that a 32-bit program has few addresses ("Limited virtual memory detected, forcing
  fs_smallMMap") and maps its archive to look at a part at a time. The runtime copied the whole file when the mapping was made. A
  large file that is only read is now read by its views ([memory.md](memory.md#a-mapped-file-2026-12-31)).
- **The threads.** The engine asks for S2's servers, whose names are not found, and asks again at once: some 15 times a second in the
  match. Each look-up is a thread, and a 32-bit app's ended threads kept their stacks of 1 MiB: 262 more stacks for 265
  look-ups between two reports. They are used again now ([memory.md](memory.md#who-may-grow-the-memory-2026-12-21)). After 6,765 look-ups the memory was
  what it had been after a minute of the match, but for the game's own blocks, which grow by about 2 MiB in 1,000 frames. A longer run, with the hero
  fighting and other work on the computer, held 1,377 MiB after 22 minutes and 12,589 look-ups.

## Not known

- How much memory a Windows PC gives the same match, and whether the game's own blocks grow there as they do here.
- Why its frames get slower in the match's first minutes, and whether they do on Windows.
- Its sound in a page: nobody listened to it, and no sound of a fight was heard or compared.
- A match played by a person. By script the hero was sent to the middle of the map, fought there and died five times in six minutes; a tower, an end were not seen.
- The shop: whether another way in opens it.
- The editor, the replays, Direct3D 9 and OpenGL, and the main menu, which ends at the exception above.
