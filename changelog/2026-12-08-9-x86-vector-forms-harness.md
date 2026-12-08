---
title: SSE forms checked on the CPU, with the vector registers in the state
---
The single-instruction test of the x86 lifter (`tests/run.sh insn`) now carries the vector unit: each run starts
from random YMM0-15 and an MXCSR, runs on the CPU, through Intel's manual written as C (`tools/proofs/x86/x86sse.h`)
and through the lifted C as wasm, and compares every vector byte and MXCSR as well as the registers
([docs/research/formal-verification.md](https://github.com/Yhozen/pisco/blob/main/docs/research/formal-verification.md#sse-and-avx-forms)).

- **First forms**: 30 SSE moves and bitwise instructions (`movaps`, `movd`, `movq`, `movss`, `movhlps`, `pxor`,
  ...). Nothing found; the 1,506 integer forms leave the vector registers alone.
- **Floats' values**: zeros, infinities, quiet and signalling NaNs with payloads, denormals, integer limits. A
  difference only in a NaN's bits is reported apart (`nan`), so wasm's freedom there is not hidden in a plain wrong
  result.
