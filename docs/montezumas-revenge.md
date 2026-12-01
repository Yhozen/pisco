# Montezuma's Revenge, on the Atari 2600 and the Atari 800XL (2026-11-30)

**Under way: the Atari 2600's version plays in Node and in Chrome; the 800XL's is a plan.**

Parker Brothers' Montezuma's Revenge (1984), in two of its versions: the Atari 2600's cartridge and the Atari 800XL's. They are the first apps that are not x86. Both have a 6502 CPU (the 2600's is a 6507, a
6502 with 13 address lines), so the lifter needs a second instruction set, and each needs a runtime of its own,
because neither machine has an operating system to imitate: the runtime is the hardware, as `rt/dos/`'s VGA and
OPL3 are. No emulator runs the game. Stella and atari800 are the oracles, used only to see what the game should do.
The game's files stay outside the repository. This page holds names, sizes and hashes only.

## The two versions

| | Atari 2600 | Atari 800XL |
|---|---|---|
| Recipe | `recipes/montezumas-revenge-2600/` | `recipes/montezumas-revenge-800xl/` |
| Base | `base/atari-2600:1` (experimental) | `base/atari-800xl:1` (experimental) |
| Runtime | `rt/atari-2600/` | `rt/atari-800xl/` |
| Shared | `rt/m6502/` and `crates/lifter/src/m6502.rs` | the same |
| The user's files | the cartridge's ROM | the cartridge's ROM (no OS ROM: the runtime does the OS's work) |
| Oracle | Stella, or ALE (Stella as a library), headless (`tools/oracle-stella/`) | atari800 5.2.0 as an 800XL with its built-in AltirraOS (`-xl -xl-rev altirra`), headless (`tools/oracle-atari800/`) |
| Milestones | V0 to V6 (VCS) | E0 to E6 (eight-bit) |

The 800XL's version is the one ported. A game that runs on the XL usually runs on the 130XE too, but nothing
here checks the other machines.

## The files

| | |
|---|---|
| 2600: where it comes from | Farama's `ale-py` (the Arcade Learning Environment, GPL-2.0-only; "Atari roms are packaged within the pip package"): `ale_py/roms/montezuma_revenge.bin` in its wheel, 0.12.1 here |
| 2600: the ROM | 8,192 bytes, sha256 `69d363a747549817599cace65572700dab9ea33f3a5f91979454fdfbeaa837c0` (md5 `3347a6dd59049b15a38394aa2dafa585`, the one `ale_py/roms/md5.json` lists); its reset vector is 0xFCE5, in the last 1 KB, the window E0 keeps fixed |
| 800XL: the cartridge | the user's copy: 16,384 bytes, sha256 `4e8218eb3c4be50493e6630a737956806490d1678653c4fce0e00961d7a3170d`; a standard 16 KB cartridge (`$8000-$BFFF`), started and initialised at `$AA06`, flags `$04` |
| 800XL: the disk | the same game on a disk image (ATR, 92,176 bytes, sha256 `d88b25abab030bbf1c919e30c91b609a7bee412b82d48782af2621847113164a`): not used, the cartridge needs no SIO |
| 800XL: the OS ROM | not needed (see "The 800XL's census" below) |

The tests look for the 2600's ROM at `MONTEZUMA_2600_ROM` (default `~/games/montezuma_revenge.bin`).

## The 800XL's census

`tools/census-atari8.py` reads the cartridge without running it. From `$AA06` it reaches about 900 instructions
directly (jump tables are not followed), and:

- **No call into the OS's ROM**: no JSR into `$C000-$FFFF` (no CIO, no SIO, no SETVBV).
- **The OS's shadow registers**: `SDMCTL`, `SDLSTL`/`SDLSTH` (the display list), `VVBLKD` and `VDSLST` (its vertical
  blank and display list interrupt routines), `GPRIOR`, `PCOLR0`, `COLOR0`-`COLOR4`, `CHBAS`, `STRIG0`. The game counts
  on the OS's vertical blank interrupt to copy them into ANTIC and GTIA every frame, read the joystick, and call its
  routines.
- **The chips named directly**: ANTIC, GTIA and POKEY. No undocumented opcode, no decimal mode.

So the runtime can do what the OS does for it, in C, as `rt/dos/` is DOS: the reset, the NMI's dispatch (the VBI
with its shadow copies, the clock and the joystick, then `VVBLKD`; a DLI to `VDSLST`), and nothing of the OS's ROM
is lifted or needed. If the full census (with the tables followed) finds an OS routine after all, AltirraOS (free) is
the fallback.

