---
title: Vulkan fixtures of our own, and their oracle
---
The first step towards Vulkan on the Windows x64 runtime, for No Man's Sky's Windows build: four programs that use
Vulkan as games do, and an oracle for them that needs no Windows machine.

- **`fixtures/vulkan`**: `vkcopy` (buffer copies, fills and updates, fences, an image cleared, copied and read back,
  rows that are not 256 bytes), `vktriangle` (a render pass, a pipeline from SPIR-V, vertex attributes, a push
  constant, a negative-height viewport), `vkcompute` (storage and uniform buffers, push constants, a specialization
  constant) and `vktextures` (an upload with three mip levels, a combined image sampler and a separate one). Each is
  one portable C file: built with llvm-mingw it is a Windows program for PISCO; built for the machine it runs on the
  machine's Vulkan.
- **The oracle**: the same programs on MoltenVK (Apple M1) and on Chrome's SwiftShader print the same lines, pixels
  and checksums included, and save the same pictures, byte for byte. Every value they print is chosen to be exact:
  colours of k/255, a triangle whose edge misses every pixel centre, integer compute.
- **`tests/run.sh vulkan`** runs the oracle, then the programs lifted in Node and in Chrome (`VULKAN_PARTS`); not a
  default step. Its Node and Chrome parts wait for `vulkan-1.dll`.
