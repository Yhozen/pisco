---
title: Direct3D 11's levels, arrays, multisampling and queries
---
Direct3D 11 makes a texture's levels (`GenerateMips`), clears unordered access views, draws into one slice of an
array or a cube, multisamples with 4 samples and resolves for real, answers queries without waiting for the GPU
(occlusion queries count samples), and reads its bound state back for apps that save and restore it. Two fixtures
more draw in headless Chrome what they draw under Wine, within 2 levels of 255 at every pixel, and print the same
numbers.

- `rt/windows-x64/d3d11.c`: `GenerateMips`, `ClearUnorderedAccessView*`, `ResolveSubresource`, queries, the `Get`
  methods; geometry shaders and deferred contexts refused with `E_NOTIMPL`
- `web/gpu/backend.js`: `L_RESOLVE`, `L_GENERATE_MIPS`, `L_CLEAR_UAV`; slices and levels as targets
- `tests/run.sh d3d11`: the `textures` and `msaa` fixtures
