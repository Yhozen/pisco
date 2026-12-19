---
title: "Direct3D 11's dynamic buffers cost what they are used for"
---
BioShock Remastered makes 1,363 dynamic vertex and index buffers, 81 MiB by their sizes. Each had a ring of up to
1 MiB of its own, and as much on the GPU: 1,245 MiB of the 4 GiB a 32-bit game has. In the level, the game's module
memory was 3,677 MiB; it is 2,370 MiB now.

- **Slots from the slabs.** A dynamic vertex, index or constant buffer of up to 4 MiB now takes its slots from the
  same slabs as constant buffers: one slot of its size at a time, and another when the game discards it while the
  GPU may still read it. On a program of our own that makes 1,400 such buffers, 83 MiB, and writes 66 of them each
  frame (`fixtures/d3d11-many/dyn.c`), the module's memory is 140 MiB where it was 1,449, the page makes 110 MiB of
  GPU buffers where it made 1,416, and the program no longer waits for the GPU. Its frame is the same.
- **Slots come back.** Whether the GPU had run a batch was judged from positions in the GPU ring that wrap at 4 GiB.
  Past 2 GiB of textures sent, every batch looked unfinished, and no slot was reused: the game held 550,000 constant
  buffers' slots it no longer used. That is fixed, and a staging texture's read back is checked the same way.
- **Less work at each write the page is told of.** The page kept which parts of a buffer the GPU has current one
  block of 256 bytes at a time, and a dynamic buffer of 1 MiB written and drawn a few hundred times a frame cost it
  4,096 steps each time (11 % of the page's thread in the game's first level). It now passes 64 blocks at a time
  where it can: on a bench of that pattern, 4.6 to 6.7 ms a frame where it took 7.6 to 11.9.
- **`SW_D3D11_STATS=1`** also says where the program's memory is (the heap, `VirtualAlloc`, file mappings, Direct3D
  11's own by kind) and how often dynamic vertex and index buffers are written: in the game, 26 of the 1,363 more
  than once, 339 writes a frame in the level.
