---
title: RISC-V floating point rounds as the instruction says
---
The RV64 front end's last floating-point differences from the RISC-V manual are fixed
([docs/research/formal-verification.md](https://github.com/Yhozen/pisco/blob/main/docs/research/formal-verification.md)).
All 450 forms the proofs check now agree with Unicorn, on this machine and as wasm.

- **Rounding modes**: `fadd.s rtz`, `fcvt.s.l rup`, and any operation under an `frm` set by the program round
  toward zero, down, up or to nearest with ties away, as asked. Wasm rounds only to nearest: the result moves one
  step when the exact error, found from a few doubles, says so. Round-to-nearest costs one test of `frm`, not
  measurable in Node.
- **FCLASS** tells a signalling NaN from a quiet one; **FMIN** and **FMAX** order -0 below +0 on every host.
- **`tools/proofs/rv64/rounding.c`**, run by `tests/run.sh rv64insn`: the slow path against this machine's own
  rounding, 11 million operations at the edges (subnormal, near overflow, ties).
