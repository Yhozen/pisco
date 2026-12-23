---
title: "32-bit code: flags pushed and popped in 16 bits, and a segment register stored"
---
Three instructions the lifter left out of 32-bit programs, and a program that ran one stopped there.

- **`pushfw` and `popfw`**: the low half of the flags. `popfw` leaves the upper half as it was. Both are checked against
  the CPU, two of the 2,099 forms of `tests/run.sh insn32`.
- **A segment register stored** (a C runtime's crash report writes all six): the selectors 32-bit Windows gives a
  program.
