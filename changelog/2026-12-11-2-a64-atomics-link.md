---
title: "AArch64: the LSE atomics link as wasm"
---
A lifted `cas`, `swp`, `ldsmax`, `ldsmin`, `ldumax` or `ldumin` did not link as wasm: clang took the alignment of `G`
(1) for the address, and called `__atomic_compare_exchange`, `__atomic_load` and `__atomic_exchange`, which wasm has
not got. `MP` in `rt/linux-a64/a64.h` (and a2c's `a2c-rt.h`) now says the address is aligned to its size, as an A64
atomic's must be (else it faults; wasm's traps). `tests/run.sh a64insn` links them (`intlink` is off
`tools/proofs/a64/known.txt`); `tests/run.sh cost` and `perf` (perf32, bench) against `main` pass.
