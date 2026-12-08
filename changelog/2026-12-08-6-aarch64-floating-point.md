---
title: AArch64 floating point and SIMD, checked against the Arm ARM
---
The AArch64 front end's floating-point and vector instructions now get the same check as its integer ones
([docs/research/formal-verification.md](https://github.com/Yhozen/pisco/blob/main/docs/research/formal-verification.md)).
674 more forms run in Unicorn, against the manual's FP pseudocode written in C, and against the lifted C on this
machine and as wasm. 0 differ now.

- **NaNs as Arm makes them**: `fadd`, `fmul`, `fdiv`, `fsqrt`, `frint` and the fused forms return the first
  signalling NaN quietened, else the first quiet one, else the positive default NaN. They used to return the host's
  NaN, which on x86-64 is negative and in wasm is not fixed. `fcvt` keeps a NaN's payload.
- **`fnmadd` and `fnmsub`** negate their operands, not the result, so a zero's sign is right.
- **Lifted now**: `fcmp` in single precision, the conversions from single precision to integers, `fcvtzs` and
  `fcvtzu` into a SIMD&FP register, vector `cls` and `clz`, `cmle` and `cmlt` against zero, `movi` with `msl`.
- **`tests/run.sh a64insn`** runs the new forms too, about 2 minutes in all.
