---
title: The x87's double rounding and exponent range, told by the value
---
The nightly's `insn32` from 20,000 states a form failed on 2026-12-10 and 2026-12-11 (issue #267): 11 more x87
forms at Direct3D 9's control word met the double rounding at 24 bits, and `fsub_range` a double's exponent range.
Both are accepted differences, but `tools/proofs/x86/known32.txt` listed them form by form, only for the forms the
default 2,000 states had met. Nothing in `rt/` or the lifter changes.

- **Classes by the value.** Where an x87 register differs, `native32.c` runs the specification again with each
  result rounded as `rt/cpu.h` rounds it (to a double, then at PC=00 to a float) and names the kind: `x87dr` for the
  double rounding, `x87range` for a double's or a float's exponent range. `known32.txt` allows each in every form
  with one class line; any other difference in those forms is still `x87` and fails. Faults planted in `fprec` (no
  float rounding, rounding toward zero, one ulp off in a float of 256) fail 46 to 47 forms.
- **Measured**: the default run passes as before (71 x87 forms differ: 59 listed by name, 12 by the two classes);
  from 20,000 states it passes too, in both programs, native and as wasm (16 forms `x87dr`, 8 `x87range`).
- **A new seed every night.** `insn` and `insn32` take `PROOFS_SEED`, and the nightly gives them the date, as it
  gave `insnseq`: until now they ran the same 20,000 states each night. The job's summary and the issue print the
  lines that run a night again. Without it the default steps run the fixed states as before.
- **Found by the first new seed, in the specification**: `x86sse.h` flushed only a denormal result under FTZ. The
  manual (volume 1, 4.9.1.5) and the CPU flush a result that is tiny after rounding, so also (1 - 2^-24) 2^-126,
  which the denormals round up to the smallest normal: `mulps` of 0x00ffffff by 0.5, once in 58 million runs. Fixed
  there, measured on the CPU for `mulss`, `divss`, `vfmadd231ss`, `cvtsd2ss` and the double forms.
- **Fixed in the harness**: a LIFTED line of `insn32` printed two of the eight registers it names.
