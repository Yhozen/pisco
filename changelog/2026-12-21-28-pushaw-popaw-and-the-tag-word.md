---
title: "pushaw, popaw, and the x87 tag word"
---
Two things of the 32-bit CPU that Prey's start asks for:

- **`pushaw` and `popaw`** (`pusha` and `popa` with the operand-size prefix) are lifted. Prey saves its registers so
  around `cpuid`.
- **The tag word `fnstenv` and `fnsave` write** says which x87 registers are in use, from the top of the stack; it said
  that all were. id Tech 4 reads it each frame to see that the stack is empty.

`insn32` checks the first against the CPU (2,100 forms now), `fixtures/x87` the second.
