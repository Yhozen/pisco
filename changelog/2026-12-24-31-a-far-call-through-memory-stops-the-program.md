---
title: A far call through memory in 64-bit code stops the program where it is reached
---
A far call or jump through memory was written as an access of 48 bits, which nothing defines, and the link of the whole
program failed. No 64-bit Windows program we know uses one: the three met were data read as code. It is a stop like any
other instruction the lifter has no code for.
