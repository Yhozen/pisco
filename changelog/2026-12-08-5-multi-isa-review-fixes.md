---
title: The AArch64 and RV64 bases, fixed after review
---
What a review of the multi-ISA demo (#216) and its proofs found, fixed.

- **AArch64 front end** (`crates/lifter/src/a64.rs`, and `tools/multiisa/a2c/a2c.py` alike: the same C on every form
  tried): a SIMD&FP scalar (`s0`, `d0`) is no longer read or written as `X0`; `mov s0, v1.s[1]`, `add`/`sub`/`neg` on
  `d` registers, vector `rev64`/`rev32` of 16- and 32-bit elements, `fmov v.4s, #imm` into every lane, the fixed-point
  conversions (`fcvtzs w0, s0, #16`, `scvtf s0, w0, #16`) and `st1` of one lane with post-index are lifted right; BTI
  and the pointer-authentication hints are no-ops instead of traps.
- **Linux on the generic system call table** (`rt/linux-generic`): `renameat2` (riscv64's only rename), O_DIRECTORY at
  aarch64's value, the realtime clocks and an absolute `clock_nanosleep`, `getcwd`'s length, the old action and mask
  of `rt_sigaction` and `rt_sigprocmask`, no `fd_pread` import. rv2c's runtime answers Linux's errno values.
- **The bases** `base/linux-a64` (architecture `arm64`, OCI's name) and `base/linux-rv64` are in the specification.
- **Builds**: the release and launcher workflows build Capstone (the lifter's AArch64 decoder) for musl with musl's
  gcc; `tools/build-app.sh` gives an ELF's own size room in the initial memory; `tests/run.sh rv64insn` fails when
  the lifted C traps or crashes before the last form, instead of passing on half a log.
