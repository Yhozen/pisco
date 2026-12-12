---
title: "AArch64: Darwin's thread pointer, and no undefined behaviour in the lifted C"
---
- **Thread pointer:** `svc #0x80` with X16 0x80000000 (xnu's platform call) and X3 2 or 3 now sets or reads
  TPIDRRO_EL0 in `rt/linux-a64/sys.c` and `tools/multiisa/a2c/a2c-rt.c`, as xnu's `platform_syscall` does for
  libpthread's `_pthread_set_self`; a base with its low 3 bits set is refused. Nothing set it before, so
  `mrs tpidrro_el0` always read 0. Every other `svc #0x80` still stops the program.
- **Undefined behaviour in C:** the 16 forms `tools/proofs/a64/ubcheck.h` found no longer have any, in
  `crates/lifter/src/a64.rs` and `tools/multiisa/a2c/a2c.py` alike: 16-bit `mul`, `mla` and `mls` multiply as
  `u32`, `abs` negates the unsigned lane, `smlal` and `smlal2` add in unsigned, `saddw` and `ssubw` add and
  subtract as `u64`, and `rt/linux-a64/a64.h`'s `LQDMULH` (`sqrdmlah`, `sqrdmlsh`) multiplies by a power of two
  in place of a shift. Their `known.txt` lines are gone.
- **Speed:** clang 18 writes the same wasm (`-O2 -msimd128`) for the changed forms, opcode for opcode.
