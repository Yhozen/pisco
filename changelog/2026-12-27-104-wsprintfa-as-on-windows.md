---
title: wsprintfA writes what Windows writes
---

`wsprintfA`, which many older Windows programs make their short texts with, went through the C runtime's formatter. It is
now Windows' own, the one `wsprintfW` has:

- A null string is empty, and `%f` is no number there: it writes the letter, and takes nothing from what follows
- Wide text (`%S`, `%ls`) is converted as the program's other text is. In both functions converted text that does not fit in
  the 1,024 characters is left out, and the text ends there
- A negative number's zeros, `%hd` and `0x` are as Windows writes them

A test program's lines are compared on Windows itself, as a 32-bit and as a 64-bit program.
