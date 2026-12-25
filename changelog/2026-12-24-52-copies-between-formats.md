---
title: Copies between textures of two formats
---

Direct3D 11 can copy a texture of plain numbers into a block-compressed one: a texel of the first is a block of 4 x 4
texels of the second. Games compress pictures on the graphics card that way. WebGPU copies between equal formats only. It
refused such a copy, and everything else sent with it was lost too: every draw of the list.

PISCO now makes these copies through a buffer. Copies between the formats of one family (`R32_FLOAT` to `R32_UINT`) go
the same way. A copy that reaches past a texture's edge no longer takes the draws around it with it.

- A test program makes 694 copies and reads every block back. Before, WebGPU reported 47 errors in its first form, of 668
  copies, and the program did not get to its end. Now it reports none, and every block is right.
- Gothic 1 Remake: Nyras Prologue fills its large textures so, 66 x 66 blocks at a time.
