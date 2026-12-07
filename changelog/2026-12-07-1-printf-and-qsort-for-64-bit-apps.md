---
title: printf and qsort for 64-bit apps
---
A 64-bit app that called msvcrt.dll's `printf`, `fprintf`, `sprintf` or `_snprintf` with its arguments in the call
printed the wrong ones, and its `qsort` sorted nothing. Found by running another project's test program on the
Windows x64 runtime; Stockfish never showed it, because MinGW's printf passes a `va_list`.

- **printf**: on Win64, `ARG(n)` names `n` up to five times, and the runtime called it as `ARG(idx++)`, so each
  argument moved the index several places. The index now moves once. No other call of a macro that names its
  argument more than once had a side effect.
- **qsort** was in the 32-bit runtime only; a 64-bit app got the stub. It is in the shared `rt/msvcrt.c` now: the same
  heap sort for both widths, the app's comparison called by `rt_guest_call`.
- **A check of our own**: `fixtures/crt64`, a 64-bit program with no C runtime that imports these functions from
  msvcrt.dll, with eight arguments, doubles in registers and on the stack, and records of 12 bytes to sort. Its 11
  lines equal what it prints under Wine (`tests/run.sh win64`, a default step). Without the fix its first line was
  `ints 5 0 0 0 0 0 0 9154568`, and the run stops at `qsort`.
