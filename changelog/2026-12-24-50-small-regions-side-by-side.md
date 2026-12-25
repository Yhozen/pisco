---
title: Small memory regions lie side by side
---

A 64-bit Windows program that takes its memory in blocks of 64 KiB, as Unreal Engine does, used nearly twice as much of
it: PISCO lost up to 64 KiB between two such blocks, and blocks could not go where a larger one had been. Now they lie
side by side, and use the places that were let go.

Gothic 1 Remake: Nyras Prologue, two minutes after the start: the program's memory went from 6,200 to 4,080 MiB,
383 MiB of that by another change, to Direct3D 11's buffers (docs/memory.md, "Small regions").
