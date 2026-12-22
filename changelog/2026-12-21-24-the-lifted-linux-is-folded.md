---
title: The lifted Linux and Android are folded
---
Two runtimes left PISCO: Microvm x64, a small imitated x86-64 machine that ran Linux itself lifted to WebAssembly, and
the Android runtime on top of it. Both worked. Linux booted in under a second, and an Android app played a live
channel. Both were a dead end: slow, large, and able to run only what had been lifted before.

- **Why:** against an emulator in the same browser, the first output took 4.2 s instead of 1.3, an idle tab 1,041 MiB
  instead of 554, and a fork and exec 4 to 15 times as long. Lifting a kernel does not make a CPU
- **What we learned**, with the numbers and what would change our mind:
  [docs/folded.md](https://github.com/Yhozen/pisco/blob/main/docs/folded.md#microvm-removed)
- **The code** is at the tag `archive/microvm-android`. pisco 0.4.0 is the last release that runs its images; a later
  one says so and stops
- **Unchanged:** Linux programs on `base/linux-x64` (fastfetch, neofetch, cowsay), React Native apps, and an app's saves
  in a state file
