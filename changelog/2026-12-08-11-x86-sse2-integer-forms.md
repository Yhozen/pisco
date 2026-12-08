---
title: SSE2 integer instructions checked on the CPU
---
153 SSE2 integer forms join the single-instruction test (`tests/run.sh insn`), run on the CPU and as wasm against
Intel's manual written as C
([docs/research/formal-verification.md](https://github.com/Yhozen/pisco/blob/main/docs/research/formal-verification.md#sse-and-avx-forms)).

- **Covered**: wrapping and saturating adds and subtracts, averages, compares, the multiplies and `pmaddwd`,
  `psadbw`, minimum and maximum, shifts by immediates and by a register at and past the lane's width, byte shifts,
  packs with saturation, unpacks, `pshufd`, `pshuflw`, `pshufhw`, `shufps`, `shufpd`, `pmovmskb`, `movmskps`,
  `pextrw`, `pinsrw`.
- **Found**: nothing. Faults planted in `psrad` and `packuswb` are caught.
