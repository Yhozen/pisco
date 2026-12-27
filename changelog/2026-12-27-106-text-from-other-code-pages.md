---
title: Broken UTF-8 and named code pages, as on Windows
---

Faults in how a Windows program's text becomes UTF-16, and back:

- A letter that is no UTF-8 took the one to three letters after it with it. Each break is now one replacement character
  (U+FFFD), and what follows stays. Text that is right reads as before.
- A 64-bit program that named Western Europe's old code pages by their number (1252, 28591) was given UTF-8. It now gets one
  byte a letter, both ways, with that page's own quotes, dashes and euro sign.
- Half of a surrogate pair took the letter after it with it on the way to UTF-8. It is now one replacement character.
- For a letter an old page lacks, the program gets the character it asked for in its place, and is told that one was lost.
  A buffer that is too short is filled before the call fails.

A test program prints the same lines as on Windows itself, as a 32-bit and as a 64-bit program.
