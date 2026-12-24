---
title: The Vulkan fixtures run on every pull request
---
`tests/run.sh vulkan` is a default step: the Vulkan fixtures, drawn on Chrome's SwiftShader by the same C built for the
machine, then lifted in Node and in Chrome, must print the same and show the same pictures.

- **`vkpush` also draws** with push constants whose fragment block starts at offset 64, as vkQuake's fog does. That
  block, read from offset 0, once drew every alias model flat red, and no test would have said so.
- **`tests/run.sh spirv`** checks the byte each read of such a block ends at. Two layouts naga still gets wrong (a hole
  between later members, an array with a wider stride) are listed in `tests/spirv-known.txt`.
- **The SPIR-V rewrite** no longer mistakes a number in a decoration or a type (a member's index, a width) for an id.
