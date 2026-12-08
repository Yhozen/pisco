---
title: A loop across the chunks of a function
---
Testing Chambers overflowed the stack in headless Chrome on an M1 while it loaded its scene: a loop in ezCore's
`ComputeFaceNormals` crossed the chunks of a function MSVC split, each chunk was lifted as a function of its own,
and every turn of the loop nested three calls.

- a function and the chunks whose unwind information is chained to it are lifted as one function: a jump between
  them is a `goto`, and a chunk's start is an entry only if something else names it
- Testing Chambers' 41 modules lifted alone: 325,660 functions become 255,886, the C from 594 MB to 375 MB; the same 1,430
  switches and 869 `jmp reg`, 0 wrong cases; LF4's flag stores 2,185 become 6
- `fixtures/switch`: a loop across three chunks, a million turns, overflows Node's stack with the old lifter and
  passes now; all 15 checks pass in Node
