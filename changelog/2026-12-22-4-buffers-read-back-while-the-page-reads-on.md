---
title: The page reads on while a buffer's bytes come home
---
A game copies a few bytes from the GPU into a staging buffer and maps it a frame later, to see what the GPU did. The
page waited for those bytes before it read the game's next command. Rise of the Tomb Raider does it with 24 bytes a
frame, and the page stood still for 13.4 of a frame's 33 ms.

- **The bytes come later than the list**, as the answers of queries do since 2026-12-20, in the order they were asked
  for. `Map` waits for the batch with the copy and for no later one. With `D3D11_MAP_FLAG_DO_NOT_WAIT` it never waits.
- **On the first mountain**, hanging on the ledge at 1280x720 on an M1: 33.8 frames a second, where it was 30.2 to 30.5.
- **`tests/run.sh d3d11queries`** (Node) and `d3d11queriesgfx` (Chrome) check it with a program of our own: copies mapped
  at once, frames later, twice, without waiting, written by the CPU meanwhile, released meanwhile, and with a lost device.
