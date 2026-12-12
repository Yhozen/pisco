---
title: Tests for the point-size rewrite and for copies between array and 3D images
---
`tests/spirv.mjs` (a default step, `tests/run.sh spirv`) builds vertex shaders that write every member of
`gl_PerVertex`, plainly and through `gl_out[]`, and checks that `web/gpu/spirv-prep.js` removes the point size's write
and nothing else. Two cases are listed in `tests/spirv-known.txt`: today the rewrite also removes the writes of
`gl_ClipDistance[1]` and `gl_CullDistance[1]`, because it takes any access chain that ends in index 1 for the point size.

`fixtures/vulkan/vkcopy.c` copies a 2D array image's three layers into a 3D image's three slices and back
(VK_KHR_maintenance1), and `fixtures/vulkan/expected.txt` has the line a Vulkan driver prints for it (Mesa's lavapipe).
Today `rt/windows-x64/vulkan_cmd.c` copies one layer or one box, so the Chrome part of `tests/gfx/vulkan.sh` prints
"no" there until the fix that follows; the Node part leaves the line out, as it does every line with checksums.
