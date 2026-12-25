# The DOS platform (`dos`)

**Experimental. This page may change without a new schema.**

`base/dos:1` runs a 32-bit protected-mode program in the Linear Executable (LE) format, behind an MZ extender stub or
bound to its extender (DOS/4GW Professional: the extender's MZ image, its `BW` modules, then the program's own MZ header).
The runtime starts the LE entry point with the program's stack and DOS program segment prefix. It supplies DPMI,
DOS and BIOS services, keyboard scan codes, the timer, an `int 33h` mouse, VGA mode 13h, a Sound Blaster and OPL3.

VESA's BIOS (int 10h, AH=4Fh) is version 2.0, with 256-colour modes in a linear frame buffer of 4 MiB: 100h (640x400),
101h (640x480), 103h (800x600), 105h (1024x768) and 107h (1280x1024). It has no banks: a mode set without the linear
buffer (bit 14) fails, and so do functions 04h, 05h and 0Ah. Text and mode 13h are presented at 640x400, a VESA mode at
its own size.

The runtime maps the folder of the program's path on C: (`SW_EXE`, which a host sets from the recipe's `exe`; without
it, `C:\DAGGER`) to the app's folder and resolves DOS paths case-insensitively. An existing file that is opened to read
and write counts as written, and is kept with the player's files, from its first write. The standalone module
loads the executable and app files from that folder. [The Daggerfall guide](../../daggerfall.md) shows how to build
such a module with `tools/build-app.sh` and run it in Node or in the browser.

## The recipe

A recipe's `[run]` has `exe` (the program, a `C:\` path) and `args` (its command line). Its drive is a Windows
drive: names are matched without regard to case. The app's folder is the folder of `exe`. A builder lifts HMI's sound drivers beside the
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

`recipes/daggerfall` is the first app, and `recipes/duke-nukem-3d` the second ([its page](../../duke-nukem-3d.md)).
