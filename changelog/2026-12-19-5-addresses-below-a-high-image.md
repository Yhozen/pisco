---
title: "A 32-bit program linked high has 257 MiB more to use"
---
BioShock Remastered's exe is linked at `0x10900000`. A 32-bit app's images stand in the module's memory at their own
addresses, so 257 MiB below the exe held nothing, out of the 4 GiB there are.

- **The heap has them now.** It fills the range below the images first, then asks for new memory. The game's first
  level takes 2,113 MiB where it took 2,370, and its menu 257 less as well. A program linked at `0x400000`, as most
  are, has no such range, and its blocks stay at the addresses they had.
- **What fills a 32-bit app's memory** is in the `SW_D3D11_STATS=1` report: the images, the app's blocks by size, the
  runtime's own, the free ones. In that level 1,711 MiB are the game's blocks and 220 the runtime's; no copy of a
  texture is among them.
