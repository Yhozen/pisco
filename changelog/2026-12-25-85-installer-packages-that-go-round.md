---
title: A broken installer package no longer uses up the memory
---

PISCO takes some files, such as Microsoft's C++ runtime, out of installer packages. A small package whose table of
contents led back to itself could use up all the memory of the computer. It is now refused with an error.
