# The Elder Scrolls II: Daggerfall (2026-11-28)

The first DOS game: Bethesda's Daggerfall (1996), the copy Steam gives away (app 1812390). It is a 32-bit
protected-mode program, Watcom C/C++ and TASM, under the CauseWay DOS extender. Pisco lifts `FALL.EXE` itself to
WebAssembly and runs it on the DOS runtime (`base/dos`, `rt/dos/`). No emulator runs the game: DOSBox is used only
as the oracle, to see what a screen should look like. The game's files stay outside the repository. This page holds
names, sizes and hashes only.

## The files

| | |
|---|---|
| Steam | app 1812390, free; `DF/DAGGER/` (the game, 1443 files in `ARENA2/`) and a DOSBox 0.74 to run it, about 1 GB |
| `FALL.EXE` | 1,864,183 bytes, sha256 `0c89487dc2e08f5a811c548d509d873fc7c868c6ab5b191cdca087ccff4c1bea`; an MZ stub and an LE program of 3 objects (code at 0x10000, data with TASM code at 0xc0000, data at 0x170000; loaded 1 MB higher) |
| `HMIDRV.386`, `HMIMDRV.386` | HMI's SOS sound drivers: native code the game loads at run time (sha256 of `HMIDRV.386`: `348ca810...5d65bcf`) |
| `HMISET.CFG` | the sound devices. Steam's says a Sound Blaster at 220h, IRQ 5, DMA 1 |

`tools/daggerfall-dir.sh <Steam's DAGGER folder> <folder>` makes the folder pisco runs the game from. It links the
game's files and writes an `HMISET.CFG` of its own, with no sound device by default (see "Sound" below).

## Running it

```
tools/daggerfall-dir.sh ".../steamapps/common/The Elder Scrolls Daggerfall/DF/DAGGER" ~/daggerfall-run
BASE=dos tools/build-app.sh ~/daggerfall-run/FALL.EXE out/daggerfall
SW_CLOCK=16667 node web/run-node.mjs out/daggerfall/app.wasm ~/daggerfall-run/FALL.EXE z.cfg     # Node
CHROME_ARGS=--disable-extensions node tools/run-chrome.mjs out/daggerfall/app.wasm ~/daggerfall-run/FALL.EXE z.cfg
```

As an image, from its recipe (`recipes/daggerfall`, Steam's `DAGGER` folder as it is, with Steam's `HMISET.CFG`: sound
effects and music):

```
target/release/pisco build recipes/daggerfall     # finds DF/DAGGER in your Steam libraries ([input.steam]; pisco steam)
target/release/pisco build recipes/daggerfall --input folder=".../steamapps/common/The Elder Scrolls Daggerfall/DF/DAGGER"
target/release/pisco open out/images/daggerfall
```

The recipe's input is not pinned: Steam's DOSBox writes the player's saved games and settings into that folder.
`tests/run.sh daggerfall` (`DAGGER`: the folder) checks that its `FALL.EXE` is Steam's 1.07.213 before it builds.
Bethesda's own free release of 2009 (`DFInstall.zip`) is the 1996 CD and a DOS patcher, not that folder: its
unpatched `FALL.EXE` (1,837,675 bytes) builds from the same recipe, but stops before its first picture, at a call
into code the lifter did not find (0x25f200), with `tools/build-app.sh` as with `pisco build`.

