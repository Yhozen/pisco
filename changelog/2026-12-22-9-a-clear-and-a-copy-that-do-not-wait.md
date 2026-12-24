---
title: Direct3D 11 games that clear a buffer and read one back each frame wait less
---
A Direct3D 11 program's `ClearUnorderedAccessView` of a buffer no longer makes the page wait for the GPU, and a small copy
that the program reads in the next frame comes home when the GPU has passed it, not after the whole frame.
