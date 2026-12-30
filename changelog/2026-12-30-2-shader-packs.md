---
title: A Vulkan app may use more of what a shader can say
---
Horizon with the shader pack Complementary drew a black world. With the pack's shaders translated ahead it now has its
light and shadows. What was in the way was not Horizon's:

- **A logical and or or of vectors** in a Vulkan shader, which 23 of the pack's 109 shaders have.
- **A texture read inside an `if`** in a pixel shader, which Vulkan allows and WebGPU refuses unless told.
- **Eight color targets together with buffers and images** in one pass: wgpu had made it three.
- **A slow pipeline ended the app** when it held the next image back for more than a second.

A pack the player adds is still not drawn: the page does not translate a Vulkan shader made while the app runs.
