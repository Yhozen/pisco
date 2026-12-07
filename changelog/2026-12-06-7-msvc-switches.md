---
title: MSVC's switches, in all their forms
---
MeshRenderSample stopped in Node on a case of a switch in ezRendererDX11.dll that the lifter had not found. Of the
181 `jmp reg` left in the 18 modules it loads, 117 were switches; all are recovered now, and the 64 left are tail
calls through pointers.

- an index table of bytes or words before the table of offsets from the image base, the base in either register of
  the address
- a function MSVC split into chunks, each with an exception-table entry: the chunk with the jump takes the table its
  first chunk found
- a jump whose compare is on a path decoded after it is tried again once the function is decoded
- `LIFTER_LIST_JMP=1` lists each `jmp reg` left, with the instructions before it
- `fixtures/switch`: the forms written by hand as MSVC emits them, checked in Node
