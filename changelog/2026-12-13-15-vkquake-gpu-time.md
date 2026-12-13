---
title: "vkquake.md: the GPU's time by pass"
---
- `docs/vkquake.md`: with three frames in flight, vkQuake's frame is the GPU's own time (timestamps on every pass:
  1.68 ms a frame). Its blits (a mip chain of four levels) take 0.69 ms of it; four ways of making the blits or the
  pass state cheaper, and Dawn's validation off, with what each measured.
