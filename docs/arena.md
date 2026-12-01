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
| Loads and lifts | yes: the lifter's real-mode path (`crates/lifter/src/dos.rs`), about 4050 functions with the Miles drivers |
| Intro and main menu | yes, in Node and headless Chrome |
| Character creation | class, name, gender, race (the province map), class advice, the stats screen and the face, in Node |
| The first dungeon | Ria Silmane's vision, then walking START.MIF (corridors, a ramp, the rooms beyond), in Node and headless Chrome |
| Sound and music | music (`SBFM.ADV`) and the vision's speech (`SBDIG.ADV`); `SBP2FM.ADV` (OPL3) plays no notes yet |

## Running it

```sh
tools/arena-dir.sh "<Steam>/ARENA" /some/arena          # the folder pisco runs the game from (not in the repository)
tools/build-app.sh /some/arena/ACD.EXE out/arena         # ~5 minutes
SW_DOS_DRIVE=D SW_DOS_MOUSE=abs node web/run-node.mjs out/arena/app.wasm /some/arena/ACD.EXE
```

`SW_CLOCK=1` (a virtual clock: a poll is 250 us of it) makes a run the same every time and the same in Node and
in Chrome, so one scripted session (`SW_SESSION`) drives both; on the host's clock the game paces itself on the
real time and a script falls out of step. A recording in the page under it: `CAPTURE=out.mp4 PAGE=frame_us=16667`
(Arena presents 60 frames a second of the virtual clock; the recorder drops frames while it is busy). `SW_DOS_MOUSE=abs` makes the DOS mouse the host pointer's position (Arena reads x/2, y), which scripted sessions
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

- **IF in real mode**: `pushf` pushes the program's own IF and `popf`/`iret` restore it (the Miles drivers'
  `pushf; cli ... popf` left interrupts off for good before); an interrupt waiting is taken right after `sti` (SBDIG
  opens a few instructions' window for the card's IRQ); port reads cost a microsecond of the virtual clock.
- **An interrupt keeps the interrupted return**: driver functions end with `iret`; one taken in that `iret`'s own
  `sti` would leave its handler's return in `dos_rt` (the speech's IRQ jumped to the driver's offset 0).
- **`xlat`** with its segment and 16-bit BX+AL (SBFM's velocity table: the music was at TL 3Fh, silent).
- **Code the game writes** (`rt/dos/blob.c dos_run_written`): the 3D view's column drawers (`mov al,[si]; or al,al;
  jz; fs: xlat; mov es:[di],al; inc di; add si,n` ... `retf`) and floor/ceiling spans (`stosw`) are built at
  DGROUP:929e when they are needed; a far call into memory no lifted function is at runs there in a small 8086
  interpreter (the moves, ALU, string and short-jump instructions such code is made of; anything else stops the run
  with its bytes). The lifter's real-mode code ends where the data segment starts.
- **Entries the lifter must not make**: a data-segment table's near pointers count only four different ones in a
  row (a far-pointer table repeats its segment word); a far call's target only from a relocated far call (bytes out
  of step read `call 0e81:01a0` and put 0xe9b0 in the wrong segment: its near call went mid-instruction, to a `cli`
  that froze the first dungeon frame); a function's segment guess within 64 KiB below it.
- **Self-modifying code**: the texture-mapping span filler (01a0:8af2) writes its steps into its own instructions
  (`mov cs:[8bd4], ax` over the `add bp, 1234h` it then jumps into). The lifter takes every write through CS to a
  fixed offset as a field read from memory where the instruction runs (as for Daggerfall's blitters); lifted as
  constants, the steps ran the spans past the 64000-byte view into the heap, over the game's saved EMS page maps.
- **EMS**: a page map naming a page no handle has unmaps the window.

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
