---
title: A broken installer package is refused before it uses up the memory
---

PISCO takes some files, such as Microsoft's C++ runtime, out of installer packages. A small package whose table of
contents led back to itself, or which named one long text again and again, could use up all the memory of the computer.
Such a package is now refused with an error, or read in a few megabytes.
