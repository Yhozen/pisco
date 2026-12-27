---
title: The Windows files, where Steam has a game's Linux build
---

Some games have a build each for Windows, Linux and the Mac, and Steam installs the one for your computer. `pisco` took that
folder and stopped at a missing `.exe`, even with the Windows files downloaded beside it.

- When a recipe names the Windows depot, an install without it is passed over, and the downloaded depot is taken
- With only the other platform's install there, `pisco` says so and gives the line for Steam's console that downloads the
  right files. `pisco steam` says the same
- `pisco` now says why it took a folder

This chooses files only. What a game asks your Steam at its start is as it was.
