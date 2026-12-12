---
title: "Vulkan device-local buffers are sent to the GPU once"
---
- A Vulkan buffer in memory the app cannot map changes in guest memory only through the queue's memory operations,
  which home it. So `web/gpu/backend.js` now keeps what it uploaded of such a buffer as current on the GPU
  (`r.sent`) and does not send it again until a memory operation, a copy from an image through a read back, or
  query results write its guest bytes. Direct3D's resources are sent as before.
- vkQuake copies its world into such buffers through guest memory at load, and they were uploaded again in every
  segment that drew them: about 2.5 MB a frame. With `GPU=host` on an M1, frames 600 to 4,200, interleaved at load
  15 to 20: 262.2, 259.9, 256.5 frames a second before, 280.9, 279.5, 279.8 after. Read backs: 0 in both.
- `tests/gfx/vulkan.sh` in Chrome: 4 of 4. vkQuake's 40 shots of one a second differ from main's by at most 3 pixels
  of 2 levels, as two runs of one build do.
