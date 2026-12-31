---
title: The bytes a frame sends, through mapped buffers
---

A game sends the graphics card hundreds of small pieces of data a frame. The page handed each to the browser's `writeBuffer`,
which copies it more than once. Now it copies them into buffers of its own that stay mapped, and the graphics card takes them
from there, in the same order.

- In Gothic 1 Remake's demo (360 to 400 writes, 6 MiB a frame, on an M1) sending took 2.8 to 3.3 ms of a frame and takes 1.0
  to 1.2. The page's work in a frame fell by about 2 ms, by 3.5 in the frames with most draws.
- The frames were not shorter there: the graphics card is the limit at those views. It helps where the page is.
