---
title: A lock op on an operand that is not aligned no longer stops the app
---
`xchg` with memory, `xadd`, `cmpxchg` and the `lock` forms are wasm atomics in the lifted C, and a wasm atomic on an
address that is not a multiple of its size traps: the app stopped where the CPU goes on. Now an operand that is not
aligned goes to a slow path out of line. Inside an aligned 8-byte word it is a compare-exchange of the word, atomic
as on the CPU; across 8 bytes it is a plain read and write (wasm has nothing atomic that covers it). The six forms
are gone from `tools/proofs/x86/known32.txt`.

- **The speed gate**: the 16- and 32-bit atomic forms grow by an alignment test and the slow path's call (the
  cost table's 32 lines); the games' hot code has no atomics, and `perf32` and both games measured within their
  noise.
