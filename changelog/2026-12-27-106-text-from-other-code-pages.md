---
title: Broken UTF-8 and named code pages, as on Windows
---

Two faults in how a Windows program's text becomes UTF-16, and back:

- A letter that is no UTF-8 took the one to three letters after it with it. Each break is now one replacement character
  (U+FFFD), and what follows stays. Text that is right reads as before.
- A 64-bit program that named an older code page by its number (1252, Western Europe) was given UTF-8. It now gets one
  byte a letter, both ways.

A test program prints the same lines as on Windows itself, as a 32-bit and as a 64-bit program.
