---
title: Horizon with ray traced shadows
---
Minecraft rewritten in Rust, its Windows program recompiled, now traces the shadows of the sun and the moon on the native host. On an M1 the
picture is that of its own macOS build: 0.2 % of the pixels compared differ.

- **Any Vulkan program drawn through wgpu** can use ray queries now: they are given to functions there, and structures are compacted.
- **The processor and the GPU work at once.** A program that times its frames waited for each one to be done. Horizon's benchmark went from 254 to 446
  frames a second without rays, and from 42 to 50 with them.
- **Rays on a Mac miss nothing any more:** wgpu did not put the builds of structures in order there. PISCO builds it with a small patch.

No GPU with hardware for rays was tried with it yet.
