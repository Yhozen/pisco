---
title: "Vulkan: a mapped buffer compared once a submission"
---
- `rt/d3d12_cmd.h`: `GPU_R_SUBMIT`, sent by `vkQueueSubmit` and `vkQueueSubmit2` before their lists. What the app
  writes after a submit is not for its lists, so `web/gpu/backend.js` does not compare a large mapped buffer with its
  copy again in the same submission while nothing on the page wrote it. vkQuake's one submit a frame has three lists
  and compared its 1 MiB buffer in two: 846.3-880.4 frames a second, was 783.6-839.3. An app built before the record
  compares as it did.
