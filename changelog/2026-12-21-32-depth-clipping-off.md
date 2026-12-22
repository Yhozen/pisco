---
title: "Direct3D 11: depth clipping can be off"
---
A pipeline with `DepthClipEnable` off draws triangles nearer than the near plane or past the far one, with their depth
clamped to the viewport's range. Shadow maps are drawn so. The field was ignored, and such triangles were cut. It is
now WebGPU's `unclippedDepth`, where the device has `depth-clip-control`. Where it has not, the log says once that they
are cut. Direct3D 12 and Vulkan pipelines take the same path; only Direct3D 11's was tested.
