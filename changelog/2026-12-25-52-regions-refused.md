---
title: Memory calls that Windows refuses are refused
---

A Windows program takes memory in regions. When it asked for a place that it had already, PISCO said yes and gave it the
same memory twice. When it gave back a part of a region, PISCO took all of it, and the next region could lie on memory
the program still used. Windows refuses both, and now PISCO does too, with Windows' error numbers.

A small test program of ours got 26 lines of answers: 16 were wrong before, as a 32-bit and as a 64-bit program. All
are right now.
