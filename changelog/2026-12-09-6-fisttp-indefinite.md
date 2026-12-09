---
title: fisttp stores the integer indefinite
---
`fisttp` of a value out of its store's range, a NaN or an infinity was a C conversion: undefined, and as wasm it
saturated. It now stores the integer indefinite (0x8000, 0x80000000, 0x8000000000000000), as the CPU does and as
`fist` already did; `tests/run.sh insn32` lists 73 x87 forms, not 76.

- **The speed gate**: the cost table changes in the three `fisttp` forms only; `perf32` and the games measured
  within their noise, both games' traces as recorded.
- **`fscale` stays listed**: the same kind of fix for an infinite or NaN count changed Tag's recorded trace (a few
  Direct3D calls more or fewer), so it waits for a check against Wine.
