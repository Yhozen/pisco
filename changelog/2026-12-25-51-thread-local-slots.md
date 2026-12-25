---
title: As many thread-local slots as Windows has, and clean ones
---

A Windows program can keep a value of its own for each thread, in numbered slots. PISCO had 64 of them for each of
Windows' two kinds. It now has as many as Windows: 1,088 and 4,079. When there are no more, the log says so.

A slot that was given back and handed out again still held the old value in every thread. It is 0 now, as on Windows. And a
program that frees a slot of the second kind is called back for each thread's value, so it can clean up.

A small test program of ours failed on this before, as a 32-bit and as a 64-bit program, and passes now.
