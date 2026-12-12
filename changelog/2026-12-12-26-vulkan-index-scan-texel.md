---
title: "Vulkan: an index buffer a shader can write through a texel view is not scanned"
---
- An indexed draw's vertex range comes from the largest index it reads, scanned at submit, only in an index buffer
  the queue's work cannot write. `vkCmdBindIndexBuffer` excluded buffers usable as copy destinations and storage
  buffers, but not storage texel buffers, through which a shader writes too: such an index buffer could get its
  indices after the scan and draw with too few vertices sent. It is excluded now (`rt/windows-x64/vulkan_cmd.c`).
  Found in review of the change that added the scan. vkQuake binds no such buffer.
- `tests/gfx/vulkan.sh`: 16 of 16.