The oracle is atari800 built from source. atari800 7.2.1 (Homebrew) will not start without the original OS ROMs: when
none are configured it downloads them (`pcxf380.zip` from emulators.com, into `~/rom`) and stops if it cannot, even
with `-xl-rev altirra`; that is not used here. atari800 5.2.0 built from its source as a library
(`./configure --target=libatari800`) starts with its built-in AltirraOS and downloads nothing: `-xl -xl-rev altirra
-nobasic -ntsc -nopatchall -cart-type 2 -cart <rom>` is an 800XL with this cartridge. It seeds POKEY's random numbers
from `time(NULL)`, so `POKEY_SetRandomCounter(0)` after `libatari800_init` makes two runs give the same RAM. With no
OS ROM here, the OS's own RAM is not the oracle's, so the comparison is of the game's RAM and the picture.

## What the lift needs

### The shared part: a 6502 in the lifter

`crates/lifter/src/m6502.rs` decodes and lifts 6502 code; `atari2600.rs` and `atari800xl.rs` read each machine's files
into it, as `dos.rs` and `ps5.rs` read theirs. iced-x86 has no part in it.

- **The instructions**: the 151 documented opcodes, decimal mode (games keep scores in BCD), and the undocumented
  opcodes the census finds.
- **Cycles.** Both machines draw the picture as the CPU runs, so the lifted code counts cycles: each instruction
  adds its own, and the extra cycle of a page crossed by an indexed access or a branch is added at run time. When
  the code reads or writes a chip, the runtime first brings that chip up to the current cycle.
- **Memory.** RAM is reached directly. Everything else goes through the runtime (`ATARI_RD` / `ATARI_WR`): a read
  can switch a bank or clear a flag.
- **Banks.** A function is lifted once for each (bank, address) pair the code can reach. A jump into a switchable
  window goes through a table keyed by the current mapping.
- **Indirect jumps.** `JMP (ind)` and the jump tables a game builds by pushing an address and returning (`RTS`) go
  through the same table. Under `SW_STRICT=1` an address that was not lifted stops the run and says which one.
- **Interrupts**, for the 800XL (the 2600 has none): the VBI and the display list interrupts are NMIs, and POKEY's
  timers raise IRQs. The lifted code checks for a pending interrupt where it adds cycles and calls its handler,
  which is a lifted function too. This is part of V1, so that the 2600's half does not have to be redone.
- **Telling the platform.** A ROM has no header to recognise it by. `tools/build-app.sh` passes the base to the
  lifter, which writes `OS=atari2600` or `OS=atari800xl` in `app.env`. The runtime is compiled with `-DGUEST_ATARI=1`
  (`rt/cpu.h`), as `GUEST_DOS` is.

### The Atari 2600 runtime (`rt/atari-2600/`)

- `start.c`: the reset vector and the console switches.
- `cart.c`: the cartridge and its bank switching. Parker Brothers' 8 KB games use the E0 scheme (four 1 KB
  windows, the last fixed); the census confirms it.
- `riot.c`: the 6532's 128 bytes of RAM, its timer (`TIM64T`, `INTIM`) and the joystick ports (`SWCHA`, `SWCHB`).
- `tia.c`: the TIA's picture, made as the beam goes: the playfield, two players, two missiles, the ball, the
  collisions, `HMOVE` and its marks at the left edge, `WSYNC` holding the CPU until the line ends. The NTSC palette
  (`palette.c`). The frame goes to the page as `rt/dos/vga.c` sends the VGA's (`rt_gpu_present`, `frame_dump`).
- `tia_audio.c`: the TIA's two voices, their polynomial counters, into `rt/mixer.c`.

### The Atari 800XL runtime (`rt/atari-800xl/`)

- `antic.c`: the display list, its modes, and the cycles its DMA takes from the CPU on each line.
- `gtia.c`: colours, players and missiles, collisions, priorities, the triggers.
- `pokey.c`: four sound voices into `rt/mixer.c`, the keyboard, the random number register, the timers.
- `pia.c`: the joystick ports, and `PORTB`, which on the XL switches the OS ROM, BASIC and the self-test in and out.
- `mmu.c`: the 64 KB of RAM, the 16 KB OS ROM over it, the cartridge's window, and the RAM under the ROM when `PORTB`
  switches the ROM out.
