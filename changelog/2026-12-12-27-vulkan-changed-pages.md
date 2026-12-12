---
title: "Vulkan: of a large mapped buffer, only the pages that changed are sent"
---
- `web/gpu/backend.js` keeps a copy of what it sent of a Vulkan buffer in memory the app maps (r.shadow), and a
  range of 64 KiB or more is compared with it 4 KiB at a time: only the pages that differ are sent. vkQuake binds a
  1 MiB storage buffer whole in each draw and changes a few pages of it a frame; it was sent whole about twice a
  frame. What the GPU writes to such a buffer is read back into guest memory at the end of its segment, so it
  differs from the copy and is sent again. Direct3D's resources are sent as before.
- vkQuake, `GPU=host` on an M1, frames 600 to 4,200, interleaved at load 7 to 10: 342.2, 322.4, 319.4 frames a
  second before, 392.0, 374.5, 386.9 after. Read backs 0 in both. Its 40 shots of one a second differ from main's
  by at most 3 pixels of 2 levels, as two runs of one build do; `tests/gfx/vulkan.sh` (oracle, Node, Chrome) passes.
