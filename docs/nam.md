# NAM (2026-12-25)

The second DOS game: NAM (1998, TNT Team, GT Interactive), the copy Steam sells (app 329650). It is a 32-bit
protected-mode program, Watcom C/C++ and assembly, under DOS/4GW: Ken Silverman's Build engine, Duke Nukem 3D's game
code and Apogee's sound library. Pisco lifts `NAM.EXE` to WebAssembly and runs it on the DOS runtime (`base/dos`,
`rt/dos/`), as [Daggerfall](daggerfall.md). DOSBox is used only as the oracle. The game's files stay outside the
repository. This page holds names, sizes and hashes only.

## The files

| | |
|---|---|
| Steam | app 329650: `NAM/`, the game (17 files, 46 MB), beside a DOSBox to run it |
| `NAM.EXE` | 1,040,467 bytes, sha256 `5ad4f5743955e3990374c00cfca2e8d5b39b942f311c11b6a24fb208863382fc`; an LE program (loaded 1 MB higher than it is linked) |
| `NAM.GRP` | 43,448,927 bytes, sha256 `e02f606482cc36c2b08da0ccda5110c96c2b110c0d222659d05a1fbac94244c1`: the maps, pictures and sounds |
| `NAM.RTS`, `GAME.CON` | sounds for a network game, and the game's rules, which the game reads as it starts |
| `NAM.CFG` | the player's settings, which the game writes as it ends. The recipe writes its own |

## Running it

```
target/release/pisco build recipes/nam                                  # finds NAM in your Steam libraries
target/release/pisco build recipes/nam --input folder=".../steamapps/common/Nam/NAM"
target/release/pisco open out/images/nam
```

The recipe takes four files, pinned by their digest, and is locked. That Steam keeps them in `NAM` below the game's
folder is as in the copy this was made from; it was not checked in a Steam library. `pisco open out/images/nam -- /v1
/l1 /s2` starts in a level (volume, level, skill).

The keys are the game's own: the arrows walk and turn, Ctrl fires, Space opens, A jumps, Z crouches, Tab is the map,
Esc the menu; F2 saves, F3 loads. The mouse turns and walks. The recipe's `NAM.CFG` asks for 800x600 in 256 colours
and a Sound Blaster 16; the game keeps what the player changes.

`tests/run.sh nam` (`NAM`: the folder) builds the recipe and plays its session twice: the intro, a new game, the
first level (walking, firing, turning by the mouse), a game saved and loaded, and the game's own way out. Each
checkpoint must come at its recorded frame. In headless Chrome (`SW_CLOCK=16667 SW_SESSION=<the session> node
tools/run-chrome.mjs <image>`) they come at the same frames. The session is for the virtual clock: on the real one the
page's loading takes part of its first wait, and the keys come too early.

## What the lift needed

Build's renderer is assembly that writes over itself. Before each run of a loop it writes shift counts, strides,
texture addresses and palette addresses into the loop's instructions. The lifter finds 335 such places.

- **Fields in the code objects.** Daggerfall's written code lies in its data object, NAM's in its code. A store to an
  address of code marks a field, and the lifted instruction reads it from memory where it runs. Apogee's mixers load
  the address into a register first, so the register is followed for a few instructions.
- **Bytes that are no field.** `settransreverse` changes a ModRM byte: `mov ah, [edi]` becomes `mov al, [edi]`. The
  lifter makes both instructions, and the byte in memory says which one runs. Any other byte stops the app.
- **A double shift's count.** `shld eax, edx, n` had its count from the file. The flat sprites (the helicopter's
  rotor) were drawn as torn lines. The lifter now also checks that the C it writes for an instruction reads the field;
  where it does not, the written byte is compared with the lifted one, and the app stops when they differ.
- **A jump with no table.** The loop that draws four masked columns jumps to `base + 16 * mask`: sixteen pieces of
  code, 16 bytes apart. The shift before the jump gives the distance, and a byte's range the number.
- **The interrupt flag** through `pushfd` and `popfd`: the sound library turns interrupts off and restores them so.
- **A stack with a base.** The sound library's interrupt handler has a stack in DOS memory, in a selector of its own.

What the runtime needed: VESA modes with a linear frame buffer (`rt/dos/vbe.c`), a Sound Blaster 16 (`rt/dos/sb16.c`),
the app's folder by its own name, and files opened for writing that are only read (`NAM.GRP`, 43 MB, was copied into
the player's saves). [The DOS platform](spec/platforms/dos.md) has what an app can count on.

## Checked against DOSBox

DOSBox Staging 0.83.1 ran the same files (`/v1 /l1 /s2`), captured from a virtual display:

- **The picture**: the first level's opening view is the same in all 480,000 pixels, but for one step of rounding in
  how DOSBox widens the palette's 6 bits to 8.
- **The sound** (music and helicopter, 15 s): the same spectrum. In 48 bands from 60 Hz to 16 kHz the mean level is within
  1.2 dB, with the card's level set to DOSBox's.
- **The rest by eye**: the intro and the menu.

## Status

| | |
|---|---|
| Intro, menus | yes, with music and sound |
| Levels | all 15 of its two tours were started from the command line and played for 18 s each by a script (walk, turn, fire, open, jump, the map); none stopped. No level was played to its end |
| Saving, loading, quitting | yes, in Node and in headless Chrome; the saves stay in the browser |
| Speed | headless Chrome, 800x600, WebGPU on the CPU: 49 to 62 frames a second, where 60 is the most over time |

Not done: a level played to its end, by hand on a real computer; the network game; the setup program (`SETUP.EXE`);
the joystick. 14 instructions of the lift are not translated and stop the app if reached (they look like data).

## Licensing

Everything added for this is our own code, GPL-2.0-or-later. No code of DOSBox, Build or Apogee's library is used.
