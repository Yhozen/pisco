---
title: "AArch64: Darwin's thread pointer, and no undefined behaviour in the lifted C"
---
- **Thread pointer:** `svc #0x80` with X16 0x80000000 (xnu's platform call) now does what current xnu's
  `platform_syscall` does, in `rt/linux-a64/sys.c` and `tools/multiisa/a2c/a2c-rt.c`: code 2 (X3's low 32 bits)
  stores X0 as TPIDRRO_EL0, any value, for libpthread's `_pthread_set_self`; code 3 reads it back; other codes
  change nothing. Nothing set it before, so `mrs tpidrro_el0` always read 0. Every other `svc #0x80` still stops
  the program. `tests/run.sh a64svc`: 10 of 10 cases as xnu (9 before).
- **Undefined behaviour in C:** the 16 forms `tools/proofs/a64/ubcheck.h` found no longer have any, in
  `crates/lifter/src/a64.rs` and `tools/multiisa/a2c/a2c.py` alike: 16-bit `mul`, `mla` and `mls` multiply as
  `u32`, `abs` negates the unsigned lane, `smlal` and `smlal2` add in unsigned, `saddw` and `ssubw` add and
  subtract as `u64`, and `rt/linux-a64/a64.h`'s `LQDMULH` (`sqrdmlah`, `sqrdmlsh`) multiplies by a power of two
  in place of a shift. Their `known.txt` lines are gone.
- **Speed:** wasi-sdk 34's clang 23.1, the project's compiler, writes byte-identical objects for the changed forms
  before and after at `-O1`, `-O2` and `-O3` (checked in review, at build-app's and build.rs's flags); clang 18 here
  writes the same wasm (`-O2 -msimd128`), opcode for opcode.
