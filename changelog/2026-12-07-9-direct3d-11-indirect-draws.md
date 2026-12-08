---
title: Direct3D 11's indirect draws
---
Direct3D 11's `DrawInstancedIndirect` and `DrawIndexedInstancedIndirect` draw, with their arguments read on the
GPU, where a compute shader may have written them; `DispatchIndirect` no longer waits for the GPU. ezEngine's
Testing Chambers stopped at its first frame of the scene for want of them. Every Direct3D 11 method ezEngine's
renderer calls now has an answer, and 21 more of the methods no app had reached do too. The geometry shaders stay
refused: in ezEngine they draw only the loading material and debug meshes. Node no longer counts block-compressed
and 8- and 16-bit texture uploads as inconsistent.
