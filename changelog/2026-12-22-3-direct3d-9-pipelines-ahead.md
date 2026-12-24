---
title: "Direct3D 9 games: pipelines made ahead, less work for the GPU"
---
A Direct3D 9 or OpenGL game no longer stops at each new kind of draw while the GPU compiles it, one after another.

- **Pipelines in the background.** A draw waits for its own only, and those the next draws need are asked for together
  with it. `SW_GPU_DRAWS=before` is the old way.
- **A recipe can ship the list** of the pipelines a game draws with (`[shaders] pipelines`, state and hashes only): they
  are made while the game loads. San Andreas has one, of 393.
- **Shadow volumes write no colour.** A draw whose blending leaves the colour as it was is made without either. The
  picture is the same.
- **`aniso=1`** turns off the anisotropic filtering a game asks for: about 30% less time a frame for San Andreas where
  there is no GPU.
- **Less behind on a slow GPU.** One frame waits for it, not three, while it is more than 20 ms behind: what the player
  does shows two frames sooner.
- **`QueryPerformanceCounter` to the microsecond** in 32-bit apps. It moved by whole milliseconds.
