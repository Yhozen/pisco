---
title: Direct3D 12's ray queries
---
Shaders that trace rays with HLSL's `RayQuery` (DXR 1.1) run on the native host, on Vulkan and on Direct3D 12. Our test program
prints the same there as on NVIDIA's and Intel's own drivers. No game with it was tried yet, and games that use
raytracing pipelines (`DispatchRays`) need more.

Two faults that had nothing to do with rays were found on the way and are gone, for every game with shader model 6:

- A negative number turned into an integer was 0, and signed `min`, `max` and `clamp` took negative numbers for large ones.
- A shader with a buffer it only writes was refused.
- [How it works](https://github.com/Yhozen/pisco/blob/main/docs/native-host.md)
