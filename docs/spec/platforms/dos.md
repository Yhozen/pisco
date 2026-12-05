# The DOS platform (`dos`)

**Experimental. This page may change without a new schema.**

`base/dos:1` runs a 32-bit protected-mode program in the Linear Executable (LE) format behind an MZ extender stub.
The runtime starts the LE entry point with the program's stack and DOS program segment prefix. It supplies DPMI,
DOS and BIOS services, keyboard scan codes, the timer, an `int 33h` mouse, VGA mode 13h, a Sound Blaster and OPL3.

The runtime maps `C:\DAGGER` to the app's folder and resolves DOS paths case-insensitively. The standalone module
loads the executable and app files from that folder. [The Daggerfall guide](../../daggerfall.md) shows how to build
such a module with `tools/build-app.sh` and run it in Node or in the browser.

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
