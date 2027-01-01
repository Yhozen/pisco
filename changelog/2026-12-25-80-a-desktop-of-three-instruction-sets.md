---
title: A desktop of three instruction sets in a tab
---
Alpine's own programs for x86-64, AArch64 and RISC-V (a terminal, a file manager, an editor, a calculator, a picture
viewer, htop) run on one Linux kernel in a browser tab, and each has a window of the page, not a place in one canvas.

- **Windows** tile, share a seam, go to each other's edges, and are all seen at once in an overview with a search. The
  frame follows the pointer; the program follows when it has drawn.
- **Quick**: a saved machine is back with its windows in 2 to 3 s, their pictures after 1.1 s. A program that was
  started ahead opens in 2 to 15 ms. One that was not takes 1 to 6 s, on 4 cores with nothing else running.
- **Doom** (Freedoom) has a window too, emulated or translated to wasm by pisco: 37 to 41 frames a second.

The code is in [tools/multiisa/desktop](https://github.com/Yhozen/pisco/tree/main/tools/multiisa/desktop).
