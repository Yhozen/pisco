---
title: games you have on Steam
---
`pisco` finds a game's files in your Steam library: `pisco install daggerfall` needs no path now. A recipe says which
Steam app ships its input ([docs/spec/recipe.md](https://github.com/Yhozen/pisco/blob/main/docs/spec/recipe.md#steam)).

- **`pisco steam`** lists your Steam libraries and, for each such app, whether Steam has it, where, and whether it
  is the version the recipe was checked with.
- **On a Mac**, where Steam does not install a Windows game, Steam's console can still download one you own
  (`download_depot`, the line `pisco steam` prints). `pisco` finds it there.
- **Nothing leaves your computer**: `pisco` reads Steam's files and nothing else of Steam's, and the game is built
  on your computer. Only the publisher could let PISCO hand you a build directly
  ([docs/research/steam.md](https://github.com/Yhozen/pisco/blob/main/docs/research/steam.md)).
- Checked against a Steam laid out by the tests, not yet against a real one.
