---
title: wsprintfA writes what Windows writes
---

`wsprintfA`, which many older Windows programs make their short texts with, went through the C runtime's formatter. It is
now Windows' own, the one `wsprintfW` has:

- A null string is empty, and `%f` is no number there: it writes the letter, and takes nothing from what follows
- Wide text (`%S`, `%ls`) stays UTF-8, as before, also in a 32-bit program, where Windows writes the PC's old code page
- In both functions, converted text that does not fit in the 1,024 characters is left out, and the text ends there
- `%05s` pads text with zeros too, `-` and `#` may come in any order, and `%C` writes one byte whatever the letter
- A negative number's zeros, `%hd` and `0x` are as Windows writes them

A test program's lines are compared on Windows itself, as a 32-bit and as a 64-bit program.
