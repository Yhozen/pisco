# VVVVVV, from a person's own Steam copy (2026-12-25)

VVVVVV (Terry Cavanagh, 2010), the 32-bit Windows version 2.4.4 as Steam ships it, on `base/windows-x86:1`. Like
Shadow Warrior's port it is on SDL 2: SDL's own DLL is lifted with the game, and asks the system for its window, keys,
sound and gamepad.

**Where it is:** it starts, plays from its first screen through the intro into the game, saves and loads, in Node and in
headless Chrome, and its pictures are Wine's at 14 checkpoints. Nobody has played it by hand yet: every run was by a
script, without a gamepad.

## Build

```sh
target/release/pisco build recipes/vvvvvv --input game=/path/to/VVVVVV
target/release/pisco run out/images/vvvvvv
target/release/pisco open out/images/vvvvvv
```

- The input is the folder Steam installs (`steamapps/common/VVVVVV`, app 70300, depot 70301): 283 files, 74 MB, pinned
  by its digest. Another version of the game, or a file added to the folder, needs a digest of its own.
- `VVVVVV.exe` is 2,321,408 bytes, `SDL2.dll` 1,369,088. FAudio, PhysicsFS and tinyxml2 are linked into the exe.
- The first build takes 168 s on 4 cores: 13,283 functions, 590,875 instructions, 10 of them not lifted (8 prefetches
  and 2 `aaa`; none reached so far).
- `steam_api.dll` is in the folder but not lifted: the game loads it itself, and the recipe does not name it. The game
  logs "steam_api.dll not found!" and goes on without Steam, by its own design. No achievements, and nothing says the
  game is owned: the person's own files are what the recipe asks for.

## What it asked for

The game itself draws, reads files and mixes its sound; nearly all it asks of Windows, SDL 2 asks. 74 of the imports
were missing when the port began. Shadow Warrior's port ([shadow-warrior.md](shadow-warrior.md), SDL 2 too) and Thief
Gold's brought about 40 of the same at the same time, and one copy of each is kept. They are in
`rt/windows-x86/desktop.c`, `user32.c`, `gdi32.c`, and:

- **The keyboard and the screen.** The layout as `MapVirtualKeyW` and `ToUnicode` tell it, the monitor and its modes
  with wide names, the screen's pixel format as `GetDIBits` describes it.
- **The gamepad.** `xinput1_3.dll` said "no controller" to every 32-bit program. It now reads the host's first gamepad,
  as XInput does for 64-bit programs. SDL looks for controllers at its start and when Windows says that a device came,
  so a window that asked for notices of every class of device, or of HID's or XInput's, gets `WM_DEVICECHANGE` when the
  host's gamepad comes or goes ([Windows](spec/platforms/windows.md#dlls-and-controllers)).
- **HID and SetupAPI.** They moved from the 64-bit runtime to `rt/windows/`, for both: there are no HID devices. SDL
  looked `hid.dll` up again on every frame (49,469 times in one short run) until each function it asks for was there.
- **The user's folder** through `userenv.dll`: PhysicsFS does not start without it.

`fixtures/desktop32` asks the same things in 27 of its lines, and the runtime answers as Wine 11.22 does, but for two answers
that are Microsoft's documented ones. In Chrome it is also given a gamepad that comes and goes (`tests/run.sh desktop32`).

Every import has an answer now. Five had none until later ports: `SetLayeredWindowAttributes`, `DrawTextW` and
`GetTextExtentPoint32A` (POSTAL, Super Hexagon), `CombineRgn` and `CreateRectRgn`, which SDL uses for shaped windows
([SteamWorld Dig](steamworld-dig.md)). No run had reached one: the `play` session passes with `SW_STRICT=1`, which stops
at the first.

## Against Wine

The `play` session is a first start: the language list, the title, a new game, the intro, two rooms, a death on the
spikes, a save from the map, out to the menu, Continue. It ran in headless Chrome (SwiftShader) and under Wine 11.22
(Direct3D 9, 640x480). A pixel counts as different when a channel is more than 16 of 255 away
(`tools/oracle-wine/shot-compare.py`):

| Checkpoints | Pixels that differ |
|---|---|
| language, title, menu, quit, menu again, play menu | none |
| map, saved, intro | up to 0.1 % |
| the rooms, pause, continued | 0.5 to 1 % |

What differs is what moves: the stars, which are random, the colours that pulse, the mark that blinks on the map, and the captain, a step apart after the
same key. The menus' background is up to 8 of 255 away on average, as it scrolls and changes colour.

Full screen from the game's own menu, and back to the window, works in Chrome.

## Sound

The first comparison was by loudness, and it nearly passed something broken: 0.94 correlation with Wine's recording,
2.4 dB louder. Set beside the game's own music file, the recording of our virtual clock was not the tune at all.

SDL gives DirectSound a buffer of eight pieces of 10 ms, and each time it wakes writes only the piece after the one that
plays. `SW_CLOCK=16667` moves the clock 16.7 ms at once, so pieces were never written, and old ones played again.

| Clock | Against the game's music file, 0.15 s at a time |
|---|---|
| the host's (what a person hears) | the same: correlation 0.999 to 1.000, 0.0 dB |
| `SW_CLOCK=8333` | the same: 1.000, 0.0 dB |
| `SW_CLOCK=16667` | not the tune: 0.42 to 0.53 |
| Wine's recording | the tune, with holes: 0.60 to 0.94 |

So a recorded run of a game on SDL 2's DirectSound needs a step under 10 ms ([sessions](spec/sessions.md#time)).

## Speed

With the host's clock the game runs at its 60 frames a second in Node, with no GPU. In headless Chrome, on 4 cores
drawing in software, it runs at 52 to 58. A frame is about 170 draws in 5 passes. On an RTX 5080 Laptop (Windows 11, Chrome,
2026-12-31), from the title into its first rooms: 60 frames a second, no WebGPU error, no draw left out.

## Not done

- Played by hand, on a real GPU, with a real gamepad. A stand-in for one that connects after the start was tried in
  Chrome: the game finds it, shows its buttons and takes A and the d-pad.
- The touch controls in its listing (the stick, A, Y, Menu) have not been tried on a phone.
- The levels past the first two rooms, the level editor, the levels players made.
- The Mac and Linux versions: those are other programs.
