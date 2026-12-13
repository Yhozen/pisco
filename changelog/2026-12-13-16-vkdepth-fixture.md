---
title: "Vulkan fixtures: vkdepth"
---
- `fixtures/vulkan/vkdepth.c`: a depth attachment cleared, tested and read back, an index buffer, instances, a vertex
  offset, an indexed indirect draw and a blended pipeline that does not write the depth. Its picture is exact; it
  prints the oracle's lines in Node and Chrome, its shot the oracle's picture, as wasm32 and wasm64.
- `tests/gfx/vulkan.sh` runs five programs.
