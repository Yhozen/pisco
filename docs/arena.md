# The Elder Scrolls: Arena (2026-11-30)

The second DOS game, after [Daggerfall](daggerfall.md): Bethesda's Arena (1994), the copy Steam gives away (app
1812290). Unlike Daggerfall it is a **16-bit real-mode** program, Borland C++ in the large model, compressed with
PKLITE, that uses expanded memory (EMS) and the Miles sound drivers. Pisco is to lift `ACD.EXE` itself to WebAssembly,
as it does `FALL.EXE`; DOSBox (which Steam ships with the game) is only the oracle. The game's files stay outside the
repository. This page holds names, sizes and hashes only.

## The files

| | |
|---|---|
| Steam | app 1812290, free; `ARENA/` (the game, 147 files) and a DOSBox 0.74 to run it, about 107 MB |
| `ACD.EXE` | 174,429 bytes, sha256 `40dfed48a66154feeda2dc33b9549570b4392874750101f264e7de25ece98a7d`: an MZ program compressed by PKLITE 1.12 (its "extra" and "large" flags); one relocation, the stub's own |
| `ACD.EXE`, unpacked | 318,480 bytes of program, 4046 relocations, entry 0000:0000, stack 4A8F:0080, sha256 `9ec3794265cb33d31e202253ca1f0f65d214220e4910607c875199f7c70e2bd5` (`tools/unpklite.mjs`; its program bytes are those of the MIT depklite, hackerb9/depklite with -d at offset 752, relocations unapplied) |
| `*.ADV` | the Miles (AIL 2) sound drivers the game loads at run time: `SBPDIG.ADV` (digital), `GENMIDI.ADV`, `SBP2FM.ADV`... |
| `VISION.EMS` | read into expanded memory |

Steam's DOSBox runs `ACD -Ssbpdig.adv -IOS220 -IRQS7 -DMAS1 -Mgenmidi.adv -IOM330 -IRQM2 -DMAM1` with `ARENADATA=C:`
from a CD drive `D:` that is the same folder, EMS and XMS on.

`tools/arena-dir.sh <Steam's ARENA folder> <folder>` makes the folder pisco runs the game from: links to the game's
files and an `ACD.EXE` with PKLITE's compression undone (the original kept as `ACD.PKL`).

## Undoing PKLITE

PKLITE's stub, at the program's entry, moves itself to the top of memory, decompresses the program over the image,
applies its relocations and jumps to it. `tools/unpklite.mjs` runs that stub, as DOS would have loaded it, on a small
8086 of its own (the instructions such stubs use; anything else stops it with the opcode), until it jumps back into
the image. It runs it twice, at two load segments: the program's bytes are the same but for the words that differ by
the segments' difference, its relocations. It writes them as an ordinary MZ program. No PKLITE code is used.

## Status

| Milestone | |
|---|---|
| Downloaded | yes (Steam) |
| Unpacked | yes (`tools/unpklite.mjs`) |
| Loads and lifts | yes: the lifter's real-mode path (`crates/lifter/src/dos.rs`), about 3800 functions with the Miles drivers |
| Intro and main menu | yes, in Node and headless Chrome |
| Character creation | class, name, gender, race (the province map), class advice and the stats screen, in Node |
| The first dungeon | not yet |
| Sound and music | music (SBFM, the main menu's and the intro's) plays; the vision's speech plays its blocks; in progress (below) |

## Running it

```sh
tools/arena-dir.sh "<Steam>/ARENA" /some/arena          # the folder pisco runs the game from (not in the repository)
tools/build-app.sh /some/arena/ACD.EXE out/arena         # ~5 minutes
SW_DOS_DRIVE=D SW_DOS_MOUSE=abs node web/run-node.mjs out/arena/app.wasm /some/arena/ACD.EXE
```

`SW_DOS_MOUSE=abs` makes the DOS mouse the host pointer's position (Arena reads x/2, y), which scripted sessions
(`SW_SESSION`) need. In headless Chrome pass `CHROME_ARGS=--disable-extensions`: an extension that hooks requests
breaks the page's synchronous reads of the game's files. Sound: `ACD -Ssbdig.adv -IOS220 -IRQS5 -DMAS1 -Msbfm.adv` (the
emulated Sound Blaster is a DSP 2.01 at 220h, IRQ 5, DMA 1; `SBFM.ADV` drives its OPL; `SBP2FM.ADV`, the OPL3 one,
plays no notes yet); without `-S`/`-M` the game runs silent.

## What it took

- **Interrupts and CS**: the game's int 8/9 handlers chain to the BIOS stub, whose `iret` longjmps out of
  `dos_call_vector`; CS is restored after every interrupt (`rt/dos/irq.c`). Before, the FLC player read its frame
  headers with the wrong CS, never closed its files and buffers, and the heap ran out ("stripes" after Select).
- **Far pointers in data** anywhere in the image that point at code become soft entries (callbacks such as
  0x15c2c).
- **The Miles drivers** (`SB*.ADV`, `ADLIB*.ADV`) are lifted beside the program at 64 KiB homes from 0x200000
  (`Image::add_ail_drivers`); a call into the segment the game loaded one at runs its home
  (`rt/dos/blob.c dos_real_blob`), with CS and return addresses kept in the loaded segment's terms. The AIL
  library calls a driver's function with a pushed address and `retf` (the caller's return still on the stack):
  call sites run such a jump (`dos_rt_jump`) until the return is theirs.

## What the port needs

- **A real-mode MZ program in the lifter** (`crates/lifter/src/dos.rs`): the image at a fixed load segment, its
  relocations applied, 16-bit code decoded from each far call's and far jump's segment. Code is named by its linear
  address (segment × 16 + offset).
- **16-bit execution**: SS:SP stacks (16-bit pushes, near returns of 2 bytes, far ones of 4), segment registers
  whose base is the value × 16 (no descriptors), far calls through pointers in data, and `int` vectors set with
  int 21h 25h as seg:off.
- **The runtime as real-mode DOS**: int 21h with real-mode pointers (the runtime already answers some through DPMI
  0300h), the PSP and environment (`ARENADATA`), an EMS driver (int 67h: a 64 KiB page frame at E000h and pages
  from the heap), and the same BIOS, VGA mode 13h, timer, keyboard and mouse as Daggerfall's.
- **Sound**: the Miles drivers are loaded at run time, as HMI's are for Daggerfall: they would be lifted with the
  program and found by their bytes. The Sound Blaster Pro and the OPL3 of `rt/dos/` play what they send.
