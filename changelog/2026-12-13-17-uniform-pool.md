---
title: "GPU back end: more than 1024 sets of root constants in a segment"
---
- `web/gpu/backend.js`: a segment's root constants (Direct3D 12's, and Vulkan's push constants) go into buffers of
  1024 sets of 256 bytes, as many as the segment needs. There was one buffer: a command buffer of 4000 draws, each
  with its own push constants, bound past its end, and WebGPU refused those draws.
