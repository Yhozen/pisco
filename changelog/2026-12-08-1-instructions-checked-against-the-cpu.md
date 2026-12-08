---
title: Single instructions checked against the CPU, and proved
---
A research page on formal verification for PISCO, with a proof of concept in four provers
([docs/research/formal-verification.md](https://github.com/Yhozen/pisco/blob/main/docs/research/formal-verification.md)).
1,506 instruction forms are assembled, lifted by the unmodified lifter, and proved by CBMC to leave every register
and flag as Intel's manual says. It found 29 forms where the lifted code was not what the CPU does; all are fixed.

- **The fixes**: `rol`, `ror` of 8 and 16 bits by a multiple of the width set CF; `shld`, `shrd` set OF for a count
  of 1, and a 32-bit one by 0 clears the register's upper half; `div`, `idiv` stop (#DE) when the quotient does not
  fit; a 64-bit `idiv` divides all 128 bits; no C undefined behaviour in 16-bit `shld`, `shrd` and in `idiv`.
- **`tests/run.sh insn`**, a default step: the 1,506 forms run on this machine's CPU from 2,000 register states each,
  against the lifted C and the manual's operations written as C. No prover needed.
- After the fixes the prover proves 1,494 forms for every input, finds none wrong, and does not finish 12 (the
  divisions and the 64-bit multiplications).
