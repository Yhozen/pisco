# A Linux desktop of three instruction sets in one browser tab

The same machine as [the console demo](../README.md) (unkernel: Linux 7.3 compiled to WebAssembly, kwemu runs the
programs), with windows. The programs are Alpine's own files for x86-64, AArch64 and RISC-V, unmodified: a terminal
(foot), a file manager (pcmanfm), an editor (mousepad), a calculator (galculator), a picture viewer (gpicview) and htop;
and Doom, built here with a Wayland window. One kernel runs them all at once. (gpicview calls X11 without asking whether
it is there, so it is started with a small library that answers: `guest/nox11.c`.)

Each program's window is a window of the page. There is no screen of Linux's drawn into a canvas: a Wayland compositor
for the browser ([wland](https://github.com/pithings/wland)) hands the page every program's surface, and the window
manager here (`web/wm.ts`) puts a frame around it. So a move, a tile or the overview costs the guest nothing, text is
drawn at the size it is shown in, and the frame follows the pointer whatever the program does.

## What it does

- **Move and size**: edges go to other windows' edges, the middle and the sides (Alt: they do not). Escape gives up.
- **Tiles**: drag to a side, a corner or the top; `Ctrl Alt` and the arrows. Two windows side by side share a seam:
  dragging it sizes both. Dragged out of its tile a window has its size from before.
- **Size asked once at a time**: the frame has the new size at once, the program is asked for the newest size when it has
  drawn the last. A slow program is behind by one drawing of its own.
- **Overview** (`Ctrl Alt Space`): all windows, live, none over another, and a search that opens programs.
- **Switcher** (`Alt Tab` or `` Alt ` ``; a browser that is not in full screen may keep Alt Tab), live previews over the
  dock, minimize into it.
- **One column per instruction set** (`Ctrl Alt G`).
- **The badge in a title bar** says the instruction set; a click shows the process: its file, memory, CPU time.
- **Started ahead**: once the desktop is idle, the page starts one hidden copy of each program but Doom, for the chosen
  instruction set, at the lowest priority. A click shows it. Without one, a frame is there at once and the program's
  picture takes its place.
- **Resume**: the page restores a saved machine, its windows included. Until Linux runs (about a second) a picture of
  each window stands in its place; it can be moved, sized and closed already.
- Clipboard, menus, dialogs and the title bar's colour are the programs' own.

## Build and run

```sh
tools/multiisa/desktop/build.sh /path/to/work      # machine relay doom image modules site snapshot
node tools/multiisa/desktop/web/serve.mjs /path/to/work/site 8766
# open http://localhost:8766/
#   ?cold=1 boot from the disk image, ?open=riscv64:files,x86_64:doom at start, ?ahead=0 nothing started ahead
node tools/multiisa/desktop/web/drive.mjs /path/to/work/site /path/to/work/node test      # the checks, 1 to 2 minutes
```

A step can be run alone (`build.sh WORK site`). `site` writes the page anew and removes the saved machine: run `snapshot`
after it. It needs what `../build.sh` needs, and mkfs.erofs, unprivileged user namespaces and Chrome. The page needs JSPI
and cross-origin isolation (serve.mjs sends the headers).

Alpine's CDN keeps only the newest revision of a package. When `apks.py` gets a 404, `apks.py lock` writes `apks.lock`
again.

## The parts

| | |
|---|---|
| `web/wm.ts` | the window manager: geometry, tiles, seam, overview. Knows nothing of Linux |
| `web/wl.ts` | wland's surfaces in its windows: sizes both ways, titles, focus, the title bar's colour |
| `web/main.ts` | boot, resume, starts, dock, search, switcher, panels |
| `web/drive.mjs`, `web/test.mjs` | the page in headless Chrome: save the machine, check it, take a picture |
| `guest/kw-init`, `guest/on.c` | PID 1; `on <isa> <program>` runs a program in that instruction set's root |
| `guest/theme/`, `assets.py` | the GTK theme and icons, small because every start reads them |
| `mkimage.sh`, `apks.py`, `apks.lock` | the disk: an erofs of Alpine's packages for the three, pinned by SHA-256 |
| `wland-patches/` | wland's relay: the process behind a window, dialling again sooner, pixels without LZ4 |

There are two relays in the guest. Ordinary programs use the one that holds the compositor's state in the guest, so that
a saved machine has its windows. Doom uses one whose compositor is the page and whose pixels are read from the guest's
memory: 37 to 41 frames a second, not the 7 to 22 of the other. A Doom window does not outlive the page.

## Measured

2026-12-25, a virtual machine with 4 cores and no GPU, headless Chrome, kernel with one CPU, 512 MiB.

| | |
|---|---|
| resume: windows' pictures | 1.1 s (once) |
| resume: Linux and the programs' windows | 2 to 3 s (34 MiB; a dozen page loads) |
| boot from the disk image (`?cold=1`) | 1.0 to 1.1 s to the first command (3 page loads) |
| a program that was started ahead | 2 to 15 ms from click to window |
| key to its letter: terminal / editor | about 10 / 40 ms |
| two Dooms, one emulated, one translated to wasm by pisco | 81 frames a second together |

The first start of a program after a boot, nothing else running and nothing started ahead, in ms:

| | terminal | files | editor | calculator | pictures | tasks | Doom |
|---|---|---|---|---|---|---|---|
| x86-64 | 2769 | 4323 | 6165 | 5297 | 2426 | 1055 | 765 |
| AArch64 | 1004 | 3188 | 4778 | 3891 | 1853 | 655 | 276 |
| RISC-V | 1309 | 3401 | 4227 | 3519 | 1758 | 720 | 388 |

A GTK program runs much code only once before its first picture, and kwemu interprets a block until it is worth
compiling. That is why programs are started ahead. The editor took 17.6 s (x86-64) before the image was trimmed: it read
170 syntax files, drew its icons from SVG and searched a whole collection of fonts.

## Limits

- The first program of an instruction set nobody has chosen yet takes the seconds of the table. Two started at once
  take up to about twice as long.
- The kernel has one CPU here. No sound, no network, no GPU for the programs.
- The disk is read-only with a layer in memory over it: a reload is the saved machine again.
- wland does not say which window a dialog belongs to: a second window of one program is taken for a dialog of the first,
  over it and not in the dock by itself, until the first is closed.
- Tried in Chrome only.

## Beside Silica

[ClairLabs' Silica](https://emu.kadcom.dev/) shows its Linux desktop as one framebuffer in one canvas, scaled to the page
(seen 2026-12-25; it is its own emulator and its own goal). Here the page is the desktop. The console numbers are compared
in [../README.md](../README.md#compared-with-the-clairlabs-video).

## Licences

The code here: GPL-2.0-or-later; the patches in `wland-patches/` MPL-2.0, as the files they change. Nothing of the
programs is in the repository; `build.sh` fetches or builds them.

- **The image**: Alpine's packages, each under its own licence (its `.PKGINFO`): GTK 3 and GLib LGPL-2.1-or-later;
  busybox GPL-2.0-only; mousepad, pcmanfm, galculator, gpicview and htop GPL-2.0-or-later; wl-clipboard GPL-3.0-or-later;
  foot and mimalloc MIT; the other libraries GPL, LGPL, MIT, BSD, X11, Apache-2.0, ICU and the like. Icons made from
  Adwaita's (LGPL-3.0-or-later or CC-BY-SA-3.0), Inter and JetBrains Mono (OFL-1.1). wland's relay with our patches
  (MPL-2.0). doomgeneric (GPL-2.0) and Freedoom (BSD-3-Clause). From the console demo: CoreMark (Apache-2.0, with EEMBC's
  terms on its name) and `file` with its database (BSD-2-Clause).
- **The site**: the page bundles unkernel's SDK (MIT) and wland's client (MIT) and loads its compositor (MPL-2.0); beside
  it are the kernel (Linux, GPL-2.0-only, with kwemu, GPL-2.0-or-later), the initramfs (busybox, GPL-2.0-only, and
  unkernel's own programs, GPL-2.0-or-later), Inter (OFL-1.1), the image, and the saved machine, which holds parts of
  all of them in memory.

Who serves the site passes these on, with the duties of their licences: the texts, and the source of what is GPL, LGPL
and MPL. The build does not do that for you: of the texts only Freedoom's is in the image, and none is beside the page.
