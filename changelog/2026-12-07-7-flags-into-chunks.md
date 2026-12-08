---
title: Flags into a chunk of a function
---
Testing Chambers asserted in ezFoundation's `ezStringBuilder::ReplaceSubString`: a chunk of the function, lifted
as a function of its own, read the flags of the function's compare, and a lifted function's flags started at zero.

- the lifter finds the entries whose code may read a flag before it writes it; they start from the flags in the
  Cpu (`c->jf`), and a jump there from another function stores them first. A call passes none
- Testing Chambers' 41 modules lifted alone: 1,125 of 325,660 functions start from the Cpu's flags, 2,185 jumps
  store them (916 in ezTerrainPlugin, `comiss; jmp chunk` ... `seta`); no other line of C changed
- `fixtures/switch`: three such chunks, entered by a `jne`, a `jmp` through a second chunk, a `jmp` after a
  `comiss`. They fail with the old lifter and pass in Node
