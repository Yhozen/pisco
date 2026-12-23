---
title: The lifter without its machine mode
---
The lifter could translate a kernel and the programs on it for Microvm x64, the runtime that left on 2026-12-21. That
mode is gone from the lifter and from `rt/cpu.h`: seven options, the software TLB, the polls and the system's
instructions.

- **No app changes:** the lifter before and after wrote the same C, byte for byte, for 84 programs (Windows 32-bit and
  64-bit, Linux, DOS), and that C compiles to the same code
- **A kernel's image** is refused, with the place to read why:
  [docs/folded.md](https://github.com/Yhozen/pisco/blob/main/docs/folded.md#microvm-removed)
- **The code** is at the tag `archive/microvm-android`
