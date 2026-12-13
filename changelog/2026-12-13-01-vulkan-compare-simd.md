---
title: "Vulkan: the changed-pages compare runs in wasm with SIMD, and its copy stays the GPU's"
---
- `web/gpu/shadow.js`: the copies of large mapped Vulkan buffers live in a wasm memory of their own, and a small
  module (made by the script, no build step) compares them with guest memory 64 bytes a turn with SIMD. It imports
  the app's memory, 32- or 64-bit. Node 26 on an M1, a MiB of equal 4 KiB pages: 0.029 ms (0.035 for a 64-bit
  guest) where the loop over 32-bit words in JS took 0.15 to 0.33 (0.58). Where the module cannot be made (no
  multi-memory or SIMD), the JS loop is kept. A copy is freed with its buffer.
- The copy is now kept equal to the GPU's bytes, so a page whose guest bytes equal it is on the GPU. Before, three
  ways left the GPU stale: what the buffer's work wrote was read back into guest memory but not into the copy (the
  app filling the buffer back to the copy's bytes was not sent); a copy made at the buffer's first large upload was
  zeros where smaller ranges had been sent before; and (in this change's first version) a store by the app's thread
  between the send and the copy. Now the first large upload sends and keeps the whole buffer, everything sent of it
  afterwards is sent from the copy, and read backs go into the copy. A model of these paths in Node (random stores,
  small and large uploads, read backs, stores racing a send; 300 runs) left the GPU stale in 2 runs before and none
  after.
- vkQuake, `GPU=host` on an M1, frames 600 to 4,200, interleaved at load 4 to 6: 403.0, 398.8, 400.9 frames a
  second before, 477.2, 470.0, 483.0 after. Read backs and WebGPU errors 0 in both. Its 40 shots of one a second
  differ from main's by at most 2 pixels of 2 levels, as two runs of one build do; `tests/gfx/vulkan.sh` (oracle,
  Node, Chrome) passes.
