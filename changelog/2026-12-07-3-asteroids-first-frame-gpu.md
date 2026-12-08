---
title: Asteroids draws
---
ezEngine's Asteroids draws its frame in headless Chrome: the rocks and the four ships where Wine's picture has
them. It drew black, because WebGPU refused most of each frame. The back end now reads a depth buffer that a
shader samples as a float texture through a copy. It folds a pixel shader's 17 textures under WebGPU's limit of 16
where several are the same view or empty. Empty slots read zeros, as in Direct3D 11. Two fixes in `d3d11.c`:
a stage's table is as long as the registers its shader declares, and structured buffers' `BufferEx` views are
sent as buffers.
