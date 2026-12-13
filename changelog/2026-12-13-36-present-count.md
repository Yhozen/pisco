---
title: "GPU back end: a present's count written when the GPU has run that frame"
---
- `web/gpu/backend.js`: when the GPU has run a present's frame, the back end writes that frame's count
  (`GPU_H_PRESENTS`), not the page's count at that time. The page was about 6 presents ahead by then, so
  `rt_gpu_present`'s three frames in flight were about 7 against the GPU, and the 24 early fences were the only
  limit for a game the GPU holds back. vkQuake: 804.6-837.9 frames a second, was 879.0-898.6.
