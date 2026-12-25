---
title: Large buffers past the tenth
---

Chrome lets a shader have 10 storage buffers on a Mac. A Direct3D 11 shader with more read the others as uniform
buffers, which end at 64 KB: a draw with a larger one was left out. Gothic 1 Remake: Nyras Prologue has a compute shader
with one of 192 KB, twice a frame. Such buffers are now read through a texture, which has room for any of them. An app's
image has to be built again to have this.
