---
title: Daggerfall's inventory opens, and its player walks backwards and sideways
video: daggerfall-video-2026-12-31
---

Two things that stopped a player of [Daggerfall](docs/daggerfall.md) work now.

- **The inventory.** F6 stopped the app. The game draws an item's picture with a routine it writes itself, one for each
  picture's width. The runtime now carries out such a routine, instruction by instruction (`rt/dos/blob.c`,
  `dos_call_made`). It knows only the forms the game writes. Any other stops the app, and the log says where.
- **The speed.** The game moves by whole units for the time between two pictures, and here it drew 140 pictures a second.
  A step was 0 or 1 unit, and a step backwards always 0. The recipe has a new quirk, `ticks_at_once = 3`: the timer's
  interrupts come three together, so the game draws 47 pictures a second, and its player walks every way.
  `ticks_at_once` is for any DOS game with this fault ([recipe.md](docs/spec/recipe.md#quirks)).

In headless Chrome a saved game was loaded, an axe taken from the inventory and swung, and the player walked back down
the corridor he had come, and sideways (Ctrl with Left or Right).
