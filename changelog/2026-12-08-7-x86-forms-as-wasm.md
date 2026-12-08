---
title: The x86 instruction tests run as wasm too
---
`tests/run.sh insn` ran the lifted C of 1,506 x86-64 instruction forms built by this machine's clang. Apps run
wasi-sdk's wasm32 build of that C. The step now builds it that way too and runs it in Node from the same 3,012,000
register states, against the same CPU: 0 forms differ
([docs/research/formal-verification.md](https://github.com/Yhozen/pisco/blob/main/docs/research/formal-verification.md)).

- **`tools/proofs/x86/wasm.c`**: the real `rt/cpu.h` and `rt/avx.h` on the real `wasm_simd128.h`, `-O2`, as
  `tools/build-app.sh` builds an app. 4 s of the step's 30.
- **Ready for SSE and AVX**: a run carries XMM, YMM and MXCSR in and out, so forms whose helpers are wasm SIMD can be
  tested next.
