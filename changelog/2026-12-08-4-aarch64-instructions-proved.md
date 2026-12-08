---
title: AArch64 instructions checked in Unicorn, and proved
---
The single-instruction proofs of the x86 lifter now cover the AArch64 front end too
([docs/research/formal-verification.md](https://github.com/Yhozen/pisco/blob/main/docs/research/formal-verification.md)).
1,155 integer, load and store forms are assembled, lifted one word at a time, run in Unicorn (QEMU's AArch64 core)
against the Arm ARM's pseudocode written as C, and proved by CBMC for every state of the registers, the flags and
a window of memory.

- **The fixes**: `sbfiz` no longer shifts a negative signed value left (undefined in C; 28 forms); `ngcs`, `bfc`,
  `cls`, `smnegl` and `umnegl` are lifted instead of trapping.
- **`tests/run.sh a64insn`**, a default step: the forms in Unicorn from 2,000 states each. Skipped without a python3
  that imports unicorn (`PROOFS_PYTHON`).
- After the fixes the prover proves 1,136 forms, finds none wrong, and does not finish the values of 19 (the
  multiplies and divides).
