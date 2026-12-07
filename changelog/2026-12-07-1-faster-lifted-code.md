---
title: Faster lifted code
---
A comparison with [DAISY](https://github.com/nullmoth/daisy), which turns Windows programs into macOS ones, showed
where lifted code lost time. On an M1, Stockfish 19's `bench` went from 220,507 to 470,062 nodes a second in Node
(the same 2,497,913 nodes): 5.4 times DAISY's lifted arm64 output, 0.65 times its Rosetta one. DAISY's own benchmark
of loops, calls and `qsort` went from 1.39 s to 1.15 s there, still behind both of DAISY's outputs (0.89 s and
1.06 s); on the Linux machine the work was done on, from 1.54 s to 0.92 s. [docs/speed.md](https://github.com/Yhozen/pisco/blob/main/docs/speed.md)
has each change with what it measured.

- **Registers stay out of memory**: guest memory is an object of its own to the compiler, a register copied is a
  typed value, and the flags' helpers are always inlined. Stockfish's search function is 14,723 WebAssembly
  instructions where it was 27,669.
- **A comparison is one compare**: `cmp; jl` is 3 WebAssembly instructions where it was 14 to 18.
- **A loop in a function called once reaches the better compiler**: V8 never moves a running call to its better
  code, so such a loop counts its rounds and its function calls itself to go on there. Only outermost loops with no
  call inside, in functions nothing shows are called often; with every loop counting, Stockfish got slower and
  half as large again.
- `qsort` is a merge sort that copies small items itself, a call through a pointer looks in a small table first,
  and Node starts a 29-line program in 0.12 s where it took 0.25 s.
- `tests/run.sh loops`: a program of the cases this work could break, as 64-bit and 32-bit code, against the same
  source built for the machine.
- What is left is in calls (every register goes through memory at each one), and on arm64 V8's better compiler gains
  little over its fast one on this code. A browser was not measured.
