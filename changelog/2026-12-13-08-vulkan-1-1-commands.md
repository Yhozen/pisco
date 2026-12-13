---
title: "Vulkan: every command of 1.0 and 1.1"
---
- `rt/windows-x64/vulkan.c`: the runtime reports Vulkan 1.1, and 11 of the two versions' commands were missing, so
  `vkGetDeviceProcAddr` answered NULL for them. Now all 172 are there (vk.xml, header version 363):
  - `vkCreateDescriptorUpdateTemplate`, `vkUpdateDescriptorSetWithTemplate` and `vkDestroyDescriptorUpdateTemplate`.
    A template's entries take their infos from the app's structure, at an offset and with a stride, and write them as
    `vkUpdateDescriptorSets` does. Only the kind that updates a set: push descriptors are not offered.
  - `vkQueueBindSparse`. The queue has no sparse binding, so it does only its semaphores' waits and signals and its
    fence.
  - For what the device does not have, the commands that say so: `vkGetDeviceGroupPeerMemoryFeatures` and
    `vkCmdSetDeviceMask` (one device in its group); `vkGetPhysicalDeviceExternalBufferProperties`,
    `...FenceProperties` and `...SemaphoreProperties` (no external handles); `vkCreateSamplerYcbcrConversion` and
    `vkDestroySamplerYcbcrConversion` (`samplerYcbcrConversion` is 0; a conversion made anyway is nothing).
- `fixtures/vulkan/vkcompute` writes its set through a template (its own pull request). With the template,
  `tests/gfx/vulkan.sh` passes 16 of 16: the oracle on MoltenVK and SwiftShader, Node strict, and Chrome.