- `sio.c`, only if the game is a disk: the OS's serial bus routine answered by the runtime, as `rt/dos/int21.c`
  answers DOS's calls, with the disk image read from the app's files.

The OS ROM is code like the game's and is lifted with it. The XL has BASIC built in: the runtime starts with it
switched off, as holding Option at power-on does, unless the census shows the game wants it.

## Milestones

Each milestone is one pull request (rule 6). The working branch is `atari`; a milestone's branch starts from it
(`atari-v0`, `atari-e0`...). V0 and E0 can be done together; V1 serves both; E2 can start once V2 is done.

| # | Milestone | Passes when |
|---|---|---|
| V0 | 2600: census, oracle, recipe | Stella / ALE dumps the RAM, the frames and the sound of a scripted run, the same on every run; the census gives the bank scheme, the opcodes, the indirect jumps, the use of decimal mode, and any code run from RAM; the recipe names the ROM by its sha256 |
| E0 | 800XL: census, oracle, recipe | the same with atari800 as an 800XL and the user's OS ROM; the census also says cartridge or disk, whether the game wants BASIC off, and which of the OS's routines it calls |
| V1 | the 6502 in the lifter (shared) | `tests/atari.sh` (ROMs made by a Python script, as `tests/dos.sh` makes its programs): flags, decimal mode, bank switching, indirect jumps and cycle counts are right; an NMI reaches its handler at the right cycle |
| V2 | 2600: the runtime starts the game | `base/atari-2600:1`; in Node, strict, on the virtual clock, the 128 bytes of RAM equal Stella's at every frame for the first N frames |
| V3 | 2600: pixels | the TIA draws; frames in Node and in headless Chrome equal Stella's |
| V4 | 2600: input and sound | the joystick and the console switches from the page and from sessions (`recipes/montezumas-revenge-2600/sessions/`); a session gets through the first room as it does on Stella; the TIA's sound matches Stella's spectrogram |
| V5 | 2600: an image | `pisco build` with the platform `atari-2600`; `docs/spec/platforms/atari-2600.md` and the spec's lists; `tests/run.sh atari` (by default) and `montezuma2600` (skipped without `MONTEZUMA_2600_ROM`); two builds give the same digest |
| V6 | 2600: playable | played by hand in Chrome on a real GPU; the changelog entry |
| E2 | 800XL: the runtime starts the game | `base/atari-800xl:1`; the OS and the game run in Node, strict, with the RAM equal to atari800's at every frame for the first N frames |
| E3 | 800XL: pixels | ANTIC and GTIA draw; frames equal atari800's in Node and in Chrome |
| E4 | 800XL: input and sound | joystick, keyboard and sessions; POKEY's sound matches atari800's spectrogram |
| E5 | 800XL: an image | `pisco build` with the platform `atari-800xl`, `docs/spec/platforms/atari-800xl.md`, `tests/run.sh montezuma800xl` (skipped without the game and the OS ROM); two builds give the same digest |
| E6 | 800XL: playable | played by hand in Chrome on a real GPU; the changelog entry |

## What may go wrong

- **Timing.** The picture depends on the cycle each write lands on. The RAM at every frame (V2, E2) is compared with
  the oracle's before any pixel is drawn, so a cycle miscounted shows up early.
- **Banks switched in the middle of a function.** Most of the shared code sits in the 2600's fixed window; the rest
  is lifted for each window it can be in.
- **Jump tables the census cannot see.** They go through the run-time table, and strict mode names what is missing.
- **The 800XL's DMA.** ANTIC's cycles stolen on each line change the CPU's timing as the display list changes.
- **The OS ROM's licence.** It is the user's file, as the game's is. AltirraOS, a free replacement, is an option if
  its licence allows it; E0 checks.
- **Licences.** Stella (GPL-2.0-or-later) and atari800 (GPL-2.0-or-later) are tools of the oracles and are not linked.
  The chips are written here; anything taken from elsewhere gets its row in `THIRD_PARTY.md`.

## Progress

- **E2, E3, in part**: `rt/atari-800xl/` and `base/atari-800xl:1`, with no OS ROM (`os.c` does the reset, the NMI
  handler, SYSVBV and XITVBV). Montezuma's cartridge lifted (16 functions, about 15,000 instructions) starts and draws
  its first room, the HUD and Panama Joe, in Node and in Chrome, with POKEY's sound and the joystick. The colours are
  NTSC worked out, not measured; DMA's stolen cycles and scrolling are not modelled; no oracle yet to check it against.
  `BASE=atari-800xl tools/build-app.sh ~/games/montezumas_revenge_800xl.rom out/m800` builds it.
