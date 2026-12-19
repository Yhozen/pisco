---
title: "Windows programs see video memory, and BioShock's flames are sharp"
---
DXGI told every program that the graphics card has no memory of its own, which is right for a console only. A game may
size its texture streaming by that figure: BioShock Remastered takes three quarters of it, so its budget was 0 and
nearly every texture of its first level stayed at 64 texels. The flames near the player were soft squares. A desktop
program is now told 1 GiB if it is a 32-bit one and 4 GiB if it is a 64-bit one, by `GetDesc` and by
`QueryVideoMemoryInfo`.

- In one run up to the surface the game opened 23 of its files of larger mips and replaced 24 textures, where it had
  replaced none: 30 block-compressed textures have a short side over 64, where 6 had. That is 35 MiB more on the GPU.
- `fixtures/d3d11-many` checks the figure and that the budget is the same, for both widths.
