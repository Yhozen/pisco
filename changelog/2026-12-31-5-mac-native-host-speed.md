---
title: The native host is as fast on a Mac as it was
---
Since Gothic's Direct3D 12 work the native host holds small lists of commands back while the GPU has work, and sends them together. That
is for games with a hundred of them a frame. On a Mac it cost a game with few a fifth of its speed.

- **On a Mac lists are held back only once 24 submissions wait.** Horizon's forest on an M1, without rays: 454 and 459 frames a second, 343 and
  361 before. vkQuake's demo: 1,216 to 1,236, 1,131 to 1,144 before.
- **With ray traced shadows it is about the same:** 49 frames a second in one flight, 47 before.
- **Windows and Linux are as they were.**
