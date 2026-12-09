---
title: fprem and fprem1 as the CPU does them
---
`fprem` and `fprem1` gave the whole remainder at once, and their quotient bits (C0, C3, C1) came from a rounded
division, wrong once the quotient passed 2^53. Now, where the exponents differ by 64 or more, they give the CPU's
partial remainder and set C2 (a program loops until it is clear), and the quotient's low three bits are exact. Both
are gone from `tools/proofs/x86/known32.txt`: 71 x87 forms listed, not 73.

- **The speed gate**: the cost table changes in `fprem` and `fprem1` only (the helper is now called, not inlined);
  `perf32` and the games measured within their noise, both games' traces as recorded.
