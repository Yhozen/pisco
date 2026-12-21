---
title: "Rise of the Tomb Raider: its code builds"
---
Rise of the Tomb Raider's code builds from the user's installed GOG game (RT1, `docs/rise-of-the-tomb-raider.md`).
It is not run yet.

- **The recipe** (`recipes/rise-of-the-tomb-raider`): the installed folder is its input, pinned by its tree digest.
  The game is run unmodified with `-nolauncher` and `EnableDX12` off. GOG's stand-in for Steam's API is run as
  shipped; Galaxy's library and Tobii's are the runtime's to answer (nobody signed in, no eye tracker). It is built
  for wasm64, in 32 C files.
- **`tests/run.sh rottr`**: it checks the six images' hashes and lifts them together: 3,867,215 instructions in
  67,095 functions, 958 jump tables, 77 instructions not lifted (data decoded as code, Crashpad's crash path, and
  six `rcr` in the stand-in's C runtime). It then compiles a wasm64 module of 67 MB: 2 minutes and 1 GB on the M1,
  15 s when the C is unchanged. It skips without the game.
- **What nothing answers yet**: 212 of the 1,130 imports that go to the runtime. These are the census's 180, Bink's
  C runtime start, and Galaxy's and Tobii's libraries.
