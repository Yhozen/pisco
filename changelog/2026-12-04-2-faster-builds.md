---
title: builds two times faster, and a build in the page measured
---
`pisco build` of Narbacular Drop now takes 92.8 s with an empty cache, against 210.0 s before, on the same 4-thread
machine.

- **Why it was slow**: one of the game's functions became 1.8 MB of C, and clang's time on one function grows
  faster than its size. Compiling it took 150 s, three quarters of the build.
- **What changed**: the lifter writes such a function as parts that run in turn. The slowest of the 16 pieces now
  compiles in 29.5 s instead of 186.8 s. The game's files and its recorded session are unchanged.
- **A build in a browser tab, measured**: the lifter, clang, innoextract and cabextract run as WebAssembly in
  Chrome. Narbacular Drop was built in a tab from its installer, and the result plays its session. Building in the
  page is in the backlog for now ([docs/research/builder-in-the-page.md](https://github.com/Yhozen/pisco/blob/757f406bde55/docs/research/builder-in-the-page.md)).
