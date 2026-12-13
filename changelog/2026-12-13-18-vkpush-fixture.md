---
title: "Vulkan fixtures: vkpush"
---
- `fixtures/vulkan/vkpush.c`: 4800 draws in one command buffer, each with its own push constants, a cell of the
  picture each. Its picture is exact. Before the back end kept more than 1024 sets of root constants a segment, the
  picture in Chrome was empty.
