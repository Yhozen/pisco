---
title: Threads no longer wait for each other at the heap
---
A 64-bit Windows program's threads each keep their small freed blocks for the next one of that size. Before, every block took
two locks of the whole process.

- A test of ours with eight threads takes 123 ms and not 290.
- Horizon, with that and fewer workers: 59 of the display's 60 refreshes a second have a new frame, from 56 to 57, and
  frames of over 33 ms went from 3 % to under 1 %.
