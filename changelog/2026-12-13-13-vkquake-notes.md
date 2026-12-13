---
title: "vkquake.md: a draw without an await, WebGPU's flushes, and a native build"
---
- `docs/vkquake.md`: a draw that does not await its helpers when they have what it needs measured the same as
  before (683 and 685 frames a second); a trace counts about 9 WebGPU flushes a frame, which take nearly all of the
  GPU process's time (0.089 ms each); 0.15 ms of busy work added to the page each frame changed nothing, so the
  page has time to spare. How to build vkQuake natively on a Mac as the picture's oracle, and why the
  first run of it gave one shot: macOS throttles the window of a run from a terminal.
- `docs/no-mans-sky.md`: the warm-up's SPIR-V capture run end to end, `pisco build` of vkQuake's recipe with a
  `[warmup]` added.
