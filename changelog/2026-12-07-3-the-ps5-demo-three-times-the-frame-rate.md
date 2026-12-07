---
title: The PS5 demo at three to four times the frame rate
---
The PS5 raymarching demo runs at 53 frames a second in Node on two cores of a Xeon, where it ran at 13 to 16, and
at a higher resolution: in two of its three scenes it now picks about 570 pixels across to keep its frame time,
where it had fallen to its lowest, 160. Its smoke test takes 7 s instead of 20 to 24, and 15 s instead of 36 in
headless Chrome ([the measurements](https://github.com/Yhozen/pisco/blob/main/docs/ps5.md#speed)).

- **Vertical blank**: `sceVideoOutWaitVblank` waited a whole 16.7 ms after each frame's work. It now waits for the
  next blank of a 60 Hz clock, as the console does: 10 ms of work is a 16.7 ms frame, not a 26.7 ms one.
- **A yield that yields**: `scePthreadYield` did nothing, as WASI's `sched_yield` does in Node and in a browser, so
  the demo's threads spun while they waited for each other and took the cores from the ones that worked. It is
  now the host's shortest sleep.
- **The lifter**, for every app: a loop that calls its function again to reach V8's optimizing compiler is entered
  where the loop is entered anyway. Before, a loop inside another, or one the compiler had turned round, got a
  second way in, and the compiler kept the guest's registers in memory across it. The demo's upscale loop went
  from 492 WebAssembly instructions a pixel to 260.
