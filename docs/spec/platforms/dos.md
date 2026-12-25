# The DOS platform (`dos`)

**Experimental. This page may change without a new schema.**

`base/dos:1` runs one DOS program, of one of two kinds. The lifter tells them apart by the file:

| Kind | The file | The program finds |
|---|---|---|
| protected mode | a 32-bit Linear Executable (LE) behind an MZ extender stub | DPMI, flat selectors |
| real mode | a 16-bit MZ program, as it is or packed by PKLITE 1.12 (its "large" kind with extra compression) | the first megabyte in paragraphs, the interrupt table at 0, DOS's memory calls (48h, 49h, 4Ah), expanded memory (int 67h) |

Both find DOS and BIOS services, keyboard scan codes, the timer, the clock's periodic interrupt (IRQ 8), an `int 33h`
mouse, VGA mode 13h, a Sound Blaster at 220h (IRQ 5, DMA 1) and an OPL3 at 388h, which answers at 228h too.

The app's folder is the folder of `run.exe`, on `C:`, and on `D:`, the CD. DOS paths are matched without regard to
case. A module run without an image (`tools/build-app.sh`) has no `run.exe`: its folder is `C:\DAGGER`.

[The Daggerfall guide](../../daggerfall.md) is about a program of the first kind, [the Arena guide](../../arena.md)
about one of the second.

## The recipe

A recipe's `[run]` has:

- `exe`: the program, a `C:\` path;
- `args`: its command line;
- `env`: variables of its environment, what a player's setup would `SET`. A name is letters, digits and `_`, and is
  written in capitals, so two that differ only in case are refused; a value is printable ASCII; together they take 800
  bytes at most. They follow the runtime's own. The host passes them as `SW_DOS_ENV`.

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

## Code the program loads, and code it writes

- **HMI's sound drivers** (protected mode): a builder lifts `HMI*.386`, but `HMIDET.386`, beside the program with it.
  The recipe says nothing.
- **Miles' sound drivers** (real mode, `*.ADV`): the recipe names those the program will load in `[code] load`. The
  runtime knows a loaded driver by its first bytes.
- **`[code] entries`** of a real-mode program are far pointers: CS in the high 16 bits, counted from the program's
  image, and IP in the low 16.
- **Operands the program writes over** in its own code are read from memory where the instruction runs: numbers,
  displacements, where a direct jump or call goes, an interrupt's number. In a real-mode program the lifter finds them
  by the stores to a constant address through CS. It does not see a store through another segment or a register: the
  instruction then runs as it was in the file, and nothing says so.
- **Any other byte of an instruction written over that way** stops the program where it runs, if it has changed.
- **Whole routines a real-mode program writes** outside its code are run only in the forms Arena writes (`made()` in
  `rt/dos/real.c`). Any other stops the program, with its address and its bytes in the log.

`recipes/daggerfall` and `recipes/arena` are the apps.
