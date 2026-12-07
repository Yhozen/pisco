---
title: Switches in MSVC's cold chunks
---
With Microsoft's d3dcompiler_47.dll lifted with it, MeshRenderSample stopped on a switch whose jump is in a cold
chunk of its function, far from the compare that bounds it. Of the 141 `jmp reg` LF1 left in the DLL, 5 are left,
none a switch.

- a jump in a chunk whose unwind information is chained to its function's: the function decoded with all its chunks
  gives the compare, the `lea` of the image base and the cases back in the function
- a bound taken along the one path to the jump: through copies of the value (a switch split by a binary search) and
  registers set to a constant
- `fixtures/switch`: both forms, written by hand, with the exception-table entries a cold chunk has
