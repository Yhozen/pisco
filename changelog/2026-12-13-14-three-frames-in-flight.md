---
title: "Three frames in flight, and 24 fences ahead of the GPU"
---
- `rt_gpu_present` (rt/gpu_ring.c) lets the app run three frames ahead of the GPU, not two: DXGI's default
  maximum frame latency. The back end signals up to 24 fences before the GPU has run their work, not 8
  (web/gpu/backend.js `EARLY`).
- vkQuake in Chrome (`GPU=host`, the M1), 6 runs each, interleaved: 617.0 to 696.0 frames a second before, 729.5 to
  755.6 after. A third frame alone was slower (about 573): about 3 fences a frame, so 8 ahead held them back, and
  the app waited in `vkWaitForFences` 1.27 ms a frame. With 16 ahead, 720.5 to 744.1.
- The 40 shots of the long session are within 2 levels of the earlier ones, with no errors.
