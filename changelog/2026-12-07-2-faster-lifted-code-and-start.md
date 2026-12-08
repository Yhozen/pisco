---
title: Faster lifted code, and a faster start in Node
---
Lifted programs got faster, measured against another project that rewrites Windows programs for the Mac (DAISY).
On one Xeon, against the previous release: Stockfish 19's `bench` from about 150,000 to about 250,000 nodes a
second (about 700,000 native), a 64-bit benchmark from about 1.29 s to 0.79 s (1.02 s to 0.66 s without its `qsort`;
0.46 s native), and a console program's whole run in Node from about 0.16 s to 0.08 s. DAISY is still faster on an M1 by our estimate ([research](https://github.com/Yhozen/pisco/blob/f97c12f24e3d/docs/research/daisy-speed.md)).

- **A lifting bug fixed**: SSE4.1's `pextrw` with a memory operand wrote AL instead of memory. Stockfish's NNUE
  never saw its accumulators as computed and computed them again, and a clang build of Stockfish played wrong moves.
- **XMM registers stay in wasm locals in loops**: a register-to-register move was a `memcpy`, which kept them in memory.
- **Lazy flags**: a compare and the jump after it are one C comparison of the compare's operands.
- **Registers stay in wasm locals** across guest loads and stores: lifted code addresses guest memory from a symbol
  of its own, so the compiler knows a guest access never writes the registers.
- **Loops reach V8's optimizing compiler**: a function that loops for long calls itself again to pick up the
  optimized code. It had never worked, because LLVM turned that call back into a jump.
- **Exit**: the app's exit reaches Node's main thread through shared memory; with a `BroadcastChannel`, ending the
  process took about 50 ms more.
- **Start**: the app's worker starts first, while the main thread imports the host's modules and compiles the app,
  and Node keeps the host's modules compiled in its cache.
- **Also**: a faster `pmaddubsw`, an introsort for `qsort`, and `fnstenv`/`fldenv`/`fcmov` in 64-bit code.
