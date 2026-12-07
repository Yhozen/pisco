---
date: 2026-12-07
measured:
  pisco: conductor/pisco-faster-than-daisy (this pull request), against a7489d6 (pull request #187) as the base
  daisy: https://github.com/nullmoth/daisy at 886245e9339aed815387677f688b4e1a5dc1ec1a (source read; nothing of it run here, none of its code in this repository)
  machine: the sandbox, Intel Xeon @ 2.90 GHz (Ice Lake server), 2 cores x 2 threads, 48 KiB L1d and 1.25 MiB L2 per core, Linux 6.18, idle (load under 0.5)
  node: 24.22.2 (V8 13.6)
  stockfish: Stockfish 19, stockfish-windows-x86-64-universal.exe; under PISCO it takes its x86-64-sse41-popcnt build
  wine: 11.22 (tools/oracle-wine), for the native runs of the same Windows programs
status: measured on one x86 machine. The run on the M1, and what changed after this page (its valves were replaced), are in docs/speed.md
---

# PISCO against DAISY: speed, and what DAISY's design teaches

Another project, DAISY, rewrites a Windows program into a native macOS program ahead of time. Its numbers on an
Apple M1, given to us with the task, are faster than PISCO's on every program we were shown. This page says how
DAISY gets its speed, what PISCO took from it, what was measured after, and what is left.

## 1. The numbers to beat (an M1, from the task)

| Program | DAISY | PISCO at the base | Note |
|---|---|---|---|
| Stockfish 19 `bench` | 638,362 nodes/s (its x86-64 output, under Rosetta) | 194,602 nodes/s | 2,497,913 nodes |
| bench64 (with `qsort`) | 0.937 s (x86-64 output), 1.131 s (arm64 output) | 1.513 s | |
| bench64n (no `qsort`) | 0.650 s (arm64 output); native arm64 0.733 s | 1.244 s | |

Every run prints `bench 00000000 2106837039.144357 e9b6c0dc0f773e06 410199285` (bench64n: last number
`-727671998`). bench64 is a 64-bit build of DAISY's test program with `-DBENCH=20000`: a CRC-32 of 4 KiB, three
floating-point functions, `fib(15)` and (bench64) a `qsort` of 64 ints, 20,000 times.

## 2. How DAISY is fast

Read from its source (`pe2mac/lift_a64.py`, `pe2mac/rewrite.py`, `w64/a64glue.c`), not run here.

- **Two outputs.** The x86-64 output re-emits about 95% of the program's instructions unchanged and links them with
  its runtime into a Mach-O; on an M1 that runs under Rosetta, so it is about as fast as the program is under
  Rosetta. The arm64 output lifts each basic block to C and compiles it with clang for arm64.
- **A block is a C function ending in a guaranteed tail call** to the next block. A guest call is a push of the
  return address and a jump; the host stack does not grow with the guest's.
- **Guest registers are C locals inside a block**, loaded at its entry and stored at every exit; clang keeps them in
  arm64 registers and drops what a block never changes. Calls out to the runtime are wrapped in a store and a
  reload of all of them.
- **Lazy flags.** An instruction that sets flags records (operation, result, operands); a reader asks for one
  condition, and because the operation is a constant there, clang folds the read into one compare.
- **CPUID offers what the lifter has proven.** SSE up to SSE4.1, POPCNT, and AVX2/FMA/BMI only when every lifted
  image lifted every VEX instruction it holds. Stockfish therefore takes its SSE4.1 build under DAISY's x86-64
  output, as it does under PISCO.

PISCO cannot take the first point: its output is WebAssembly, which runs in a browser on any machine. The other
three apply to lifted C compiled to wasm.

## 3. What PISCO took, and what else changed

| Change | Where | Effect, measured here |
|---|---|---|
| Lazy flags: `cmp`/`sub`/`add`/`test`/`and`/`or`/`xor`/`inc`/`dec` keep their operands in locals, and a following `jcc`/`setcc`/`cmovcc` compares those (`Lazy` in the lifter) | `crates/lifter` | part of the rows below |
| Guest memory addressed from `rt_gm_base`, an undefined weak symbol (0 in the module), in lifted code only: clang then knows a guest access never touches the `Cpu` the registers live in, and keeps registers in wasm locals across loads and stores | `rt/cpu.h` | part of the rows below |
| Valves (replaced since by a count on fewer loops that carries the flags, [speed.md](../speed.md#the-two-pull-requests-side-by-side)): a loop that runs about a million times calls its function again, so the next call runs V8's optimized code (V8 has no on-stack replacement for wasm). The call is followed by an empty `asm` statement: without it LLVM turned the call back into a jump and the valve never worked | `crates/lifter` | bench64n 0.83 s to 0.70 s on its own |
| `pmaddubsw` from the even and odd bytes by masks and shifts (eight instructions), not four extends, two multiplies and two shuffles (no relaxed SIMD: WebKit has none) | `rt/cpu.h` | Stockfish's NNUE |
| `qsort`: an introsort that calls the lifted comparison directly (`rt_lifted_at`), not through `rt_call` | `rt/msvcrt.c` | bench64 |
| The app's exit reaches the main thread through a flag in shared memory (`Atomics.waitAsync`), not a `BroadcastChannel`; Node took about 50 ms more to end a process whose blocked worker had one open | `web/run-node.mjs` | con64 0.157 s to 0.088 s |
| `net-node.mjs` and `lift.mjs` imported only when used | `web/run-node.mjs` | under 2 ms |
| The first worker started before the main thread's imports and compile, and Node's compile cache for the host's modules | `web/run-node.mjs` | con64 0.083 s to 0.077 s |
| `fnstenv`, `fldenv`, `fsave`, `frstor` and `fcmov` in 64-bit code too (MinGW's `fesetenv` uses `fnstenv`) | `crates/lifter` | correctness |
| A lifting bug fixed: `pextrw $k, %xmm, m16` (SSE4.1's memory form) was lifted as a write to a register that is not there, so into AL, and memory kept its old value. Stockfish stores the two "computed" flags of its NNUE accumulator with it: they were never set, and it computed every accumulator again from its last computed ancestor. The same bug made the clang-built Stockfish play wrong moves (section 6). An operand that is not a register, given to the code that reads or writes one, now makes the instruction a stop | `crates/lifter`, `fixtures/sse41` | Stockfish about 190,000 to about 243,000 nodes/s |
| XMM register moves (`movaps`, `movdqa`, `movups` and the others) copy one vector type, not the union of them: clang copied the union with a `memcpy`, and a `memcpy` of `c->x` kept the register in memory through a loop. Stockfish's forward pass stored eight registers and loaded them back on each turn of its inner loop; now they are wasm locals stored at the loop's exits | `crates/lifter` | Stockfish's forward pass 2.8 s to 2.0 s |

## 4. Measured here

Medians of 5 wall-clock runs (bench64, bench64n, con64) or single `bench` runs (Stockfish, three each), Node
24.22.2, the machine idle, two sets of runs. "Native": Stockfish's own exe under Wine; for bench64 and bench64n
the same source built with clang -O2 for Linux.

| Program | PISCO base | PISCO now | Native here |
|---|---|---|---|
| Stockfish 19 bench, nodes/s | 143,839 to 154,497 | 241,928 to 257,119 | 668,785 to 732,096 (the same exe's SSE4.1 build) |
| bench64, s | 1.271, 1.305 | 0.770 | 0.507, 0.510 |
| bench64n, s | 0.972, 1.065 | 0.647 | 0.458, 0.459 |
| con64 (start-up), s | 0.157 to 0.166 | 0.077 | |

"PISCO now" is the median of 9 runs for bench64 and bench64n, of 31 for con64; for Stockfish, three runs on two
builds of the same lifter. Before the `pextrw` fix the same branch did 195,638 to 206,115 nodes/s.

Stockfish's universal exe chooses its build by CPUID, and under Wine on this Xeon it takes the AVX-512 one (950,499
nodes/s). For a like-for-like native number we ran a copy whose CPU check never sees OSXSAVE (one immediate in
libgcc's `__cpu_indicator_init` set to 0): it reports `x86-64-sse41-popcnt`, the build PISCO runs, and its hot
functions are at the same addresses as PISCO's.

Where the time goes now:

- **bench64n**: the benchmark's own function runs at native speed (V8's code for the CRC loop is the x86 compiler's
  instruction for instruction). What is left is `fib` (about 0.11 s against 0.04 s native: a wasm call for each
  guest call), Node's start (about 25 ms) and a worker's start (about 35 ms).
- **Stockfish**: 2.8 times native (9.9 s against about 3.5 s). Sampled by function, natively and under PISCO:
  the NNUE update (`f_101e08f0`) is 2.0 times its native time, the forward pass (`f_101da430`) 2.5 times, the search
  (`p_101e1040`, a part of one function) 3.4 times. Before the `pextrw` fix the update took twice the work: under
  PISCO its loads missed where natively they hit (7.4 ns a row against 1.8 ns), because it recomputed accumulators
  whose rows natively were never read again. A copy of its inner loop runs at 1.15 to 1.5 times native when lifted
  (`gw`, below). The forward pass's `pmaddubsw` is six wasm instructions where the CPU has one (no relaxed SIMD:
  WebKit has none).
- **Start-up**: of con64's 0.088 s (before the change below), Node's own start is 0.025 s and a worker's about 0.035 s (an empty worker,
  whatever its options). The app runs in a worker for its stack (64 MB; Node's main thread has under 1 MB) and so
  that an exit from any thread ends the process.
  Timed inside one run: the main thread is ready at 32 ms, its worker's module runs 40 ms after it is started (an
  empty worker: 33 ms; the host's imports in it: 4 ms), the app takes 5 ms, and the process ends 6 ms after its
  exit (`process.reallyExit` is no faster). The first worker now starts before the host's own modules are imported
  and the app's module compiled, and is given its data when the main thread has it; and Node's compile cache keeps
  the host's modules compiled. con64: 0.082 to 0.084 s before, 0.076 to 0.078 s after (medians of 31 runs, taken in
  turn).
- **bench64n by function**: `bench` itself takes about 0.38 s under PISCO against 0.42 s natively; `fib` 0.12 s
  against 0.04 s. V8 inlines `fib`'s recursion; what is left is about 20 memory accesses a call to the registers in
  `c` and the guest stack, where the native code has about 6.

## 5. Where PISCO stands against DAISY

Measured on the M1 since ([speed.md](../speed.md)): this pull request's Stockfish did 370,720 nodes a second there,
DAISY's x86-64 output 626,986; bench64 1.245 s against 1.018 s; bench64n 1.045 s against 0.625 s. The estimates
below are what was written before that run.

Not measured on the M1 yet. If the sandbox-to-M1 ratio of PISCO's base runs holds (Stockfish about 150,000 here
and 194,602 there; bench64 about 1.29 s and 1.513 s; bench64n about 1.02 s and 1.244 s), PISCO now would be near:

| Program | DAISY on the M1 | PISCO now, estimated for the M1 | |
|---|---|---|---|
| Stockfish | 638,362 nodes/s | about 325,000 | DAISY 2.0 times faster |
| bench64 | 0.937 s (x86-64 output) | about 0.90 s | level, within what the estimate can tell |
| bench64n | 0.650 s (arm64 output) | about 0.79 s | DAISY 1.22 times faster |

So PISCO is not yet faster than DAISY on Stockfish or bench64n; bench64 is level. Each of these is an estimate
until the commands below are run.

For bench64n DAISY's arm64 output beats a native arm64 build (0.650 s against 0.733 s), and here PISCO's version of
the hot loop already equals the x86 compiler's. What separates them is a call per guest call and the start of Node
and a worker; both are about the host, not the lifted code.

For Stockfish DAISY's x86-64 output is the program's own code under Rosetta. PISCO's ceiling is V8's code for the
same instructions: about 1.2 to 1.5 times native in our copies of the hot loops, 2.8 times in the real program.
Rosetta runs x86 code at a large part of native speed, so PISCO would have to run Stockfish at about native speed
to pass DAISY's x86-64 output; we do not see a way to that in wasm SIMD.

## 6. Next

1. Guest registers as locals in a function, with an explicit store and reload around calls out (DAISY's way):
   clang now keeps them in locals in loops, but a call stores and reloads every register the function changed.
2. Calls: pass the stack pointer and the registers a callee reads as wasm parameters; `fib` is 2.7 times native.
3. Stockfish's search is 3.4 times native, more than its NNUE: look at it as at the forward pass (its V8 code,
   then the C). Not its size: the lifter cuts its 10 KB of code into two parts (over 128 KB of C each), entered
   through a switch, and lifted whole (`LIFTER_PART_BYTES=0`) Stockfish was no faster (253,030 and 263,882 nodes/s
   against 267,213 and 269,840, runs taken in turn).
4. Start-up: a worker's start (about 33 ms, Node's own) is the largest part now; it overlaps the main thread's work.
5. Fixed on the way: Stockfish 19 built with llvm-mingw's clang played wrong moves under PISCO (`a2a4` from the
   start position; 1,436,324 nodes instead of 2,497,913). It was the `pextrw` bug (section 3): the clang build stores
   twelve words with it. It now searches 2,497,913 nodes.
6. `tests/run.sh avx` does not build `fixtures/avx` on this machine: its gcc (11.5) leaves `_andn_u64` undefined at link time. Its
   second half, `fixtures/sse41`, was run by hand and passes.

## 7. On the M1

The base and this branch, from this repository; DAISY's numbers as given (its runs need the precautions in the
task: a minimal environment and folders under `~/daisy-bench`).

```sh
git checkout <this branch>
cargo build --release -p pisco -p pisco-lifter
for b in bench64 bench64n; do BASE=windows-x64 tools/build-app.sh <dir>/$b.exe out/$b; done
for b in bench64 bench64n; do for i in 1 2 3 4 5; do /usr/bin/time -p node web/run-node.mjs out/$b/app.wasm <dir>/$b.exe; done; done
BASE=windows-x64 tools/build-app.sh <dir>/stockfish-windows-x86-64-universal.exe out/sf
node web/run-node.mjs out/sf/app.wasm <dir>/stockfish-windows-x86-64-universal.exe bench
```

The `gw` test (section 4) is not in the repository: a loop that adds 32 rows of 64 int8 a tile, 16 tiles, from a
table of 30 to 86,896 rows of 1 KiB, built for Windows x64 with llvm-mingw and run under Wine and under PISCO.
