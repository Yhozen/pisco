---
title: Testing Chambers exits cleanly
---
After Escape, Testing Chambers asserted as it exited (`Allocator 'GALDevice' leaked 4 allocation(s)`): the shader
permutation whose geometry shader we refused was left half made. A geometry shader is now made, and a draw with one
bound is skipped (WebGPU has no geometry stage). The exit then waited for ever: while the engine unloaded its
plugins, a subsystem of `ezUtilities.dll` started again and waited for a resource that would never load. On Windows
that DLL is freed with the last plugin that imports it; our loader never freed the DLLs a plugin imports. Each
importer now holds a reference, as Windows counts them, and `fixtures/dll` checks it. The session ends with status 0.
