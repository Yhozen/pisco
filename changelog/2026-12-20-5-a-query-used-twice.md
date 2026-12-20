---
title: A query used twice before it is answered, and a lost GPU device
---
Games ask the GPU how much of a thing can be seen (an occlusion query) and leave out what is hidden. Two mistakes in the
answers are mended, for Direct3D 11 and 12 and Vulkan:

- A query begun a second time in the same batch of work got the sum of both counts. Each use now has its own.
- When the browser's GPU device was lost while an answer was on its way, the page stopped reading the app's work and the
  app waited for ever. It now gets its answers, every draw counted as seen.

`tests/run.sh d3d11queries d3d11queriesgfx`, on a program of our own that asks in a dozen ways.
