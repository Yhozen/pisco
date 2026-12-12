---
title: "vkQuake twice as fast in Chrome: compute's output stays on the GPU"
---
- **What compute writes stays on the GPU.** Vulkan memory the app cannot map is `GPU_RESOURCE_WRITE_ONLY`
  (`rt/windows-x64/vulkan.c`). vkQuake's `indirect.comp` writes its index buffers and indirect draw arguments
  there every frame, and the back end read them back and waited for the GPU before the next submit: 2,347 read backs
  a run, none now. The copies that go through such a buffer's bytes in guest memory have them read back first
  (`GPU_L_BUFFER_HOME`, `vulkan_cmd.c` home()); `vkcompute` checks them against the oracle.
- **A draw sends the vertex and index bytes it reads,** not the bound buffer's whole rest: 4.7 MB a frame to 3.3.
- **Bind groups are kept across segments and frames** in `web/gpu/backend.js` (two generations; a present starts
  the next), with one root-constant buffer for the run: about 8 groups made a frame where 170 were. Direct3D 11 and
  12 use the same path.
- vkQuake, `GPU=host` on an M1, frames 600 to 4,200, runs interleaved on a loaded machine: 93.7 and 108.4 frames a
  second before, 224.4 and 245.1 after. Shots match as two runs of one build do. `tests/gfx/vulkan.sh`: 16 of 16.
