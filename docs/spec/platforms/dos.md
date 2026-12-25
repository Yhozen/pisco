# The DOS platform (`dos`)

**Experimental. This page may change without a new schema.**

`base/dos:1` runs a 32-bit protected-mode program in the Linear Executable (LE) format behind an MZ extender stub.
The runtime starts the LE entry point with the program's stack and DOS program segment prefix. It supplies DPMI,
DOS and BIOS services, keyboard scan codes, the timer, an `int 33h` mouse, VGA mode 13h, VESA modes, a Sound Blaster
and OPL3.

The runtime maps the folder of `run.exe` to the app's folder (`C:\DAGGER` when no host says one) and resolves DOS paths case-insensitively. The standalone module
loads the executable and app files from that folder. [The Daggerfall guide](../../daggerfall.md) shows how to build
such a module with `tools/build-app.sh` and run it in Node or in the browser.

## The recipe

A recipe's `[run]` has `exe` (the program, a `C:\` path) and `args` (its command line). Its drive is a Windows
drive: names are matched without regard to case. The app's folder is the folder of `exe`, which is
also the current folder at the start. A builder lifts HMI's sound drivers beside the
program (`HMI*.386`, but `HMIDET.386`) with it, as code the program loads at run time.

```toml
[[input]]
id = "folder"
kind = "folder"
file = "DAGGER"
unpinned = "Steam's DAGGER folder, which holds the player's saved games and settings as well as the game"

[[extract]]
kind = "folder"
input = "folder"
app = 'C:\DAGGER'

[run]
exe = 'C:\DAGGER\FALL.EXE'
args = ["z.cfg"]
```

`blaster` names the sound card ([below](#the-sound-card)). `recipes/daggerfall` is the first app, `recipes/nam` the
second.

## The screen

- **VGA mode 13h**, 320x200.
- **VESA (VBE 2.0)**: 256 colours, with a linear frame buffer only: 320x200, 320x240, 320x400, 320x480, 512x384,
  640x400, 640x480, 800x600, 1024x768 and 1280x1024, in 4 MiB. The modes say they have no banked window at A000h, and
  there is no protected-mode interface (4F0Ah). A program that needs either does not run in them.

A host shows the picture at the mode's own size, mode 13h at 640x400.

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
to 48,000 Hz; it does not record. Both cards have an OPL3 at 388h.

## Files

What the app writes in its folder is kept with its saves. A file opened for reading and writing counts as written at
its first write, not when it is opened.
