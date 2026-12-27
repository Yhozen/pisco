---
title: Shadow Warrior takes its data from Steam's Linux or Mac install
---

Steam installs Shadow Warrior Classic Redux on Linux and on a Mac with that system's own program, and `pisco install`
stopped there. Nearly all of the game is in one depot for every system. The recipe takes that from what Steam has
installed now. Only the Windows program is still to get: 21 MB, with one line in Steam's console, which `pisco` prints
(`docs/shadow-warrior.md` has it too). What is built is the same, file for file. It was tried with folders laid out as
Steam's, not yet with a Steam on Linux or a Mac.

Who gives the game's folder by hand names two now: `--input data=<folder> --input engine=<folder>/bin`, in place of
`--input game=<folder>`.

For any recipe: an input that a `copy` step places is looked for in Steam as the first input is. When it is not there,
`pisco` says how to get it, and when Steam has another version of it than the recipe's, it says that.

`tests/steam.sh` prints the end of a page's output and its status when the page is not as expected.
