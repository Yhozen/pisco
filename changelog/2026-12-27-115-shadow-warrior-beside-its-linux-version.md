---
title: Shadow Warrior is built from Steam's Linux or Mac install too
---

Steam installs Shadow Warrior Classic Redux on Linux and on a Mac with that system's own program, and `pisco install`
stopped there. Nearly all of the game is the same for every system. The recipe takes that part from what Steam has
installed now, and asks for the Windows program only: 21 MB, which Steam's console downloads. `pisco` prints the line
for it. What is built is the same, file for file.

Who gives the game's folder by hand names two now: `--input data=<folder> --input engine=<folder>/bin`, in place of
`--input game=<folder>`.
