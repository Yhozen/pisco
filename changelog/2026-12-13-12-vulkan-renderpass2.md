---
title: "Vulkan: render passes of VK_KHR_create_renderpass2"
---
- `vulkan-1.dll` offers `VK_KHR_create_renderpass2` and has its four commands, which Vulkan 1.2 made core:
  `vkCreateRenderPass2` reads the same members as `vkCreateRenderPass` from its larger structures, and
  `vkCmdBeginRenderPass2`, `vkCmdNextSubpass2` and `vkCmdEndRenderPass2` are the first versions'. A subpass with a view
  mask (multiview) or a depth and stencil resolve is said once: neither is done.
- Of Vulkan 1.2's other commands, the two draws whose count is in a buffer and the three of buffer device addresses are
  still missing; the device reports 1.1.
