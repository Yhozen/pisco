---
title: "The Elder Scrolls: Arena, a DOS game in real mode"
video: arena-video-2026-12-31
---

Arena (1994), the copy Steam gives away, runs from its own DOS program, compiled ahead of time to WebAssembly. No
emulator runs it. It is the first 16-bit program here: Daggerfall, the DOS game before it, is 32-bit.

A new game goes through the intro, the making of a character and the first dungeon: its map, its key and gate, its
first rat. There is FM music and there are digital effects. A saved game loads again after the page is closed and
opened.

- **The program is packed** by PKLITE: it is unpacked when it is compiled, and again when it starts
- **It writes code while it runs**, to scale its walls and creatures: the DOS runtime runs the forms it writes, and
  stops at any other
- **Its sound drivers** are compiled with it, named in the recipe
- **Recipes of DOS apps** may give the program's environment: `env` in `[run]`

Not done: nothing is compared with DOSBox yet, and the cities, travel, spells and later dungeons have not been played.
The music is the Sound Blaster's, where Steam's copy uses General MIDI.

`pisco build recipes/arena` finds the game in a Steam library.
