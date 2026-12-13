---
title: "Vulkan: the changed-pages compare runs in wasm with SIMD"
---
- `web/gpu/shadow.js`: the copies of what was sent of a large mapped Vulkan buffer live in a wasm memory of their
  own, and a small module (made by the script, no build step) compares them with guest memory 64 bytes a turn with
  SIMD. It imports the app's memory, 32- or 64-bit. Node 26 on an M1, a MiB of equal 4 KiB pages: 0.029 ms (0.035
  for a 64-bit guest) where the loop over 32-bit words in JS took 0.15 to 0.33 (0.58). Where the module cannot be
  made (no multi-memory or SIMD), the JS loop is kept. A copy is freed with its buffer.
- What is sent of such a buffer in a range under 64 KiB now goes into its copy too. Before, the copy kept bytes the
  GPU no longer had, and the app writing those bytes back would not have been sent.
- vkQuake, `GPU=host` on an M1, frames 600 to 4,200, interleaved at load 4: 406.3, 394.9, 400.8 frames a second
  before, 481.7, 480.4, 478.4 after. Read backs and WebGPU errors 0 in both. Its 40 shots of one a second differ
  from main's by at most 2 pixels of 2 levels, as two runs of one build do; `tests/gfx/vulkan.sh` (oracle, Node,
  Chrome) passes.
