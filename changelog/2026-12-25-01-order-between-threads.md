---
title: Threads see each other's writes in the order the program relies on
---

An x86 processor shows a thread's writes to the others in their order, and programs count on that without a special
instruction. Apple's and other ARM processors do not keep that order for plain writes, so a program could, rarely, see that
something is ready before it was. Programs made with Visual Studio 2019 (16.10) or later list the places where it
matters. PISCO now reads that list and keeps the order there.

A test of two threads on an M1 saw it go wrong 105 to 585 times in 8 million tries without the list, and never with it.
