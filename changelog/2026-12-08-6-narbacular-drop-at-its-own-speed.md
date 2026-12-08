---
title: Narbacular Drop at its own speed again
---
Narbacular Drop sometimes ran about ten times too fast on an Apple M1. Its frame timer counts a frame shorter than a
millisecond as about 9 ms, and the game asks for no vertical sync. Lifted code got faster on 2026-12-07 (`da07bde`:
a frame of the first level from 3.26 ms to 1.93 ms in Node), and the lighter views crossed that line. The game now
waits for the display's refresh at every frame, as a driver's "vertical sync: force on" did.

- **Two recipe keys** say it: `run.display = "640x480@60"`, the screen's refresh (60 when not said), and
  `[quirks] vsync = "forced"`, every present waits for it. `base/windows-x86`'s Direct3D 9 only, and only Narbacular
  Drop's recipe asks for it; other apps pace as before.
- The virtual clock is unchanged, so every session gives what it gave.
- `tests/run.sh ndplay` checks it on the host's clock: 10 s more are about 600 frames more.
- [docs/narbacular-drop.md](https://github.com/Yhozen/pisco/blob/main/docs/narbacular-drop.md) has the timer, the
  measurements and the fix.
