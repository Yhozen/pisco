---
title: "A block-compressed texture's write read at its own length; a capture that a session's shot starts"
---
- **The page's back end read a block-compressed texture's write as four times its bytes** (`web/gpu/explicit.js`):
  the record's height is in texels and its pitch is a row of 4 x 4 blocks. In a run it read past the record and
  counted four times the bytes in `sent ... textures`. In a replay of a capture (`tools/gpu-replay.mjs --chrome`),
  whose memory ends where the GPU ring ends, it stopped the page with a `RangeError`: a capture of a Direct3D 11
  game's level could not be drawn again. Only Direct3D 11's runtime writes such textures. The other places that
  multiply a pitch by a height were read: the null back end, the capture and Direct3D 12's textures count rows of
  blocks already, and a texture is read back only when its texels are not compressed.
- **`SW_GPU_CAPTURE_AT=<name>`**: with `SW_GPU_CAPTURE`, the frames after a session's `shot` of that name are
  captured, in place of a count of presents (`SW_GPU_CAPTURE_FROM`), which is not the same twice on the host's
  clock. In Node and in the page.
- **`fixtures/d3d11-formats`** has a BC3 texture of 2048 x 4096 (8 MiB, two records) and shows it; its test draws a
  capture of two frames again in Chrome (`tests/run.sh d3d11formatsgfx`: fails without the fix), and in Node a
  capture started by a shot (`tests/run.sh d3d11formats`).
