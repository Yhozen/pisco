# The DOS platform (`dos`)

**Experimental. This page may change without a new schema.**

`base/dos:1` runs a 32-bit protected-mode program in the Linear Executable (LE) format behind an MZ extender stub.
The runtime starts the LE entry point with the program's stack and DOS program segment prefix. It supplies DPMI,
DOS and BIOS services, keyboard scan codes, the timer, an `int 33h` mouse, VGA mode 13h, a Sound Blaster and OPL3.

The runtime maps `C:\DAGGER` to the app's folder and resolves DOS paths case-insensitively. The standalone module
loads the executable and app files from that folder. [The Daggerfall guide](../../daggerfall.md) shows how to build
such a module with `tools/build-app.sh` and run it in Node or in the browser.

## Code that writes over itself

A program may write over its own instructions, in its code or in its data. A displacement, an immediate or a shift
count that it writes is read from memory each time the instruction runs. Where it writes another byte, with a constant,
and that makes an instruction of the same kind that touches no flag, both are lifted and the byte in memory says which
one runs. Any other written byte is compared with the one that was lifted, and the app stops when they differ. A
routine the program copies elsewhere with `rep movs` runs there with the fields of the copy.

The stores are found when the program is lifted: at an address in the instruction, or through a register loaded with
one within the eight instructions before. A store with an index, by a string instruction, or whose address is worked
out further away is not found: the linked instruction runs. `SW_SMC=1` shows the bytes that changed.

`popf` and `popfd` set the interrupt flag, as at ring 0. A stack may lie in a selector with a base.

## The recipe

A recipe's `[run]` has `exe` (the program, a `C:\` path) and `args` (its command line). Its drive is a Windows
drive: names are matched without regard to case. The app's folder is the folder of `exe`; today it must be
`C:\DAGGER`, the one folder the runtime maps (rt/dos/int21.c). A builder lifts HMI's sound drivers beside the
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

`recipes/daggerfall` is the first app.
