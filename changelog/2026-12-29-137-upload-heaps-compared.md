---
title: Metro Exodus runs at 59 frames a second on Direct3D 12
---
The opening of Metro Exodus on Direct3D 12 went from 39 to 59 frames a second, at its highest quality, at 1920x1080 on a laptop's RTX
5080. Its menu went from 51 to 100.

- **The page sent the same bytes again and again.** The game writes a frame's numbers into a few buffers, and each of its 18 lists of
  work reads most of them. 88 MiB went to the graphics card each frame, where 6 had changed. Now only what changed is sent.
- **Every Direct3D 12 app on a PC gets this.** An app needs no change.
- **The picture is the game's.** For the first 30 seconds ours differs from the real game's by 2 to 3 steps of 255. The game with
  its own tessellation on differs from itself without by 4 to 5.
