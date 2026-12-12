---
title: xadd of a register with itself ends with the sum
---
`xadd ecx, ecx` left ECX as it was; the CPU leaves the sum (it writes the source, then the destination). The lifter
wrote them the other way round. insnseq32 found it (finding 14 on the research page), and `known32seq.txt` listed it.
The lifter now writes the source first. The fixed case `xadd_same` (32, 16 and 8 bits, `ah` too) runs in the default
`insnseq32` step and fails in all four lifts with the old order. The generator again lets `xadd`'s two registers be
one.

- **Cost**: none. The cost table's 5,001 forms give the same wasm. Neither game has a register `xadd`: Narbacular
  Drop has no `xadd`, and Tag.exe and its `d3dx9_35.dll` have 83, all with memory, which another emitter writes.
