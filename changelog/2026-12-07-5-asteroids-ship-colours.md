---
title: Asteroids' ships, measured
---
Asteroids' ships looked paler in Wine's picture than in ours, and ours glowed. Measured pass by pass, nothing was
wrong on our side. The scene under the ships is Wine's to within 3 levels: the red ship's (8.48, 1.10, 1.08),
tonemapped, is (249, 165, 163), and Wine shows (250, 164, 166). The glow is the engine's bloom, which adds
(5.1, 0.67, 0.61) there. Wine's picture has no bloom. The editor's own thumbnail of the ship's material, made on
Windows, has a glow of the same hue as ours.

- **`&passprobe=<s>@<u>,<v>;...`**: the page logs one frame's full-screen draws: their targets, textures and
  constant buffers at the given points (`web/gpu/probe.js`).
