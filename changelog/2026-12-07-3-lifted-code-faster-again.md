---
title: Lifted code, faster again
---
A second round on the speed of lifted code, put together with the first. On an M1, Stockfish 19's `bench` in Node
went from 202,933 nodes a second before the two rounds, to 370,720 after the first, to 492,782 now (the same
2,497,913 nodes): 6.1 times the lifted arm64 output of [DAISY](https://github.com/nullmoth/daisy), the project
both rounds measured against, and 0.79 of its Rosetta one. On the Linux machine the work was done on: 152,460,
then 266,444, now 335,380, and Stockfish's module went from 52.1 MB to 33.2 MB.
[docs/speed.md](https://github.com/Yhozen/pisco/blob/main/docs/speed.md) has each change with what it measured.

- **The flags' helpers are always inlined.** Left to the compiler, Stockfish still called `sub64` 24,562 times and
  `add64` 21,638 times, and one such call puts a function's flags in memory. Now it calls none.
- **Fewer loops enter their function again, and they carry their flags.** A loop does it to reach V8's better
  compiler. It was every jump back in every function (54,616 places in Stockfish); now it is the loops of the
  functions nothing shows are called often (1,655). A 32-bit program that copied 3,000,000 bytes backwards in one
  loop crashed after round 1,048,576, because the direction flag did not go with the loop; it does now.
- **Also**: the high half of a 64-bit product without a library call, `pmulhw` and `pmulhuw` in 3 operations, the
  compiler's memory analysis looking further into long functions, and a call through a pointer looking in a
  small table first.
- `tests/run.sh loops`: a program of the cases this work could break, as 64-bit and 32-bit code, against the same
  source built for the machine.
- DAISY's own small benchmark is level with the first round (1.19 s on the M1, where DAISY's outputs take 1.02 s
  and 1.14 s). What is left is in calls: every register goes through memory at each one. A browser was not measured.
