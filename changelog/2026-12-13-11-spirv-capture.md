---
title: "The warm-up translates the SPIR-V a Vulkan app makes"
---
- A recipe's `[warmup]` run sets `SW_SPIRV_CAPTURE=1`: `vkCreateShaderModule` logs each SPIR-V module it gets
  once ("vulkan-spirv <key> <base64>"), and `tools/hlsl-prep.mjs` translates them with the HLSL D3DCompile logs.
  This is for an app whose SPIR-V is packed or compressed in its files (No Man's Sky's archives), which
  `[shaders] translate` cannot scan.
- vkQuake, 60 frames in Node: 52 modules logged, and each translated to the same WGSL and JSON as the module
  `shader-prep.mjs` finds in its exe.
