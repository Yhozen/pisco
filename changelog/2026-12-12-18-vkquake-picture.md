---
title: vkQuake shows its picture, and runs full screen
---
vkQuake's first demo now shows in Chrome: walls, monsters and items, at about 110 frames a second on the Mac's GPU
(Apple Metal) and 12 to 20 with SwiftShader. 67 of its 77 SPIR-V modules translate (39 before); the other 10 need
buffer device addresses, ray queries or subgroups, which the device does not report, and vkQuake makes no pipeline
with them.

- **SPIR-V before naga** (`web/gpu/spirv-prep.js`):
  - input attachments are 2D images read at the pixel's own coordinates;
  - a struct whose first member is not at offset 0 gets filler members in front (naga laid it out from 0: every model
    was flat red, its fog read from the wrong bytes);
  - uniform texel buffers are read-only word buffers, each texel decoded by the bound view's format (an override the
    back end sets);
  - arrays of images or samplers are one binding per element (past the first at `@binding(901)` and up), picked by
    the index;
  - an `OpSpecConstantOp` of 32-bit scalars stays an override, computed from the others;
  - a workgroup atomic load whose value decides whether a barrier runs is a `workgroupUniformLoad`.
- **The back end** (`web/gpu/backend.js`) does not read back storage buffers every stage of a pipeline only reads.
  Before, a buffer the CPU had already written for a later frame (vkQuake's visibility buffer) was overwritten by the
  GPU's older copy, and the world drew with too few indices.
- **Windows' window messages** (`rt/gdk/window.c`): `SetWindowPos`, `MoveWindow`, `ShowWindow` and style changes send
  `WM_WINDOWPOSCHANGING`, `WM_WINDOWPOSCHANGED`, `WM_STYLECHANGING`/`WM_STYLECHANGED`, `WM_SHOWWINDOW`, and
  `DefWindowProc` answers with `WM_GETMINMAXINFO`, `WM_MOVE` and `WM_SIZE`, in Windows' order. SDL3 learns the size
  it asked for, so vkQuake's full-screen swap chain (1920x1080) matches its surface: it presents through its three
  demos in Node, strict, where it stopped after 8 frames.
- The spec: `docs/spec/recipe.md#shaders` (the new rewrites, the JSON's `readonly` and `texel`) and the host's
  duties in `docs/spec/host.md`.
- Checked: `tests/run.sh vulkan` 16 of 16; Direct3D 12's `copy` fixture in Node and Chrome; `cargo test -p
  pisco-shaders`; vkQuake in Chrome (20 shots, no WebGPU error, nothing skipped) and in Node, windowed and full
  screen. Independent reviews found an over-broad `workgroupUniformLoad` rewrite and a broken `spec` step, both
  fixed.
