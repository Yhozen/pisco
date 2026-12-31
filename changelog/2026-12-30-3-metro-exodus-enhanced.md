---
title: Metro Exodus Enhanced Edition, lit by ray tracing
---
A game that does not start without ray tracing hardware now runs: its menu, a new game, the flight over Moscow and the first tunnel, on
the native host with an RTX 5080 Laptop. In the tunnel it makes 49.5 frames a second at 1920x1200.

- **It looks like the real one there.** Pictures of the tunnel differ from the real game's by 2 to 4 steps of 256 on average; the
  real game's differ from each other by 2, as the hands and the snow move.
- **All its shaders are translated:** 18,044 of DXIL 6.5, with ray queries, 16-bit numbers and questions to a wave.
- **The native host is faster.** The GPU's calls have a thread of their own, and a shader's constants that move need no new bind group: from 28 to
  50 frames a second here.
- **A shaft of light was missing** until a loop counter that wgpu adds was left out: NVIDIA's compiler lost values with it.
- **A 64-bit game has the real screen's sizes** in the native host's window, and `ResizeTarget` acts.

It was played by scripts and not past the first tunnel. Its texts are Ukrainian where the real one's are English, as in the 2019 game.
Tessellation is off. The real game's own speed could not be measured.
