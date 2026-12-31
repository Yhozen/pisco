---
title: Hardware ray tracing
---
pisco can use a graphics card's ray tracing now. No browser has it, so there is a third host beside the browser and
Node: the same drawing code on wgpu, a WebGPU in Rust, on Vulkan or Direct3D 12. The first to use it is vkQuake: the light
of its rockets and explosions stops at walls, doors and models.

- Compared with the real vkQuake on Windows, on the same RTX 5080 Laptop: 116 of 120 pictures are the same; the other
  four differ without the shadows too. There it runs its demo at about 380 frames a second with the highest shadows, 1280x720.
- It is for tests so far: no window, no sound. Games with Direct3D 12's ray tracing come next.
- [How it works](https://github.com/Yhozen/pisco/blob/main/docs/native-host.md)
