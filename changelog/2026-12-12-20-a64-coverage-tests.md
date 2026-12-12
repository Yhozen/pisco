---
title: "AArch64 tests: exclusive stores, I8MM and undefined behaviour in the lifted C"
---
`tests/run.sh a64insn` (`tools/proofs/a64/check.sh test`) and `tools/proofs/run.sh a64` check more of what
`crates/lifter/src/a64.rs` and `tools/multiisa/a2c/a2c.py` write. Tests only: nothing in `rt/` or the lifters changes.

- **Exclusive stores:** `stxr`, `stlxr`, `stxrb`, `stlxrb`, `stxrh`, `stlxrh`, `stxp` and `stlxp` are new forms of
  the `atomic` group, proved by CBMC and run against their statement (Unicorn's monitor fails a store with no
  exclusive load before it, so the statement stands in for it). `mrs x3, cntfrq_el0` is new too (24 MHz). 1,403
  integer forms (9 more).
- **I8MM:** `usdot`, `sudot`, `smmla`, `ummla` and `usmmla` were compared with nothing: Unicorn 2.1.4 stops on them
  in every vector, and `fpemu.c` skipped every vector it stops on. They now have the Arm ARM's statements
  (`a64fspec.h`), which stand in for Unicorn there, and a form compared with nothing fails the leg.
- **Undefined behaviour in C:** `emu` and `fpemu` are built with UBSan's checks (`tools/proofs/a64/ubcheck.h` in place
  of its runtime), and a form whose lifted C overflows a signed integer or shifts out of range fails the leg.
- **Found:** 16 floating-point and SIMD forms, listed in `tools/proofs/a64/known.txt` with their reasons until the
  fix: `mul`, `mla` and `mls` on 16-bit lanes (`u16 * u16` is `int * int` in C), `abs .2d`, `smlal` and `smlal2`,
  `ssubw2 .2d`, and `sqrdmlah` and `sqrdmlsh` (`a64.h`'s `LQDMULH` shifts a negative value left). Each gives the
  right answer at `-O1` today; clang may assume the overflow never happens.
- **known.txt's kinds:** a form listed as `ub` is excused only for undefined behaviour; a wrong result, an unlifted
  word or a form compared with nothing still fails it (`check.sh`'s `verdict`). Before, any line excused all four.
- **Darwin's platform call:** `tests/run.sh a64svc` (`tests/a64svc/`) runs `rt/linux-a64/sys.c`'s `svc #0x80`
  against xnu's `platform_syscall`: codes 2 and 3 set and read the thread pointer TPIDRRO_EL0 (any value, as xnu
  stores it), other codes change nothing, other calls stop the program. 9 of its 10 cases differ today, all listed in
  `tests/a64svc/known.txt` (the runtime stops on every `svc #0x80`), until the fix.
