---
title: RISC-V instructions checked in Unicorn, and proved
---
The single-instruction proofs of the x86 lifter now cover the RV64 front end too
([docs/research/formal-verification.md](https://github.com/Yhozen/pisco/blob/main/docs/research/formal-verification.md)).
450 forms (RV64IMAC, the compressed forms, F and D) are assembled, lifted one instruction at a time, and run in
Unicorn (QEMU's RISC-V core) against the RISC-V manual written as C, on this machine and as wasm. CBMC proves the
298 integer forms for every state of the registers and a window of memory. No integer form was wrong.

- **The fixes**, in floating point: a single-precision register that is not NaN-boxed is read as the canonical NaN,
  as the manual says, instead of as its low 32 bits (55 forms); a NaN result is the canonical NaN (32 forms). Before,
  a NaN's bits in wasm could differ from one run of the same program to the next.
- **`tests/run.sh rv64insn`**, a default step: the 450 forms in Unicorn from 2,000 states each. Skipped without
  Unicorn's C library (`pip install unicorn==2.1.4`; `PROOFS_PYTHON`).
- Still open, and listed in `tools/proofs/rv64/known.txt`: the rounding mode of arithmetic and of conversions to
  floating point (32 forms round to nearest whatever `rm` or `frm` says), and FCLASS of a signalling NaN.
