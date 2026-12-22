---
title: Direct3D 11 shaders that ask for the depth test first write nothing for pixels that are hidden
---
A pixel shader with `[earlydepthstencil]` that writes a buffer (hair drawn in layers, for example) ran for hidden pixels
too, and filled its buffer with them. The depth test is now made at its start, against the depth of its own pass. Where
that cannot be done (the draw writes depth or has a depth bias, the target has several samples), the log says so once.
