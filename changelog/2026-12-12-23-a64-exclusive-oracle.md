---
title: "AArch64 tests: the exclusive stores against Unicorn"
---
Tests only: nothing in `rt/` or the lifters changes.

- **Exclusive stores:** `stxr`, `stlxr`, `stxrb`, `stlxrb`, `stxrh`, `stlxrh`, `stxp` and `stlxp` were checked only
  against their own statement, since Unicorn's monitor fails a store with no exclusive load before it. `emu.c` now
  runs the matching exclusive load (`ldxr`, `ldxrb`, `ldxrh` or `ldxp` of the same address, into x9 and x10, put
  back after) before each, so Unicorn checks the store's data and status as for any form. The 8 forms leave
  `UNICORN_WRONG`: 55 forms take the statement in place of Unicorn, from 63. `check.sh test`: 0 differ.
- A store with no exclusive load before it still fails on hardware and succeeds in the lifter's one-thread model;
  nothing checks that path.
