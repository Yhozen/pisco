---
title: SSE floating point checked on the CPU, and conversions that follow MXCSR
---
176 SSE and SSE2 floating-point forms join the single-instruction test (`tests/run.sh insn`): arithmetic, `min` and
`max`, square roots, every compare predicate, `ucomiss` and `comiss`, the conversions, `rcpps` and `rsqrtps`,
`roundps`, each also under MXCSR's other rounding modes, FTZ and DAZ
([docs/research/formal-verification.md](https://github.com/Yhozen/pisco/blob/main/docs/research/formal-verification.md#sse-and-avx-forms)).

- **Fixed**: `cvtss2si`, `cvtsd2si`, `cvtps2dq`, `cvtpd2dq` and `roundps` with imm bit 2 rounded to nearest whatever
  MXCSR said. They read its rounding mode now; the common case costs a test (0.67 to 0.89 ns a conversion as wasm).
- **Listed, not fixed**: with two NaN sources `addps` and `mulps` return the second's NaN (clang swaps their
  operands); `rcpps` and `rsqrtps` treat a denormal as a number; arithmetic ignores RC, FTZ and DAZ. Each fix would
  cost every operation.
- **Agrees**: `minps`, `maxps`, the compares, the conversions' integer indefinite and every NaN the scalar forms
  return.
