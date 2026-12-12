---
title: "Vulkan fixture: copies through a compute shader's storage buffer"
---
- `fixtures/vulkan/vkcompute.c` now goes on, in another submit, to read and write its device-local storage buffer
  with copies that may go through the buffer's bytes in memory: bytes copied out and in at offsets that are not
  multiples of 4, a fill, an image filled from rows of 7 bytes, and the image's rows copied back 6 bytes apart. Each
  result is read through host-visible memory and printed as bytes.
- It is there for the next change, which keeps what the GPU writes to memory the app cannot map on the GPU. On main
  it passes as it is: `VULKAN_PARTS=oracle,node,chrome tests/gfx/vulkan.sh`, 16 of 16 (MoltenVK, SwiftShader,
  Node, Chrome). Nothing in `rt/` changes.
