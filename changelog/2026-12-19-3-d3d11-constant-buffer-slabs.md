---
title: "Direct3D 11's constant buffers cost what they are used for"
---
A Direct3D 11 game can now make tens of thousands of constant buffers. BioShock Remastered makes 50,176 and ran out of
memory at its 3,685th: each one had up to 1 MiB of its own from the start, and 64 KiB more on the GPU.

- **Slots from shared slabs.** A constant buffer has no memory until it is first written or bound. Then it gets one
  slot of its size, cut from a slab of 4 MiB that is one GPU buffer for many. Each time the game writes it again while
  the GPU may still read it, it gets another slot and the old one is reused once the GPU is done with it, so the
  game's thread does not wait. On a program of our own that makes 50,000 constant buffers and writes a fifth of them
  3,072 times a frame (`fixtures/d3d11-many/cbs.c`), the buffers take 12 MiB in 3 slabs and the page makes 12.2 MiB
  of GPU buffers; before, the program ran out of memory at its 14,087th buffer. Every cell of its frame is right.
  BioShock Remastered goes on to its frames in Node: its 9,728 written constant buffers fit in one slab.
- **Other buffers made without data** get their memory when first used, and only buffers that hold constant buffers
  get the 64 KiB past their end on the GPU.
- **No wait for a full arena of tables.** The tables a draw writes went into one arena of 4 MiB, and a full one waited
  for the GPU; the context now goes on in another.
- **`SW_D3D11_STATS=1`** says the memory buffers take and how often the context waited for the GPU, and both back ends'
  `gpu sent:` line now ends with the GPU buffers the page makes.
