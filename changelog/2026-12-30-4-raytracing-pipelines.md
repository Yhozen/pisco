---
title: Ray tracing pipelines, and Metro Exodus lit by them
---
A Direct3D 12 game may trace its rays with a pipeline of its own shaders (`DispatchRays`, DXR 1.0). On the native host that works now, and
the 2019 Metro Exodus lights its first tunnel with it: about 60 frames a second at 1920x1200, ray tracing on Ultra, on an RTX 5080 Laptop.

- **The light is the real game's.** Pictures of the tunnel differ from the real one's by 2 to 4 steps of 256 on average; the real
  one's differ from each other by 2 to 4 too.
- **A program of our own prints what NVIDIA's and Intel's drivers do:** hit groups, any-hit shaders that refuse a hit or end a ray, two kinds of
  rays, and a hit shader that traces again.
- **Copies between buffers may begin at any byte** and have any length, as Direct3D has them.
- **Four of the game's shaders** that wgpu refused are drawn with.

The mist on the mask has darker dots than in the real game; why is not known. Callable shaders and boxes are not there.