- **E0**: the 800XL's cartridge pinned by its sha256 and read by `tools/census-atari8.py`: what it needs of the OS is
  its vertical blank, which the runtime does (above). The oracle is atari800 5.2.0 built from source as libatari800
  (`tools/setup-toolchain.sh atari800`, `tools/oracle-atari800/`), an 800XL with its built-in AltirraOS, POKEY's
  random numbers from 0. Left: the census with the tables followed.
- **E5, in part**: `pisco build recipes/montezumas-revenge-800xl --input rom=<rom>`, its config the spec's, and
  `sessions/first-rooms.json` (the entrance, START, down the chain and the ladder, right along the platform) played
  by `pisco run` to its end. `tests/run.sh montezuma800xl` plays it on atari800 too and measures: 19 of its 595
  pictures are atari800's, the others differ by a median of 720 of 80,640 pixels (the sprites; ANTIC's DMA is not
  counted yet, E3).
- **V0, in part**: the 2600's ROM from `ale-py`; Stella, through ALE, is the oracle (`tools/oracle-stella/oracle.py`,
  `tools/setup-toolchain.sh stella`) and says what the census guessed: NTSC, 8 KB, bank switching E0. No recipe yet.
- **V1, in part**: `crates/lifter/src/atari2600.rs` lifts the cartridge at every byte, once for each window a 1 KB
  unit can be seen in (25 functions for Montezuma, a file each, about 24,000 instructions), counting cycles. An instruction that
  ends in the next window reads its operand when it runs. The program counter's top three bits (the game runs at
  0xF000) are kept, so the return addresses it pushes are Stella's. No interrupts yet (the 2600 has none).
  `tests/run.sh atari2600` and `atari800xl` (default steps, no game files) lift cartridges of their own, made by the
  test, and check the RAM their code works out: decimal arithmetic, tables of return addresses, indirect indexed
  loads, PHP's flags, E0's banks.
- **V2**: `rt/atari-2600/` and `base/atari-2600:1`: the cartridge's banks (2 KB, 4 KB, F8, E0), the RIOT, the TIA.
  Started as ALE starts it (RESET held for frames 64 to 67), the RAM at the end of each VSYNC (`SW_TRACE=3`) is
  Stella's, all 128 bytes, at every frame: `tests/run.sh montezuma2600` checks 500 frames with no input and two
  games played from seeds (walking, jumping, ladders, deaths) to their game over, where ALE stops (1,026 and 778
  frames). It is skipped without the ROM (`MONTEZUMA_2600_ROM`) or without Stella.
- **V3**: the TIA's picture (playfield, players, missiles, ball, collisions, HMOVE, Stella's NTSC palette): 210 lines
  from the 36th after VSYNC ends, the lines ALE crops Stella's frame to (measured: Stella's `Display.YStart`, 34,
  counts its lines its own way). The same test sets each frame (`SW_DUMP_RAW`) against ALE's `getScreenRGB`: every
  pixel is Stella's at every frame of the three runs.
- **V4, in part**: the joystick (arrows or W A S D, Space; F1 select, F2 reset) from the page and from sessions, and
  the TIA's two voices into the mixer. `sessions/first-room.json` (Joe down part of the middle ladder, back up, a
  jump) is played by `pisco run` and by Stella (`oracle.py session`): RAM and picture equal at every frame. AUDC 2
  steps its 4-bit register twice every 31 ticks, 13 and 18 apart, as Stella's does; the sound is not yet compared with Stella's.
- **V5**: `pisco build recipes/montezumas-revenge-2600 --input rom=<rom>`; its config conforms to
  `docs/spec/config.schema.json` (`atari-2600`, `6502`, `atari2600`), checked by the test.
- **V6, in part**: played by hand in Chrome on an M1 MacBook: from the first room to the rooms below it, with sound.

```
BASE=atari-2600 tools/build-app.sh ~/games/montezuma_revenge.bin out/montezuma
SW_CLOCK=16667 node web/run-node.mjs out/montezuma/app.wasm ~/games/montezuma_revenge.bin               # Node
node tools/serve.mjs 8471 web out/montezuma ~/games    # then, in Chrome:
# http://localhost:8471/browser/index.html?wasm=/files/0/app.wasm&exe=/files/1/montezuma_revenge.bin
```
