---
title: Strife no longer fills its memory
---

Strife's practice match stood still a minute or two after it began, with all 4 GB of memory that a 32-bit program can have in
use. The game itself needs 0.8 GB. The rest was ours, and two things are mended:

- **A large file a program maps** is no longer copied whole. Strife looks at its archive of 1.8 GB a part at a time, and now only
  those parts are in memory. This is for files of 64 MiB or more that are only read, in 32-bit and 64-bit Windows apps.
- **Threads that have ended** in a 32-bit app are used again. Strife starts one for each server name it looks up, some fifteen a
  second, and the stack of each, 1 MB, was kept.

The match now goes on, with 1.3 GB in use. It draws 50 to 59 frames a second at its start on an RTX 5080 Laptop, and 33 to 37 after some
minutes. So far the bots have played it and no person has.
