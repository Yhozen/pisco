---
title: Integers of either kind
---

A Direct3D 11 shader says of a buffer only that its elements are floats, signed or unsigned integers; the format is the
view's. PISCO read zeros where the two differ, also between the two kinds of integers, which have the same bits: a graphics
card gives the shader those. It does so now.

- Three shaders of Gothic 1 Remake: Nyras Prologue read up to three buffers of `R32_UINT` as signed integers. They had zeros.
- The test of typed buffers reads 15 integer formats, and writes 14, with a shader of the other kind.
