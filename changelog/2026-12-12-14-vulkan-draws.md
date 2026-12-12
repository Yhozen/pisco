---
title: Vulkan draws and presents on the Windows x64 runtime
---
`vulkan-1.dll` now draws, computes and presents: the four Vulkan fixtures print in Chrome what MoltenVK and
SwiftShader print, pixels and checksums included, and their pictures on the page are the oracle's.

- **Pipelines** (VK2): shader modules, samplers, descriptor set layouts, pools and sets, pipeline layouts as root
  signatures (each set a table of views and a table of samplers; push constants as root constants), graphics and
  compute pipelines with the SPIR-V trailer (entry points, specialization constants), pipeline caches.
- **Commands**: render passes with subpasses and resolves, framebuffers, draws (indexed, indirect), dispatches
  (indirect too), push constants, dynamic uniform offsets, every dynamic state, `vkCmdClearAttachments`, blits (same
  size a copy, scaled or mirrored a new `GPU_L_BLIT`), resolves, occlusion queries and timestamps.
- **The back end** copies between buffers and textures whose rows are not a multiple of 256 bytes (WebGPU's rule):
  row by row through an aligned buffer, or through guest memory when the offsets are not 4-aligned.
- **The swapchain** (VK3, `rt/windows-x64/vulkan_wsi.c`): `VK_KHR_surface`, `VK_KHR_win32_surface`,
  `VK_KHR_get_surface_capabilities2`, `VK_KHR_swapchain`, and `VK_EXT_debug_utils` as names and labels only.
  `vkQueuePresentKHR` goes the way DXGI's `Present` goes (`rt_desktop_present`): the ring's present, input, the
  session's frame, the pacing.
- Checked: `tests/run.sh vulkan`, 16 of 16 (the oracle on MoltenVK and SwiftShader, the lifted programs in Node and in
  Chrome); two more programs (depth, `vkCmdClearAttachments`, queries, four kinds of blit, two sets, a dynamic offset,
  indexed and indirect draws) print in Chrome what MoltenVK prints; Direct3D 12's `copy` fixture is unchanged.
