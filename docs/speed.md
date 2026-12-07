# Speed: what lifted code costs, and what was done about it (2026-12-07)

Lifted code is C, one function per function of the program, compiled to WebAssembly. This page records a round of
work on how fast that code runs: what was compared, what was changed, what each change measured, and what is left.
**Short answer: on an M1, Stockfish's `bench` went from 220,507 to 470,062 nodes a second in Node, 5.4 times DAISY's
lifted arm64 output and 0.65 times its Rosetta one. On DAISY's own small benchmark PISCO is still behind both of
DAISY's outputs on the M1. What is left is mostly calls, and on arm64 V8's better compiler, which gains little over
its fast one on this code. The way past both is a native build of the lifted C; it is not built.**

## The comparison that started it

[DAISY](https://github.com/nullmoth/daisy) turns a Windows program into a macOS one. It has two paths: on a Mac it
keeps a 64-bit program's own machine code and runs it under Rosetta, with the Windows functions as native code; and
it lifts the code to C and compiles that for arm64. PISCO lifts to C too, and compiles to WebAssembly. So the
question "is it faster" has an answer per path. Measured on an M1 MacBook Pro before this work (medians):

| | DAISY, the program's own code (Rosetta) | DAISY, lifted to arm64 | PISCO in Node, before | Built for arm64 |
|---|---|---|---|---|
| Stockfish 19 `bench`, nodes a second | 638,362 | 74,502 | 194,602 | 1,277,704 |
| DAISY's benchmark, with `qsort` | 0.937 s | 1.131 s | 1.513 s | |
| DAISY's benchmark, without | 0.859 s | 0.650 s | 1.244 s | |

DAISY's benchmark is its own (`tests/arm64/con32.c` built with `-DBENCH`): 20,000 rounds of a CRC over 4 KiB, a
Newton square root, two polynomials, `fib(15)` and a `qsort` of 64 numbers. Three things in DAISY's lifted path were
worth learning from, and each became a change below: a register is a local of the function and not a field in
memory; `cmp` followed by a conditional jump is one comparison; and a function's flags are values, never bytes.

The work was done and measured on a Linux machine (a Xeon), and the result measured again on the M1 (below).

## What was changed

Each change is in `rt/cpu.h` (the lifted code's helpers) unless said, and each has a line in `fixtures/loops` that
must print what the same source prints built for the machine (`tests/run.sh loops`).

1. **Guest memory is an object of its own.** Lifted code reaches guest memory through `rt_mem0`, a weak symbol at
   address 0. To the compiler a guest store can then no longer be a store to the `Cpu`, so registers stay in locals
   between calls. A CRC loop stored 8 registers to the `Cpu` on every round before, and none after.
2. **A comparison is one compare.** `sub`'s overflow flag is written as the sign flag xor "a < b, signed", the same
   bit as the textbook form. `cmp; jl` is then 3 WebAssembly instructions where it was 14 to 18. All four widths
   give the same flags as the old form on 73,981,362 cases.
3. **The flags' helpers are always inlined.** Left to the compiler, 4,540 calls to `add64` and `sub64` stayed calls
   in one eighth of Stockfish, and one such call makes a function's flags bytes in memory. Stockfish's search
   function went from 27,669 WebAssembly instructions to 14,723.
4. **The high half of a 64-bit product without a library call.** clang 23 saw a 128-bit multiply in the old form and
   called `__multi3`, with its result in memory. The carries are comparisons now.
5. **SSE's 16-bit multiplies in fewer operations**: `pmulhw` and `pmulhuw` in 3 (were 5), `pmaddubsw` in 8 with no
   shuffle. 48,000,000 cases equal a sum worked out one lane at a time.
6. **A vector register copied is a typed value** (`VV`, and the lifter's `movaps` family). A union assigned to a
   union is a 16-byte `memcpy` to the compiler, and no value passes through one. Stockfish's evaluation read the
   `Cpu` 242 times before and 164 after.
7. **The compiler's memory analysis looks further** (`tools/build-app.sh`, `tools/build-side.sh`,
   `crates/pisco/src/build.rs`): its defaults give up after 100 to 150 instructions, and a lifted function is long.
   Stockfish's four hottest functions: 2,048 stores to the `Cpu`, 1,646 with the limits raised; no cost in compile
   time measured on them.
8. **A call through a pointer looks in a table of 1,024 targets first** (`rt/core.c`), before the binary search over
   every function.
9. **`qsort` is a merge sort that copies 4- and 8-byte items itself** (`rt/msvcrt.c`), one runtime for both widths.
   The old one called `memcpy` per item.
10. **Node starts less**: `web/run-node.mjs` loads the network and lifting modules when they are first used, and a
    program's end reaches the main thread as a message on the worker's own port (1.5 ms; through a
    `BroadcastChannel` it took 40 to 66 ms). A 29-line program: 0.250 s before, 0.121 s after.
11. **A loop that runs long in one call enters its function again** (next section).

## A loop in a function called once

V8 compiles a function fast first (Liftoff) and well later (TurboFan), and switches at the function's next call. It
never moves a call under way to the better code: a 200,000,000-round loop in a function called once ran as slowly
with the better compiler on as with it off. DAISY's benchmark is that shape, a `main` that calls one function
once, and so is a game's main loop.

So a loop counts its rounds, and at 256 the function calls itself, to go on where the loop is entered (`AGAIN` in
`rt/cpu.h`, the lifter's `count_loops` and `rare_funcs`). The registers are in the `Cpu` at a call anyway; the flags
the loop's first instruction reads go with them. Each such call doubles the count before the next, and after 19 no
more are made.

Which loops count was settled by measuring what the wrong choices cost:

- **Every loop of 64 bytes or more, in every function**: Stockfish got slower (175,058 nodes a second to 160,896)
  and its module 49 % larger (31.5 MB to 46.8 MB). Each loop that counts is one more way into its function, with a
  reload of every register on it; and one into an inner loop is a second way into the outer loop, which the
  compiler then no longer treats as a loop.
- **So only outermost loops, with one way in, count**, and the loops inside them add their rounds to the outer
  count (a loop of 3 rounds around one of a million is entered again after its first round).
- **And only in functions nothing shows are called often.** Called often: called from inside a loop, or by itself,
  or by a function that is called often. A function called often gets the better code at its next call anyway.
  Loops with a call inside do not count either: what they call is called often. In Stockfish 3,340 loops in 1,417
  of 15,941 functions count; with every function's outermost loops it was 14,219.
- **The count is on the way back into the loop, not at its entry.** At the entry it is a way out of the loop ahead
  of the round's stores, and the compiler may not add a store to a path that had none: it kept every register of
  the benchmark's CRC loop in memory (8 stores a round). On the way back there are none, as with no count at all.
- **The count itself costs nothing that was measured**: a loop of four instructions took 424 ms without it and 423
  with it, so a loop of any size counts.
- **A loop is found from the code's graph, not from addresses.** mingw's 32-bit start-up ends in a call that never
  returns, then padding, then the function that jumps to its start: by addresses the whole of it was a loop, and
  `main` was "called from inside a loop".

## Numbers

**The M1** (MacBook Pro, Node 24.22, medians of 3 runs for Stockfish and 7 for the benchmark; load average 2 to 4,
the Mac in use):

| | DAISY, Rosetta | DAISY, lifted to arm64 | PISCO before | PISCO now | Built for arm64 |
|---|---|---|---|---|---|
| Stockfish 19 `bench`, nodes a second | 725,926 | 86,573 | 220,507 | **470,062** | 1,583,965 |
| DAISY's benchmark, with `qsort` | 0.889 s | 1.059 s | 1.392 s | **1.149 s** | 0.719 s |
| DAISY's benchmark, without | 0.812 s | 0.618 s | 1.172 s | **1.025 s** | 0.687 s |
| A 29-line program, start to end | | | | 0.058 s (Node alone: 0.028 s) | |

Every run printed the same checksum, and every Stockfish run searched 2,497,913 nodes. These M1 numbers are higher
than the first table's in every column, DAISY's too: that table was taken with the Mac busier.

**The Linux machine** (a Xeon, two cores' worth of a shared host, Node 24.22), medians, nothing else running:

| | Before | Now | Built for the machine |
|---|---|---|---|
| Stockfish 19 `bench`, nodes a second | 112,833 | 196,438 | 619,061 (its own Linux build, AVX-512 code) |
| Stockfish's module | 42.0 MB | 34.4 MB | |
| Stockfish's build (`pisco build`, 2 cores) | | 39 minutes | |
| DAISY's benchmark, with `qsort` | 1.542 s | 0.917 s | 0.567 s |
| DAISY's benchmark, without | 1.207 s | 0.731 s | 0.499 s |
| A 29-line program, start to end | 0.250 s | 0.121 s | |

The lifted Stockfish runs its SSE4.1 code (the virtual CPU reports no AVX); its native build on this machine chose
its AVX-512 code, so that column is not like for like.

**Why the benchmark gained less on the M1.** Timed under V8's compilers alone: on the M1 the fast one alone takes
1.157 s and the better one alone 1.117 s; here, 1.513 s and 0.934 s. Entering the loop again reaches the better code
on both machines (the default, 1.030 s on the M1, beats both alone), but on arm64 the better code is not much
better for this program. Its main function is 86 % of the run there. Its hot loop is the program's CRC, which the
x86 compiler wrote with SSE shuffles between scalar steps; each round moves values between the vector and the
integer registers.

## What is left

Where the benchmark's 0.92 s goes now on the Linux machine (a CPU profile): its main function 474 ms (it was 741 ms
with the count at the loop's entry, and about 1,070 ms in Liftoff), `fib` 148 ms, `qsort` and its comparison
200 ms, and about 0.1 s is Node and the module starting.

- **Calls.** Every register a function uses goes through the `Cpu` at each call: stored before, loaded after.
  `fib` is about 3 times its native time. DAISY's lifted path has the same shape and the same cost; its Rosetta
  path does not, because it runs the program's own code. The fix is registers passed as arguments, or a pass that
  knows which registers a function reads and writes; neither is built.
- **One add per memory access.** WebAssembly has no addressing mode for "base register plus the memory's start
  plus an offset" that the engine can fold when the base is a 64-bit guest register truncated to 32 bits.
- **A native build of the lifted C** ([hosts.md](hosts.md), the native host) is what DAISY's arm64 path is, and
  the way measured here to the speed of its outputs: DAISY's lifted C runs the benchmark without `qsort` faster
  than the program built for arm64 from its source does. With guest memory as an object of its own (change 1) the
  lifted C no longer assumes it sits at address 0, which that build needs.
- **Not measured**: the browser (no Chrome on the machine the work was done on). The browser runs the same V8.

## How to measure

```sh
tests/run.sh loops bench                       # the fixtures: right first
BASE=windows-x64 tools/build-app.sh <exe> out/<app>
node web/run-node.mjs out/<app>/app.wasm <exe>
node --cpu-prof --cpu-prof-dir=/tmp/prof web/run-node.mjs out/<app>/app.wasm <exe>   # where the time goes
LIFTER_AGAIN=0 ...                             # no loop counts its rounds (the lifter reads it)
```

A machine that is building something gives timings that are wrong by half: wait for it, or count CPU time.
