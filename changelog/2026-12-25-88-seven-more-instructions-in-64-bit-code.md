---
title: Seven more instructions in 64-bit code
---
The recompiler takes `pushfq`, `popfq`, `rcl`, `rcr`, `fsin`, `fcos` and `fsincos` in 64-bit code. 32-bit code had them. SDL2 looks for
CPUID with the first two, and programs built with mingw take their sines and cosines from the last three.

22 instruction forms with the flags or a rotate through the carry joined the tests: each runs on the CPU and as lifted code, natively and as WebAssembly, from
2,000 random states. The rotates among them, 19, are proved for every input. The sines and cosines are compared with the CPU's at three angles. What the other instructions cost has not changed.
