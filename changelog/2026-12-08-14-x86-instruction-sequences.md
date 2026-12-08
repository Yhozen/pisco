---
title: Random instruction sequences checked against the CPU
---
A new default step, `tests/run.sh insnseq`, writes random functions out of the single-instruction test's forms
(`tools/proofs/x86/seq.py`): straight-line blocks, if/else diamonds, counted loops, some past 256 rounds, where a
loop enters its function again, and conditions read far from the instruction that set their flags. Each is lifted
under the defaults, `LIFTER_AGAIN=0` and `LIFTER_LOCAL_REGS`, and run on the CPU and as the lifted C, natively and as
wasm, compared on every register, vector register and the flags the manual defines at the end
([docs/research/formal-verification.md](https://github.com/Yhozen/pisco/blob/main/docs/research/formal-verification.md#sequences)).

- **Found and fixed**: a rotate or shift by CL was taken as a write of the flags. With CL 0 it keeps them, so a
  loop's carry read by `sbb` after `ror r12, cl` was dead to the lifter, and lost when the loop entered its function
  again at round 256.
- **Not a lifter fault**: two NaN sources in one float operation give the other NaN, and clang folds `x - 0.0`, so a
  signalling NaN passes unquieted. In sequences those bits reach integer operations; the generator leaves the float
  arithmetic of two sources out.
- **Planted faults** in the lazy flags and in the local-registers pass are caught.
