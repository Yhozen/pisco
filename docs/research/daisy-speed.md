---
date: 2026-12-07
measured:
  pisco: conductor/pisco-faster-than-daisy (this pull request), against a7489d6 (pull request #187) as the base
  daisy: https://github.com/nullmoth/daisy at 886245e9339aed815387677f688b4e1a5dc1ec1a (source read; nothing of it run here, none of its code in this repository)
  machine: the sandbox, Intel Xeon @ 2.90 GHz (Ice Lake server), 2 cores x 2 threads, 48 KiB L1d and 1.25 MiB L2 per core, Linux 6.18, idle (load under 0.5)
  node: 24.22.2 (V8 13.6)
  stockfish: Stockfish 19, stockfish-windows-x86-64-universal.exe; under PISCO it takes its x86-64-sse41-popcnt build
  wine: 11.22 (tools/oracle-wine), for the native runs of the same Windows programs
status: measured on one x86 machine; the comparison with DAISY needs a run on the M1 (commands at the end)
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
| Valves: a loop that runs about a million times calls its function again, so the next call runs V8's optimized code (V8 has no on-stack replacement for wasm). The call is followed by an empty `asm` statement: without it LLVM turned the call back into a jump and the valve never worked | `crates/lifter` | bench64n 0.83 s to 0.70 s on its own |
| `pmaddubsw` from the even and odd bytes by masks and shifts (eight instructions), not four extends, two multiplies and two shuffles (no relaxed SIMD: WebKit has none) | `rt/cpu.h` | Stockfish's NNUE |
| `qsort`: an introsort that calls the lifted comparison directly (`rt_lifted_at`), not through `rt_call` | `rt/msvcrt.c` | bench64 |
| The app's exit reaches the main thread through a flag in shared memory (`Atomics.waitAsync`), not a `BroadcastChannel`; Node took about 50 ms more to end a process whose blocked worker had one open | `web/run-node.mjs` | con64 0.157 s to 0.088 s |
| `net-node.mjs` and `lift.mjs` imported only when used | `web/run-node.mjs` | under 2 ms |
| `fnstenv`, `fldenv`, `fsave`, `frstor` and `fcmov` in 64-bit code too (MinGW's `fesetenv` uses `fnstenv`) | `crates/lifter` | correctness |

## 4. Measured here

Medians of 5 wall-clock runs (bench64, bench64n, con64) or single `bench` runs (Stockfish, three each), Node
24.22.2, the machine idle, two sets of runs. "Native": Stockfish's own exe under Wine; for bench64 and bench64n
the same source built with clang -O2 for Linux.

| Program | PISCO base | PISCO now | Native here |
|---|---|---|---|
| Stockfish 19 bench, nodes/s | 143,839 to 154,497 | 195,638 to 206,115 | 693,094 to 732,096 (the same exe's SSE4.1 build) |
| bench64, s | 1.271, 1.305 | 0.819, 0.820 | 0.507, 0.510 |
| bench64n, s | 0.972, 1.065 | 0.672, 0.674 | 0.458, 0.459 |
| con64 (start-up), s | 0.157 to 0.166 | 0.088 to 0.093 | |

Stockfish's universal exe chooses its build by CPUID, and under Wine on this Xeon it takes the AVX-512 one (950,499
nodes/s). For a like-for-like native number we ran a copy whose CPU check never sees OSXSAVE (one immediate in
libgcc's `__cpu_indicator_init` set to 0): it reports `x86-64-sse41-popcnt`, the build PISCO runs, and its hot
functions are at the same addresses as PISCO's.

Where the time goes now:

- **bench64n**: the benchmark's own function runs at native speed (V8's code for the CRC loop is the x86 compiler's
  instruction for instruction). What is left is `fib` (about 0.11 s against 0.04 s native: a wasm call for each
  guest call), Node's start (about 25 ms) and a worker's start (about 35 ms).
- **Stockfish**: 3.5 times native. The same functions are hot as natively, in the same shares: the NNUE update
  (`f_101e08f0`, 30%) and forward pass (`f_101da430`, 20%) are 4.1 times their native time, the search about 2.5
  times. The NNUE update's inner loop is the native one, instruction for instruction, plus one `lea` a load, and a
  copy of it on random rows of an 89 MB table runs at 1.15 to 1.5 times native when lifted (`gw`, below). Under
  PISCO its loads miss where natively they hit: 7.4 ns a row against 1.8 ns. We have not found why. Tried and
  ruled out: huge pages for the wasm memory, Stockfish's prefetches (natively `-DNO_PREFETCH` changes nothing),
  another thread on the core, V8's garbage collector, the size of V8's code (838 KB of optimized code in all).

## 5. Where PISCO stands against DAISY

Not measured on the M1 yet. If the sandbox-to-M1 ratio of PISCO's base runs holds (Stockfish about 150,000 here
and 194,602 there; bench64 about 1.29 s and 1.513 s; bench64n about 1.02 s and 1.244 s), PISCO now would be near:

| Program | DAISY on the M1 | PISCO now, estimated for the M1 | |
|---|---|---|---|
| Stockfish | 638,362 nodes/s | about 260,000 | DAISY 2.4 times faster |
| bench64 | 0.937 s (x86-64 output) | about 0.96 s | about level |
| bench64n | 0.650 s (arm64 output) | about 0.82 s | DAISY 1.25 times faster |

So PISCO is not yet faster than DAISY in any of the three, though bench64 is close. Each of these is an estimate
until the commands below are run.

For bench64n DAISY's arm64 output beats a native arm64 build (0.650 s against 0.733 s), and here PISCO's version of
the hot loop already equals the x86 compiler's. What separates them is a call per guest call and the start of Node
and a worker; both are about the host, not the lifted code.

For Stockfish DAISY's x86-64 output is the program's own code under Rosetta. PISCO's ceiling is V8's code for the
same instructions: about 1.2 to 1.5 times native in our copies of the hot loops, 3.5 times in the real program.

## 6. Next

1. Find why Stockfish's NNUE rows miss under PISCO (section 4). A cache simulator on a short run (depth 6), or V8
   with `--perf-basic-prof` on a machine with hardware counters.
2. Guest registers as locals in a function, with an explicit store and reload around calls out (DAISY's way):
   clang now keeps them in locals but still stores each change to `c->x` in blocks that end in a valve or an exit
   (seen in the NNUE update).
3. Calls: pass the stack pointer and the registers a callee reads as wasm parameters; `fib` is 2.7 times native.
4. Start-up: a worker's start (about 35 ms) is the largest part now.
5. A bug found on the way: Stockfish 19 built with llvm-mingw's clang plays wrong moves under PISCO (`a2a4` from the
   start position; 1,436,324 nodes instead of 2,497,913) with the base lifter too. The g++ build is right.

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
