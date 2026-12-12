---
title: The point-size rewrite keeps clip distances, and image copies between array and 3D images take every layer
---
`web/gpu/spirv-prep.js` now takes an access chain for `gl_PointSize` only when the index after its arrays' indices is
the point size's member and nothing follows it, so a shader's writes of `gl_ClipDistance[1]` and `gl_CullDistance[1]`
stay (before, any chain into `gl_PerVertex` that ended in index 1 lost its store).

`vkCmdCopyImage` in `rt/windows-x64/vulkan_cmd.c` copies between a 2D array image and a 3D image as
VK_KHR_maintenance1 says: each layer to or from its own depth slice, as many as the 2D side's layer count. Before, a
3D image's whole box went into one layer, and layers went to the same slice.
