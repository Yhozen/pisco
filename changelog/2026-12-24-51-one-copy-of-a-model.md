---
title: Direct3D 11 keeps one copy of a buffer that is written once
---

A Direct3D 11 buffer of the default kind, such as a game's models, had room for two copies, so that the program could
write it again while the graphics card reads the old bytes. Most are never written again. They now have one, and get
the second at the first such write.

Gothic 1 Remake: Nyras Prologue: 13,602 such buffers take 384 MiB instead of 766, and as much less on the graphics card.
