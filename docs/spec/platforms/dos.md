# The DOS platform (`dos`)

**Experimental. This page may change without a new schema.**

`base/dos:1` runs one DOS program, of one of two kinds. The lifter tells them apart by the file:

| Kind | The file | The program finds |
|---|---|---|
| protected mode | a 32-bit Linear Executable (LE) behind an MZ extender stub, or bound to its extender (DOS/4GW Professional: the extender's MZ image, its `BW` modules, then the program's own MZ header) | DPMI, flat selectors |
| real mode | a 16-bit MZ program, as it is or packed by PKLITE 1.12 (its "large" kind with extra compression) | the first megabyte in paragraphs, the interrupt table at 0, DOS's memory calls (48h, 49h, 4Ah), expanded memory (int 67h) |

Both find DOS and BIOS services, keyboard scan codes, the timer, the clock's periodic interrupt (IRQ 8), an `int 33h`
mouse, VGA mode 13h, a Sound Blaster and an OPL3. A protected-mode program finds [VESA modes](#the-screen) too.

The app's folder is the folder of `run.exe`, on `C:`, and on `D:`, the CD. DOS paths are matched without regard to
case. It is also the current folder at the start. A module run without an image (`tools/build-app.sh`) has no `run.exe`:
its folder is `C:\DAGGER`.

[The Daggerfall guide](../../daggerfall.md) is about a program of the first kind, [the Arena guide](../../arena.md)
about one of the second.

## Code that writes over itself

A program may write over its own instructions, in its code or in its data. This is what a protected-mode program may
do; for a real-mode program see [below](#code-the-program-loads-and-code-it-writes). A displacement, an immediate or
a shift count that it writes is read from memory each time the instruction runs. Where it writes another byte, with a constant,
and that makes an instruction of the same kind that touches no flag, both are lifted and the byte in memory says which
one runs. Any other written byte is compared with the one that was lifted, and the app stops when they differ. A
routine the program copies elsewhere with `rep movs` runs there with the fields of the copy.

The stores are found when the program is lifted: at an address in the instruction, or through a register loaded with
one within the eight instructions before. A store with an index, by a string instruction, or whose address is worked
out further away is not found: the linked instruction runs. `SW_SMC=1` shows the bytes that changed.

`popf` and `popfd` set the interrupt flag, as at ring 0. A stack may lie in a selector with a base.

## The recipe

A recipe's `[run]` has:

- `exe`: the program, a `C:\` path;
- `args`: its command line;
- `env`: variables of its environment, what a player's setup would `SET`. A name is letters, digits and `_`, and is
  written in capitals, so two that differ only in case are refused; a value is printable ASCII; together they take 800
  bytes at most. They follow the runtime's own (`COMSPEC`, `PATH`, `PROMPT`, `DOS4G`), and one of the same name takes
  its place. `BLASTER` is not one of them (below). The host passes them as `SW_DOS_ENV`;
- `blaster`: [the sound card](#the-sound-card).

```toml
[[input]]
id = "folder"
kind = "folder"
file = "ARENA"
unpinned = "Steam's ARENA folder, which holds the player's saved games as well as the game"

[[extract]]
kind = "folder"
input = "folder"
app = 'C:\ARENA'

[run]
exe = 'C:\ARENA\ACD.EXE'
args = ["-Ssbdig.adv", "-IOS220", "-IRQS5", "-DMAS1", "-Msbfm.adv", "-IOM220", "-IRQM5", "-DMAM1"]
env = { ARENADATA = 'C:\ARENA' }

[code]
load = ["SBDIG.ADV", "SBFM.ADV"]
```

## The screen

- **VGA mode 13h**, 320x200.
- **VESA (VBE 2.0)**, for a protected-mode program: 256 colours, with a linear frame buffer only: 320x200, 320x240,
  320x400, 320x480, 512x384, 640x400, 640x480, 800x600, 1024x768 and 1280x1024, in 4 MiB. The modes say they have no
  banked window at A000h, and there is no protected-mode interface (4F0Ah). A program that needs either does not run in them.

A host shows the picture at the mode's own size, mode 13h at 640x400.

## The timer

The timer's interrupt (IRQ 0) comes at the rate the program sets, one at a time. The recipe's
[quirk](../recipe.md#quirks) `ticks_at_once = <n>` has `n` of them come together, when the last of them is due: the
program's handler is called `n` times in a row. As many come in a second as without it, so the program's clock and its
music keep their time, the music in steps of `n` ticks.

It is for a game that waits for the next tick, draws a picture, and moves everything by the time since the last one, in
whole units. A computer of its day needed several ticks for a picture. Where a picture takes less than a tick, the time
is one tick each time, and what moves slowly does not move.

## The sound card

Without `run.blaster` the card is a Sound Blaster 2.0 (DSP 2.01) at port 220h, IRQ 5, DMA 1.

With it the card is a Sound Blaster 16 (DSP 4.05), at the settings it gives. It is written as the `BLASTER` line of a
DOS environment, each setting once and in this order:

| | Means | One of |
|---|---|---|
| `A` | the port | `220`, `240`, `260`, `280` |
| `I` | the IRQ | `5`, `7`, `10` |
| `D` | the 8-bit DMA channel | `0`, `1`, `3` |
| `H` | the 16-bit DMA channel | `5`, `6`, `7` |
| `T` | the type | `6` |

The app's environment has the same line. An app that reads its settings from a file of its own must find the same
ones there; the recipe's [`files`](../recipe.md) can write it. The card plays 8 and 16 bits, mono and stereo, at 4,000
to 48,000 Hz; it does not record. Both cards have an OPL3 at 388h, which answers at the card's own ports too (228h).

## Files

What the app writes in its folder is kept with its saves. A file opened for reading and writing counts as written at
its first write, not when it is opened.

## Code the program loads, and code it writes

- **HMI's sound drivers** (protected mode): a builder lifts `HMI*.386`, but `HMIDET.386`, beside the program with it.
  The recipe says nothing.
- **Miles' sound drivers** (real mode, `*.ADV`): the recipe names those the program will load in `[code] load`. The
  runtime knows a loaded driver by its first bytes.
- **`[code] entries`** of a real-mode program are far pointers: CS in the high 16 bits, counted from the program's
  image, and IP in the low 16.
- **Operands a real-mode program writes over** in its own code are read from memory where the instruction runs: numbers,
  displacements, where a direct jump or call goes, an interrupt's number. The lifter finds them by the
  stores to a constant address through CS. It does not see a store through another segment or a register: the
  instruction then runs as it was in the file, and nothing says so.
- **Any other byte of an instruction written over that way** stops the program where it runs, if it has changed.
- **Whole routines a real-mode program writes** outside its code are run only in the forms Arena writes (`made()` in
  `rt/dos/real.c`). Any other stops the program, with its address and its bytes in the log.

The apps are `recipes/daggerfall`, `recipes/nam` and `recipes/arena`.
