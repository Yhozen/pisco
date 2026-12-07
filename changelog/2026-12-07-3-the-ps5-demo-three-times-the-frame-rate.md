---
title: The PS5 demo at three to four times the frame rate
---
The PS5 raymarching demo runs at 51 to 54 frames a second in Node on two cores of a Xeon, where it ran at 12 to 15,
and at a higher resolution: in two of its three scenes it now picks about 400 pixels across to keep its frame time,
where it had fallen to its lowest, 160. Its smoke test takes 8 s instead of 23
([the measurements](https://github.com/Yhozen/pisco/blob/main/docs/ps5.md#speed)).

- **Vertical blank**: `sceVideoOutWaitVblank` waited a whole 16.7 ms after each frame's work. It now waits for the
  next blank of a 60 Hz clock, as the console does: 10 ms of work is a 16.7 ms frame, not a 26.7 ms one.
- **A yield that yields**: `scePthreadYield` did nothing, as WASI's `sched_yield` does in Node and in a browser, so
  the demo's threads spun while they waited for each other and took the cores from the ones that worked. It is
  now the host's shortest sleep.
