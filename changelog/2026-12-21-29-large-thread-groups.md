---
title: "Compute shaders with up to 1,024 threads a group"
---
The page took WebGPU's default limits for a compute shader's thread group: 256 threads and 16 KiB of memory for the
group. Direct3D 11 allows 1,024 and 32 KiB. The page now asks for that, or for what the graphics adapter has. In Rise
of the Tomb Raider's exe 24 of 196 compute shaders have more than 256 threads a group and 2 more than 16 KiB. Where an
adapter has less, the log names the shader and the limit.
