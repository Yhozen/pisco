---
title: The right packages of a Visual C++ redistributable
---
A recipe takes Microsoft's C++ runtime DLLs out of the redistributable a game's installer carries. Newer ones for x64
have an ARM64 package beside the x64 ones, with files of the same names, and `pisco build` stopped: two packages, one
name, different bytes.

- **The bundle says which package is for which PC**, in a condition Burn (its installer) evaluates. `pisco` now reads
  these conditions as Burn does, for the PC the base stands for, and leaves out the packages that are not for it.
- **Only a sure answer counts.** A condition that asks for something a base does not say changes nothing.
- **Checked** with redistributable 14.40 for x64: the eight DLLs asked for are the bytes taken out by hand.
