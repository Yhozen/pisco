---
title: Direct3D 11, the fixtures
---
Four small Direct3D 11 programs of our own, the yardstick for Direct3D 11 on the Windows x64 runtime: a triangle,
a textured cube with a depth buffer, render to texture with blending, and a compute shader that prints its
numbers. Their HLSL is compiled to shader model 5.0 by Microsoft's compiler under Wine, so their bytecode is what
games ship. Under Wine on llvmpipe each draws its picture and prints the same checksums on every run.

- `fixtures/d3d11`: the programs, their shaders and `hlslc.exe`, a small compiler driver of ours
- `tests/run.sh d3d11`: built, run under Wine, compared with `fixtures/d3d11/expected.txt`
