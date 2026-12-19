---
title: "BioShock Remastered past its device: what stops it next, and the three causes fixed"
---
The game still stops where it did, with the memory full of its 50,176 constant buffers. With the buffers' rings cut
to 16 KiB by hand, a trial that is not in the code, its start was followed to the end: it shows frames, 74,517 of
them in a run in Node (`docs/bioshock.md`).

- **A large-address-aware exe is given regions up to 4 GiB.** Every 32-bit app's `VirtualAlloc` ended at 2 GiB.
  BioShock's exe is marked `IMAGE_FILE_LARGE_ADDRESS_AWARE`; the HLSL compiler it carries answered "out of memory"
  for the first shader compiled from source, and the game used the blob it did not get. Other exes keep 2 GiB.
- **`OpenThread`**: a handle to a thread by its id (Bink asks for its own). **`SetMenu`** and **`GetMenu`**: a window
  has no menu here, and giving it none succeeds.
- **Counted**, for whoever makes the buffers cost less: the game writes 9,728 of its 50,176 constant buffers and 15
  other buffers, 383 writes a frame; with rings of 16 KiB the runtime waits for the GPU 12 times a frame.
- The list of threads `OpenThread` looks in takes no block of the app's heap for its first 64: a block there moved
  Tag's recorded trace, as the registry's values did in the pull request before.
