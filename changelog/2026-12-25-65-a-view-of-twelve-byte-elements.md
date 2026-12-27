---
title: Buffers of three numbers an element are read from the right place
---

A Direct3D 11 game can write a buffer again while the graphics card still reads what it wrote before. PISCO then keeps
several copies of the buffer, a multiple of 256 bytes apart, and points the shader at the newest one. It said where that is
in whole elements.

An element of three 32-bit numbers (`R32G32B32_FLOAT`) has 12 bytes, and 256 is no multiple of 12. In two of three copies
the bytes left over were cut off, so the shader read every element 4 or 8 bytes too early: a point's x, y and z were the z
of the point before and its own x and y, or the like. This was so for buffers that a shader reads by such a format. Vertex
buffers were not concerned, nor were structured buffers, whose copies are whole elements apart.

The bytes left over now go to the page beside the first element, and it adds them. No buffer takes more memory. The mistake
was found by reading the code; no game is known that showed it.

`fixtures/d3d11-typed` reads such a view after each of three writes, of a buffer mapped with `DISCARD` and of one written
with `UpdateSubresource` (`tests/run.sh d3d11typedgfx`).
