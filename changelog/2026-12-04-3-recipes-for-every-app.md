---
title: a recipe for every app that runs
---
Stockfish, the PS5 raymarching demo and Daggerfall ran, but with no recipe: `pisco build` could not make their
images, and the catalogue listed them apart. Each has a recipe now.

- **Stockfish 19** (`recipes/stockfish`): its release zip, fetched from the project's GitHub release after asking
  and checked by its sha256. `pisco run` runs its bench: 2,497,913 nodes, the number the release publishes.
- **The PS5 demo** (`recipes/ps5-raymarch`): its v1.4 zip, fetched from its author's release. `pisco build` makes PS5
  images: the package's folder is the app's `/app0`, as on the console. Its smoke test (180 frames, its three
  scenes) passes through `pisco run`.
- **Daggerfall** (`recipes/daggerfall`): Steam's `DAGGER` folder, as it is. `pisco build` makes DOS images: the
  program compiled for the DOS runtime, laid out above its first megabyte, with HMI's sound drivers lifted with it.
  Not checked with Steam's copy yet: only Bethesda's 1996 CD files were on hand, and that older `FALL.EXE` stops
  before its first picture, built either way.
- `tests/run.sh stockfish ps5raymarch daggerfall` builds and runs each when its files are there.