`z.cfg` is the game's own argument: `DAGGER.EXE`, the launcher Steam's DOSBox runs, starts `fall.exe z.cfg`. Its `path` line names `c:\dagger\arena2\`, which
the runtime finds in the program's folder. In the page, keys go to the game as scan codes and the mouse as int 33h.
`SW_SESSION` scripts drive it in Node. A new game from the main menu to the first dungeon is about 100 steps:
province, race, gender, class, name, face, stats, skills, reflexes, then the intro.

## What the lift needed

- **LE programs** (`crates/lifter/src/dos.rs`): objects, fixups, and code in the data object. Calls from code
  into a data object, and handlers a module installs, are found as code; the rest of that object is data.
- **Self-modifying code.** Daggerfall's TASM blitters and renderers write strides, offsets and texture
  addresses into their own instructions, over placeholders such as 100000.
  - A fixup that points inside an instruction is a field the program writes. The lifted code reads that field from
    memory where the instruction runs.
  - A `mov byte [routine], 0C3h` that cuts an unrolled routine short is checked at each instruction of the routine.
  - The lighting routines are patched, then copied to the heap, once for each light. A `rep movs` from a lifted
    function's first byte is noted. A call into the copy runs the original's lifted code, with its fields read from
    the copy.
  - A written byte that is no such field is compared, where the instruction runs, with the byte that was lifted; the app
    stops when it is another. Only the copied routine reads the copy, not what it calls or an interrupt meanwhile.
    Both came with NAM. A game in the first dungeon was played with them (see Status).
- **Overlapping instructions.** Watcom's `test ax, imm` hides a `mov edi, ecx` that a jump reaches. Falling into an
  instruction that is already lifted goes to its label.
- **Calls that are jumps.** The span loop "calls" a sentinel whose code discards the call's return address and the
  loop's pushes, and then returns from the loop's function. When a callee returns somewhere else and this call's
  frame is gone from the stack, the lifted caller returns too.
- **Drivers loaded at run time:** HMI's sound drivers are lifted with the program and found by their bytes when
  they are far-called (see "Sound").
- **The DOS runtime:**
  - **DPMI:** CauseWay's own functions 0xFF26 and 0xFF30 are not answered; the game goes on without them.
  - **Divide errors** go to the game's DPMI exception handler.
  - **Hardware:** the 8253 timer at the rate the game sets, a keyboard (scan codes, including E0-prefixed ones),
    an int 33h mouse (the motion counters the game reads), VGA mode 13h, presented at 640x400, and a Sound
    Blaster.

## Status

| Milestone | |
|---|---|
| Downloaded | yes (Steam) |
| Loads and lifts | yes: about 6300 functions with the HMI drivers, 1059 entries into code in the data object |
| Intro | the Bethesda logo, the Daggerfall logo, the main menu |
| Main menu, keyboard, in Chrome | yes (headless Chrome, WebGPU page): S starts a new game |
| Character creation | yes, all of it, in Node and in Chrome (the same session, the same frames) |
| The first dungeon | Privateer's Hold: lit and textured walls, floor, the HUD and compass; walking and turning. Node and Chrome match the DOSBox oracle |
| Playing on | in headless Chrome (2026-12-31): doors, torches and lit walls through several rooms and corridors, stairs, the automap, a fight with a giant bat (hits given and taken, and a death with its film). No fault was seen in the pictures, and nothing stopped |
| Saving and loading | yes, in Chrome: a game saved in the dungeon loads after the page is loaded again, and from the game's own menu |
| Sound | digital effects through the lifted HMI Sound Blaster driver (the intro's, the dungeon's), and the dungeon's FM music through the lifted HMI MIDI driver into an OPL3, in Node and in Chrome (the same spectrogram). The intro and main menu play no music, as on DOSBox |

A full run from the main menu to walking in the dungeon takes about 6 minutes in Node and about 8 in headless
Chrome, at 60 frames a second on the virtual clock (`SW_CLOCK=16667`).

### Code the game makes: the inventory

The inventory (F6) draws each item's picture scaled to its place. For that the game writes a routine, in memory it
allocated, that draws one row: for each column a `mov al,[esi+n]`, a test for 0 (nothing is drawn) and for 255, a
look-up in a table, and stores of as many bytes as the column is wide, with a `ret` at the end. It then calls the
routine once a row. No lifted code can match it: how many columns there are and how wide they are depend on the picture.

`dos_call_made` (`rt/dos/blob.c`) carries out such a routine itself. It knows the forms Daggerfall's generator writes
and no others. It is tried where the program calls an address that has no lifted code, and only if the first bytes are
that `mov`, or a `ret` alone: the generator leaves out a column of no width, so a row can be empty. An instruction it
does not know stops the app, and the log says where. `tests/run.sh dos` has both cases.

### The speed of the game

The game sets the timer to 140 Hz, draws a picture as soon as a tick has come, and moves everything by the ticks since
the last picture, in whole units. A PC of 1996 needed many ticks for a picture. Here one takes less than a tick, so the
game drew 140 pictures a second and moved by 0 or 1 unit in each. That made it slow: forwards 0 or 1 unit, and
backwards nothing at all, because a step backwards is `step * 255 / 256`, rounded down.

The recipe's quirk `ticks_at_once = 3` ([dos.md](spec/platforms/dos.md#the-timer)) has the ticks come three together: 47
pictures a second, 21 ms each. Measured in headless Chrome from one saved game, in the game's own units: the arrow held
0.7 s for forwards and backwards, 0.3 s for sideways (Ctrl with Left or Right), each twice or more, with the character's
SPEED at 59 and set to 20.

| ticks at once | pictures a second | forwards, SPEED 59 / 20 | backwards, 59 / 20 | sideways, 59 / 20 |
|---|---|---|---|---|
| 1 (no quirk) | 140 | 92 / 92 | 0 / 0 | 0 / 0 |
| 2 | 70 | 95 / 95 | 49 / 50 | 21 / 21 |
| **3** | 47 | 126 / 97 | 99 / 64 | 42 / 29 |
| 4 | 35 | 123 / 98 | 100 / 73 | 42 / 31 |
| 5 | 28 | 154 / 93 | 118 / 78 | 53 / 33 |

With 2 he walks every way, but a step is still one unit: a fast character is no faster than a slow one, and backwards is
half of forwards. 3 is the smallest number with which SPEED counts. More makes him a little faster and the picture less
smooth.

The quirk does nothing for a blow. A stroke of the mouse strikes if it is fast: 200 pixels in 80 ms struck 3 times of 3
with each of the five numbers, in 160 ms and slower never, in 120 ms once of 3 (with 5, never).

## Sound

Daggerfall plays sound through HMI's SOS. `HMIDRV.386` (digital) and `HMIMDRV.386` (music) each hold a driver for
every card. The game reads the one `HMISET.CFG` names into memory of its own, makes a selector for it, and
far-calls it. That code is not in `FALL.EXE`, so the lifter lifts every driver in those files with the program,
108 of them, each at a home address after the image (`crates/lifter/src/dos.rs`, `hmi_drivers`). A driver's data
is read through DS, whose base is where the game loaded it. A far call to a selector whose base is not 0 finds the
driver by its first 64 bytes and runs the lifted one (`rt/dos/blob.c`). Its interrupt handler is found the same way.

The Sound Blaster (`rt/dos/sb.c`) is a DSP 2.01 at 220h, IRQ 5, DMA 1, what Steam's `HMISET.CFG` names. It does
8-bit single-cycle and auto-init DMA, the time constant, the speaker, and the IRQ a block's end raises (and the
one F2h forces), mixed at 48 kHz (`rt/mixer.c`). With `SOUND=steam`, `tools/daggerfall-dir.sh` keeps Steam's
`HMISET.CFG`, and the intro's and the dungeon's sounds play.

Music goes through HMI's OPL2 MIDI driver (`fmmidi.com` in `HMIMDRV.386`, device a002h at 388h) to an OPL3
(`rt/dos/opl.c`: Nuked OPL3, with its two timers modelled for the driver's detection). The game sends the driver
its instrument banks (`MELODIC.BNK`, `DRUM.BNK`), then the song's events, and the driver plays them on the chip.
Two things in the lift made that work:

- The driver's initialization writes its own data selector over four `mov ax, 0FFFFh` of its code. The lifter
  marks those as patched fields, and they are read where the game loaded the driver (`dos_blob_delta`, set by
  `rt/dos/blob.c` for each call into a driver). Without that, the driver reads its data from linear 0 and plays
  nothing.
- LEA adds no segment base. In code that reads memory through DS with a base of its own (the drivers), LEA used to
  get the base too, and the driver's instrument pointers pointed out of memory on the first note.

As on DOSBox (Steam's `HMISET.CFG`), the intro and the main menu play no music: the first song starts in
Privateer's Hold. `SW_DOS_DRIVER_LOG=1` logs the calls into the music driver, and `SW_OPL_LOG=1` logs the chip's
register writes.

## Licensing

Everything added for this is our own code, GPL-2.0-or-later, except Nuked OPL3 (`rt/dos/third_party/opl3.c`,
`opl3.h`, by Nuke.YKT, LGPL-2.1-or-later, vendored unchanged and listed in `REUSE.toml` and `LICENSING.md`).
LGPL-2.1-or-later code may be combined into a GPL-2.0-or-later work (LGPL-2.1 section 3 lets it be relicensed to
GPL-2.0 or later), so the runtime as a whole stays GPL-2.0-or-later. No code from DOSBox, CauseWay or HMI is used.
DOSBox (GPL-2.0) only ran the game to compare screens. The game's files are Bethesda's and are never committed: the
run folder links to the Steam copy.
