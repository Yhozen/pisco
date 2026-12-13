---
title: "WebGPU: a draw sets only the pass state that differs"
---
- `web/gpu/backend.js` draw: what the render pass has set (pipeline, bind groups, vertex and index buffers, viewport,
  scissor) is kept for the pass, and a draw sets only what differs from it. WebGPU keeps that state for the pass;
  a new pass starts with nothing kept. The gpu stats line counts them (`passState`: set, kept).
- vkQuake, `GPU=host` on an M1, frames 600 to 4,200: 2.74 million of 3.91 million calls kept (9.3 a draw before,
  2.8 after). Interleaved at load 4: 479.3, 475.6, 475.9 frames a second before, 491.0, 489.9, 493.1 after. Its 40
  shots of one a second differ from main's by at most 4 pixels of 2 levels, as two runs of one build do;
  `tests/gfx/vulkan.sh` (oracle, Chrome) passes. Direct3D's draws go through the same code; the Direct3D 11
  fixtures were not run here (no Wine on this machine).
