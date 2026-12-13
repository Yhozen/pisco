---
title: "Vulkan benchmarks: vkdraws and vksets"
---
- `fixtures/vulkan/vkdraws.c` and `vksets.c`: 4,000 draws a frame, each with its own push constants, or each binding
  one of 16 descriptor sets with a dynamic offset. They measure what a draw costs the GPU back end; the top of each
  says how to run it. `fixtures/vulkan/build.sh` builds them as Windows programs; the tests do not run them.
