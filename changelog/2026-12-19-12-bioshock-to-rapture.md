---
title: BioShock Remastered reaches Rapture
---
BioShock Remastered (2016, Direct3D 11, 32 bits) was played by hand in Chrome on an Apple M1's GPU from its first
frame to its second level, with no WebGPU error: the lighthouse, the bathysphere, the ride with its film, the load
of Welcome to Rapture and the scene at the dock.

- **Speed**: 70 to 180 frames a second in the lighthouse, 29 to 37 at the dock's busiest view (1,200 to 1,280 draws a
  frame); 72 on average over a walk of 142 s at the dock.
- **Memory**: 2,115 MiB of the module's 4 GiB in the first level, 2,410 MiB in the second.
- **Saves** are kept: the level's autosave (1.03 MB) and a save by hand (1.07 MB) are listed in the main menu of a
  new run, and load.
- **Loading**: 35 s for a new game, 24 s for the second level, 44 s for a save from the main menu.
- **In a person's Chrome**: from the unpacked game, with the plain server on a fixed port and one address, and no
  flag. The menu comes 34 s after the page is opened; sound starts with the first key or click.
- Still open: the sound has not been listened to and no window on a screen was tested; nothing beyond the dock was
  played; the recipe's image of 22 GB is not built yet.

The page is [docs/bioshock.md](https://github.com/Yhozen/pisco/blob/main/docs/bioshock.md).
