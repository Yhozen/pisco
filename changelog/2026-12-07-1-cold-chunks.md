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
- no switch takes another's cases any more: the rule for tables several jumps share left out the image base, which
  every MSVC table names; an index table's bound is taken first from the one path to it
- `tools/check-tables.py` reads every recovered table again from the file and compares its cases: none wrong or
  missing in d3dcompiler_47.dll (103 wrong before) and the 18 modules MeshRenderSample loads
- `fixtures/switch`: these forms, written by hand, with the exception-table entries a cold chunk has
