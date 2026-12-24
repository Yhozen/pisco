---
title: "Direct3D 9: 277 pieces of state, drawn and read back"
---
`tests/run.sh d3d9pixels`, a default step, draws 277 squares through the Direct3D 9 runtime, each with one piece of state
(fog, texture stages, lights, blending, the depth and stencil tests, shader instructions, fans and strips), and reads a
pixel of each back in Chrome. The colours were worked out from Direct3D 9's documentation, not recorded
from a run.
`picture` is a default step now too. Writing the squares found four faults, all fixed:

- **A shader whose last constants are a matrix** (`m4x4 oPos, v0, c0` and no constant after) was refused by WebGPU, and
  its draws were lost.
- **`texkill` in `ps_2_0`** on coordinates that nothing else reads: refused the same way.
- **A vertex shader that writes no fog**, with fog on, was drawn with none. It is all fog, which
  Wine's tests measured on Windows; Microsoft's pages do not say.
- **Indexed triangle fans** made a new GPU buffer for each draw after a frame's first. 23 of them in a frame: 27 buffers
  before, 6 now.
