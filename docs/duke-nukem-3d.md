# Duke Nukem 3D: Atomic Edition (2026-12-31)

3D Realms' Duke Nukem 3D: Atomic Edition 1.5 (1996), the DOS game that Duke Nukem 3D: Megaton Edition on Steam
(app 225140) ships beside its own engine. It is on the engine [NAM](nam.md) has. The recipe is `recipes/duke-nukem-3d`, on `base/dos`. The game's files stay outside the
repository. This page holds names, sizes and hashes only.

## Which game this is

Megaton Edition holds two programs:

| | |
|---|---|
| `bin/duke3d.exe` | Megaton's own engine: 32-bit Windows, SDL2, OpenGL. Another recipe's: [duke-nukem-3d-megaton.md](duke-nukem-3d-megaton.md). It asks the player's own Steam client |
| `gameroot/classic/DUKE3D.EXE` | the DOS game of 1996, which Megaton starts in a DOSBox of its own. **This recipe.** It has no Steam code |

So what runs here has the original's software renderer and its music and sounds, and none of what Megaton added:
OpenGL, the add-ons, what needs Steam.

## The files

| | |
|---|---|
| `DUKE3D.EXE` | 1,246,231 bytes, sha256 `cbcb71b33df0b7ac477746f787a6d5d7e2910a35b257f27a6e4a96b60de83f70`; Watcom C, bound to DOS/4GW Professional |
| `DUKE3D.GRP` | 44,356,548 bytes, sha256 `5eaee377b4d4bc3d541555f216032fbe22444a20d80108923fba97e5144c2fba`: the art, maps and sounds |
| `DUKE3D.CFG` | the settings. Megaton's asks for 800x600 (VESA), a Sound Blaster 16 at 220h, IRQ 5, DMA 1, and WASD |

## Running it

```
target/release/pisco build recipes/duke-nukem-3d     # finds gameroot/classic in your Steam libraries (pisco steam)
target/release/pisco build recipes/duke-nukem-3d --input folder=".../gameroot/classic"
target/release/pisco open out/images/duke-nukem-3d
SW_CLOCK=16667 SW_SESSION=recipes/duke-nukem-3d/sessions/first-level.json target/release/pisco run out/images/duke-nukem-3d
```

`tests/run.sh duke` (`DUKE`: the classic folder) builds the image and plays that session. The build takes about two
minutes on 4 cores.

A key that ends the title screen also opens the menu. Escape does not: the game sees it still held, and closes the menu
again.

## What it needed

Most of this came with NAM. Only the first point is this game's own.

- **A bound program.** The LE program is not behind the file's first MZ header but after the extender: its MZ image, then
  modules that begin with `BW` and each name the next one's place, then the program's own MZ header
  (`crates/lifter/src/dos.rs`, `le_start`).
- **Self-modifying code**, more of it than Daggerfall has, in Build's renderer and in the sound mixer:
  - a field whose address the program takes with `mov eax, offset field` and writes through the register;
  - other bytes of an instruction, its opcode or its registers, that the program sets to constants. Each form is lifted,
    and the byte in memory chooses which one runs.
- **A jump into a row of stubs.** `mvlineasm4` writes any of four pixels: `shl dl, 4; mov al, dl; add eax, row; jmp eax`,
  16 stubs of 16 bytes.
- **The interrupt flag in `pushfd` and `popfd`.** The game turns interrupts off and puts the flags back. Without the flag
  in them the timer stopped, and the first logo with it.
- **`switch` as Watcom C writes it**: `jmp cs:[reg*4 + table]`, the table before the jump. Read as a call by address, each
  round of a loop went one call deeper, and the scene before the fourth episode ended with "Maximum call stack size
  exceeded" in Chrome. The 4 may also come from a `shl` or a `lea` before the jump. The table is read like any other now,
  and ends where the program's fixups end (`crates/lifter/src/main.rs`, `table_index`, `jump_tables32`). Where the lifter does
  not find an indirect jump's targets it stays a call by address, and a long loop through it can still end so: none in this
  game, 1 in NAM, 15 in Daggerfall (4 of them in HMI's sound drivers).
- **A stack of its own** in the sound interrupt's handler: `mov ss`, `mov esp`, on a selector with a base.
- **VESA.** VBE 2.0 with a linear frame buffer, 640x400 to 1280x1024 at 256 colours (`rt/dos/vbe.c`).
- **A file opened to read and write** is copied, and kept with the player's own, only once it is written. Build opens its
  44 MB of data so and never writes it.

## Status

| | |
|---|---|
| Lifts | 2,557 functions; 9 instructions, 0.01 % of them, are not lifted, and none was reached |
| Starts | the logos, the title, the recorded demos in a loop: 9,000 frames without a fault |
| Plays | a new game on the first level: walks, turns by key and by mouse, shoots. Nine weapons on six more levels of the four episodes, reached with the game's cheats. The scene before the fourth episode plays to its end and its level starts |
| Saves | saves and loads, also in a new page: the same picture |
| Screens | 800x600, as the settings ask; 320x200 (mode 13h) was tried in Node |
| Speed | 60.0 frames a second at 800x600 in Chrome on an RTX card, over 33 s of the first level (the roof, the shaft, the street, a trooper shot), without a WebGPU error; about 60 frames a second at 800x600 in headless Chrome on 4 cores, without a GPU |
| Against DOSBox | DOSBox 0.72 (Megaton's own, under Wine) with the same files: the 3D Realms screen is equal within one level of 255 at 99.98 % of its pixels; the rest is the mouse pointer. The first demo shows the same rooms and ammunition by eye |
| Sound | effects and music are mixed (a peak of -2 dB). Nobody has listened to it, and it was not compared with DOSBox |

Its recipe asks for the card its settings name, a Sound Blaster 16 (`blaster`, `rt/dos/sb16.c`).

Not tried: a level played to its end, a person playing it, multiplayer, a joystick, the level editor (`BUILD.EXE`) and
the set-up program (`SETUP.EXE`).
