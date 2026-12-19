---
title: "The picture: render scale, anisotropy, the screen's own pixels"
---
Three options of the player that leave the app as it is (`docs/rendering.md`), experimental:

- **`scale=<1..4>`**: a Direct3D 9 or OpenGL app's targets are drawn with that many texels a pixel each way. The app
  keeps the size it asked for: what it writes into a target fills its texels, what it reads back is their average.
  Narbacular Drop at 2 draws 1280x960; averaged, its 13 shots are the plain ones within 2 of 255.
- **`aniso=<2..16>`**: anisotropic filtering where the app filters a texture linearly. A sampler that takes the
  nearest texel is left alone.
- **`present=display`**: the canvas has the screen's own pixels and the frame is drawn into them by area, as light.
  The default only with a scale: the pass costs a software GPU 9 to 22 ms a frame, and is not measured on a real one.
- `web/gpu/explicit.js`, `web/gpu/ring.js`: a draw is read where it is in the ring, its bind group found by its
  ids, nothing set twice in a pass, no promise for a record that finishes at once. 2,000 draws a frame: the page's
  thread works 6.5 ms a frame, was 13.2. The frame rate on the software GPU, which is the limit there, is the same.
  The old draw and reader stay beside them: `SW_GPU_DRAWS=before` takes them, in the page and in Node, to tell a
  fault of the new path from one of the rest. The fixture draws the same pixels on both.
- With no option the frames are the same bytes as before. A Direct3D 9 program of our own checks all of it
  (`tests/run.sh picture`). Measured on a software GPU only: no frame rate of a real GPU yet.
