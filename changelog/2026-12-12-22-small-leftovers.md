---
title: Three leftovers: the lift key's switches, a 64-bit thread's control word, one list of default steps
---
Three small fixes. None changes the C the lifter writes.

- **The lift key** of `pisco build` (`crates/pisco/src/build.rs`) held four of the lifter's switches. It now holds
  every variable of the environment the lifter reads that changes its C (`LIFT_ENV`). `LIFTER_LOCAL_REGS` was
  missing, and so were the RV64 and AArch64 front ends' `RV2C_*` and `A2C_*`. `LIFTER_LOCAL_REGS` changes the C of
  an ELF program only: with it, `main`'s `pisco` took the cache of a Linux program lifted without it, and so the
  other C. On `linux-hello`, `LIFTER_LOCAL_REGS=1` and `=all` now each lift again under a key of their own, and all 8
  files of C differ from the build without it. The variables that only print to stderr or write a debugging file
  are `LIFT_ENV_NOT`. A unit test reads the lifter's sources and fails on a variable it reads that is in neither
  list: any literal `LIFTER_*`, `RV2C_*`, `A2C_*` or `PISCO_*`, and the name given to `var`, `var_os` or a helper
  with `env` in its name. Which list a variable belongs in, it cannot tell.
- **Set, a variable counts on every platform**: the lifter picks its front end by the program's machine, not by the
  recipe. On a Windows app, `RV2C_CHUNK` lifts again and gives another digest (the config records the key), with
  the same C.
- **Unset, they add nothing.** `hello64` built by `main`'s `pisco` and then by this one: the second build says
  `lift: cached` with the same lift key, and the image has the same digest.
- **A 64-bit Windows thread** started with the x87 control word 0 (every exception unmasked, 24-bit precision).
  Windows gives 0x27F. `fnstcw`, `fstenv`, `fxsave` and msvcrt's `_controlfp` read that 0. Now every Windows
  thread, the first one and each `CreateThread`'s, starts with 0x27F and MXCSR 0x1F80 at both widths
  (`rt/process.c`). A thread made by `CreateThread` in a 64-bit program built with llvm-mingw read 0x0000 before and
  0x027F now. A 32-bit thread already had both values. The 32-bit runtime's `process.c` compiles to the same bytes
  as before, so Narbacular Drop and Tag do not change.
- **The default steps** of `tests/run.sh` are now one list, `default`, right after its header. The header's copy
  lacked eight steps (`relay`, `insn`, `insn32`, `insnseq`, `rv64insn`, `a64insn`, `spirv`, `folded`). The copy in
  the comment of `.github/workflows/tests.yml` lacked more, and that comment now points to the list.
  `tools/boat.sh test` said its default groups were every step that needs no game or SDK; they are seven groups,
  and its help now says so.
