# The Elder Scrolls: Arena (2026-12-25)

The first real-mode DOS game: Bethesda's Arena (1994), the copy Steam gives away (app 1812290), the CD-ROM version
1.07. Its program is 16-bit code with 386 instructions, packed by PKLITE. Pisco unpacks it, lifts it to WebAssembly
and runs it on the DOS runtime (`base/dos`, `rt/dos/`), next to [Daggerfall](daggerfall.md)'s 32-bit kind. No emulator
runs the game. The game's files stay outside the repository. This page holds names, sizes and hashes only.

## The files

| | |
|---|---|
| Steam | app 1812290, free; `ARENA/` (the game) and a DOSBox 0.74 to run it |
| `ACD.EXE` | 174,429 bytes, sha256 `40dfed48a66154feeda2dc33b9549570b4392874750101f264e7de25ece98a7d`; an MZ program packed by PKLITE 1.12 |
| `GLOBAL.BSA` | 16.8 MB, the game's data |
| `SBDIG.ADV`, `SBFM.ADV` | Miles' sound drivers (AIL 2) for a Sound Blaster's samples and its FM chip: native code the game loads at run time |

## Running it

```
target/release/pisco build recipes/arena     # finds ARENA in your Steam libraries ([input.steam]; pisco steam)
target/release/pisco build recipes/arena --input folder=".../steamapps/common/<the game's folder>/ARENA"
target/release/pisco open out/images/arena
```

A build takes about 50 seconds on four cores. The module is 5.3 MB, the app's layer 51.1 MB. The input is not pinned:
Steam's DOSBox writes the player's saved games into that folder.

The arrow keys walk and turn, the mouse points. The right button held while the mouse moves swings the weapon, as in
the original. A swing needs a quick flick: the game asks for 64 mouse counts within one of its frames.

## What the lift needed

- **Real mode** (`crates/lifter/src/dos16.rs`). Code here returns where it likes: it pops return addresses, returns
  far from near calls and chains interrupt vectors. A lifted function ends by saying where the program goes on, CS
  and IP. A caller goes on if that is its own next instruction; else it ends too, up to the runtime's loop, which
  enters the code at that address. 2,782 functions and 81,415 instructions are lifted, the two drivers' among
  them; none is left out.
- **PKLITE.** The lifter and the runtime both unpack the program (`rt/dos/real.c`). The runtime compares a sum of what
  it unpacked with the lifter's, and stops when they differ.
- **Interrupts** go through the table at 0, which the game and its drivers write. The lifted code looks for one at
  each jump back, in a function or into another.
- **Operands written over.** Arena writes numbers into its own instructions through CS. Those fields are read from
  memory where the instruction runs.
- **Code written as it runs.** To scale a wall or a creature, Arena writes the code of one row into its data and calls
  it for each row. To fill floors and columns, it writes runs of stores and cuts them short with a return. The runtime
  runs these (`made()` in `rt/dos/real.c`), and knows only the forms Arena writes: any other stops the program with
  its address and bytes. It is the one place where instructions are read while the game runs.
- **The runtime** got DOS's memory calls, expanded memory (int 67h), the interrupt table, and the clock's periodic
  interrupt (IRQ 8): Miles' library runs its drivers from it, at 256 Hz here.

## Status

| Milestone | |
|---|---|
| Loads and lifts | yes |
| Intro, title pages, main menu | yes |
| Character creation, the vision | yes |
| The first dungeon | walking, turning, the map, the journal, the character's page; the key found, the gate opened with it; water; a rat that bites, and blows struck at it. No enemy has been killed in a run yet |
| Saving and loading | yes, in Node and in the page; a saved game loads after the page is opened again |
| Sound | FM music and digital effects, measured from the mixed samples, not listened to |
| Cities, travel, spells, shops, later dungeons | not played |
| Against DOSBox | not compared |

`recipes/arena/sessions/first-dungeon.json` goes from the intro to the rat in 6,874 frames on the virtual clock
(`SW_CLOCK=16667`): about 13 seconds in Node. Two runs give the same log. Headless Chrome (WebGPU on SwiftShader, not
paced) reaches the same checkpoints at the same frames in 68 seconds. On the real clock Chrome presents 60 frames a
second. The game's loop never waits, so its worker keeps about one core busy.

## Sound

The recipe gives the program the arguments the game's own `INSTALL` writes for a Sound Blaster: samples at 220h, IRQ 5,
DMA 1, and its FM chip for the music. Steam's DOSBox plays the music on a General MIDI port instead, which this runtime
does not have, so the music sounds different from Steam's.

A driver's test leaves the card's output at a constant level. A card's output capacitor lets such a level fade, so the
runtime's Sound Blaster does too (at about 16 Hz).

Daggerfall gets some of these changes: the sound card's, the clock's interrupt, a file search that asks for volume
labels among others (it finds files now), a file made with a name that ends in `\` (an error now), and a wait for a
key, which turns interrupts on. It was run again with
them ([daggerfall.md](daggerfall.md)).

## Checks

- `tests/run.sh arena` (`ARENA`: the folder, default `~/games/arena/ARENA`) checks the program's sum, builds the
  recipe, and runs the session twice in Node: every checkpoint, the rat's sound, music, the same log.
- `tests/run.sh dos16` needs no game: a small real-mode program of our own, its bytes with their source in
  `tests/dos16.sh`. Its 15 checks: `run.env`, dropped return addresses, operands, a far jump and an interrupt's number
  written over, a row of written code, a loop over two functions, a jump's table, calls and frames of 32
  bits, a handler of int 0, the clock's interrupt on and off, the VGA's retrace bit and expanded memory.

## Licensing

Everything added is our own code, GPL-2.0-or-later. No code of DOSBox, PKLITE or Miles is used. The game's files are
Bethesda's and are never committed.
