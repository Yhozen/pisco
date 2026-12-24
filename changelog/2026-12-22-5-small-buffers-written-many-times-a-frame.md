---
title: A small buffer written many times a frame no longer waits for the GPU
---
A Direct3D 11 buffer that is not dynamic had two places in memory. A game that writes one a third time before the GPU
has read the first waited until the GPU had caught up. Rise of the Tomb Raider does it with one buffer of 64 bytes, and
waited twice a frame, 11.5 ms each.

- **Such a buffer moves**, the first time it would wait, to the memory that constant buffers share, and has a new place
  at each write. At most 16 MiB of places may wait for the GPU so; then the game waits for the oldest.
- **On the first mountain**, at 1280x720 on an M1: 35 frames a second, where it was 33.8 to 34.0. The GPU is now busy
  96 % of the time.
- **`tests/run.sh d3d11cbs`** (Node) and `d3d11cbsgfx` (Chrome) check it with two new programs of our own.
