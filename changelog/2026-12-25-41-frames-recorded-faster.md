---
title: Less work for each frame's records
---

The page's thread turns what a Direct3D game draws into WebGPU's calls. A program of our own draws a frame with a game's counts,
2,353 draws in 830 passes. What changed, measured on an M1:

- Which buffer an address is in is looked up in a table of numbers, and a buffer made or destroyed is found in it the same way.
  With 200 buffers made and released in a frame, among 3,000, the thread took 22.0 ms a frame and takes 16.4.
- A target's view and its place in a pass are made once and kept with the texture, not made for each pass: 11.5 ms a frame,
  now 10.8.
- The blend constant and the stencil reference are set for a draw that reads them, not at the start of every pass: 10.6 ms.
- A buffer's size and the largest texture's are kept, not asked of WebGPU at each draw: 10.3 ms.
- What a draw's bindings were worked out to is kept when other textures and buffers are made or destroyed. A frame that makes
  and releases 20 buffers between its draws took 12.6 ms and takes 11.0; one with 200 took 14.9 and takes 13.7.
