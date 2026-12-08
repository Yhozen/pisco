# Speed: what lifted code costs, and what was done about it (2026-12-07)

Lifted code is C, one function per function of the program, compiled to WebAssembly. This page records the work on
how fast that code runs: what was compared, what was changed, what each change measured, and what is left.
**Short answer: on an M1, Stockfish's `bench` under PISCO in Node runs at 0.79 of the speed of DAISY's Rosetta
output (492,782 against 626,986 nodes a second); before the work it ran at 0.32, and DAISY's lifted arm64 output
runs at 0.13. On DAISY's own small benchmark PISCO is still behind both of DAISY's outputs on the M1. What is left
is mostly calls, and on arm64 V8's better compiler, which gains little over its fast one on this code. The way past
both is a native build of the lifted C; it is not built.**

The work was done twice on the same day, in two pull requests, and this page is the two put together.
[research/daisy-speed.md](research/daisy-speed.md) is the first one's record (#196: lazy flags, the `pextrw` fix,
`qsort`, Node's start). The second (#197) is the rest of this page. Where the two solved the same thing two ways,
both were measured and one was kept ([the two side by side](#the-two-pull-requests-side-by-side)).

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

Each change is in `rt/cpu.h` (the lifted code's helpers) unless said. The ones marked #196 came with that pull
request and are measured in its page; the others have a line in `fixtures/loops` that must print what the same
source prints built for the machine (`tests/run.sh loops`), and their numbers are from when each was made.

1. **Guest memory is an object of its own** (both pull requests; the name kept is #196's). Lifted code reaches guest
   memory through `rt_gm_base`, a weak symbol at address 0. To the compiler a guest store can then no longer be a
   store to the `Cpu`, so registers stay in locals between calls. A CRC loop stored 8 registers to the `Cpu` on
   every round before, and none after.
2. **A comparison is one compare.** #196's lazy flags: `cmp`, `sub`, `add`, `test`, `and`, `or`, `xor`, `inc` and
   `dec` keep their operands in locals, and a jump, `setcc` or `cmov` after one compares those. Where a label comes
   between, the flags themselves are read, and there `sub`'s overflow flag is written as the sign flag xor "a < b,
   signed", the same bit as the textbook form: `cmp; jl` is 3 WebAssembly instructions where it was 14 to 18. All
   four widths give the same flags as the old form on 73,981,362 cases.
3. **The flags' helpers are always inlined.** Left to the compiler, they stay calls, and one such call makes a
   function's flags bytes in memory. Stockfish as compiled on main after #196 still called `sub64` 24,562 times,
   `add64` 21,638 times and `sub32` 797 times; now it calls none. Its search function went from 27,669 WebAssembly
   instructions to 14,723 when this was made.
4. **The high half of a 64-bit product without a library call.** clang 23 saw a 128-bit multiply in the old form and
   called `__multi3`, with its result in memory (769 calls in Stockfish). The carries are comparisons now.
5. **SSE's 16-bit multiplies in fewer operations**: `pmulhw` and `pmulhuw` in 3 (were 5); `pmaddubsw` by masks and
   shifts, with no shuffle (#196's form). 48,000,000 cases equal a sum worked out one lane at a time.
6. **A vector register copied is a typed value** (`VV`, and the lifter's `movaps` family; both pull requests). A
   union assigned to a union is a 16-byte `memcpy` to the compiler, and no value passes through one. Stockfish's
   evaluation read the `Cpu` 242 times before and 164 after.
7. **The compiler's memory analysis looks further** (`tools/build-app.sh`, `tools/build-side.sh`,
   `crates/pisco/src/build.rs`): its defaults give up after 100 to 150 instructions, and a lifted function is long.
   Stockfish's four hottest functions: 2,048 stores to the `Cpu`, 1,646 with the limits raised; no cost in compile
   time measured on them.
8. **A call through a pointer looks in a table of 1,024 targets first** (`rt/core.c`), before the binary search over
   every function.
9. **`qsort` calls the lifted comparison directly** (#196, `rt/msvcrt.c`): an introsort, one runtime for both widths.
10. **Node starts less** (#196, `web/run-node.mjs`): the app's worker starts before the host's modules are
    imported, a program's end reaches the main thread through a flag in shared memory, and Node keeps the host's
    modules compiled. A 29-line program: 0.153 s before, 0.078 s after.
11. **A loop that runs long in one call enters its function again** (next section).
12. **A lifting bug fixed** (#196): `pextrw` with a memory operand wrote AL. Stockfish worked its NNUE accumulators
    out again each time because of it.

## A loop in a function called once

V8 compiles a function fast first (Liftoff) and well later (TurboFan), and switches at the function's next call. It
never moves a call under way to the better code: a 200,000,000-round loop in a function called once ran as slowly
with the better compiler on as with it off. DAISY's benchmark is that shape, a `main` that calls one function
once, and so is a game's main loop.

So a loop counts its rounds, and at 256 the function calls itself, to go on where the loop is entered (`AGAIN` in
`rt/cpu.h`, the lifter's `count_loops` and `rare_funcs`). The registers are in the `Cpu` at a call anyway; the flags
the loop's first instruction reads go with them. Each such call doubles the count before the next, and after 19 no
more are made. The lifter says how many loops count (`1655 loops count their rounds, in 689 functions; 1015 of them
have a call inside`, for Stockfish).

Which loops count was settled by measuring what the wrong choices cost:

- **Every loop of 64 bytes or more, in every function**: Stockfish got slower (175,058 nodes a second to 160,896)
  and its module 49 % larger (31.5 MB to 46.8 MB). Each loop that counts is one more way into its function, with a
  reload of every register on it.
- **So only in functions nothing shows are called often.** Called often: called from inside a loop, or by itself,
  or by a function that is called often. A function called often gets the better code at its next call anyway.
- **A loop with one way in counts, from the outermost inwards.** Inside a loop with no call the search stops, and
  the loops inside it add their rounds to its count (a loop of 3 rounds around one of a million is entered again
  after its first round): one that counted for itself would be a second way into the outer loop, which the
  compiler then no longer treats as a loop.
- **A loop with a call inside counts too, and the search goes on inside it.** At first it did not ("what it calls
  is called often"). But the loop's own code is not: a function called once, with a 150,000,000-round loop that
  calls another function on one round in 1,024, took 1.58 s where main's code took 1.12 s. Now 1.12 s. The call
  stores and loads the registers on every round anyway, so one more way in costs such a loop little, and a round
  of it may never end (a program's main loop around the loop that does the work), so the loops inside count for
  themselves. Stockfish with this rule and the last one below: 342,743 nodes a second against 334,079 without
  (5 runs each), and a module of 33.2 MB against 34.8 MB.
- **The count is on the way back into the loop, not at its entry.** At the entry it is a way out of the loop ahead
  of the round's stores, and the compiler may not add a store to a path that had none: it kept every register of
  the benchmark's CRC loop in memory (8 stores a round). On the way back there are none, as with no count at all.
- **The count itself costs nothing that was measured**: a loop of four instructions took 424 ms without it and 423
  with it, so a loop of any size counts.
- **A loop is found from the code's graph, as the lifter writes it, not from addresses.** mingw's 32-bit start-up
  ends in a call that never returns, then padding, then the function that jumps to its start: by addresses the
  whole of it was a loop, and `main` was "called from inside a loop". And a jump to another function's entry is
  written as a call of that function, even when this function's instructions run through that entry: it is no way
  round a loop of this one. Stockfish had 684 such loops, each with an entry and nothing that counted.

## The two pull requests side by side

Both were built from the same Stockfish and the same benchmark, on the same machines, runs taken in turn.

| | #196 alone (main) | #197 alone | Together (this page) |
|---|---|---|---|
| Stockfish 19 `bench` on the M1, nodes a second | 370,720 | 416,041 (*) | 492,782 |
| Stockfish 19 `bench` on the Linux machine | 266,444 | 283,789 | 335,380 |
| Stockfish's module | 52.1 MB | 34.4 MB | 33.2 MB |
| DAISY's benchmark with `qsort`, the M1 | 1.245 s | 1.186 s (*) | 1.190 s |
| DAISY's benchmark with `qsort`, the Linux machine | 0.784 s | 0.808 s | 0.802 s |
| A long loop with a call inside, the M1 | 1.219 s | 1.354 s (*) | 1.203 s |
| A long loop with a call inside, the Linux machine | 1.115 s | 1.578 s | 1.123 s |

(*) From an earlier sitting at the Mac the same day, in which #196 did 366,531 nodes a second, 1.195 s and 1.236 s.

- **Where a loop enters its function again.** #196 did it on every jump back whose target does not read the flags,
  in every function, after 1,048,576 rounds, at most 8 times per function in a run ("valves"): 54,616 places in
  6,178 of Stockfish's 15,941 functions. This page's rule gives 1,655 loops in 689 functions. The valves are gone.
- **A crash the valves had.** A valve did not carry the flags, and the direction flag is one of a 32-bit function's
  flags that no instruction's list of flags names. A 32-bit program that copies 3,000,000 bytes backwards in one
  loop (`std`, then `lodsb; stosb` a byte a round) ended with "pisco: fatal": from round 1,048,576 on it copied
  forwards. A loop in 32-bit code keeps all its flags here (`AGAIN_F`), and `fixtures/loops` has such a copy, with
  and without a call inside.
- **What #197 lacked**: the `pextrw` fix (its Stockfish computed the right nodes, but did the accumulators' work
  again), lazy flags, the direct call in `qsort`, the faster start, and loops with a call.
- **What #196 lacked**: changes 3, 4, 7 and 8 above, and the cheaper `pmulhw`.

## Numbers

**The M1** (MacBook Pro, Node 24.22, medians of 3 runs for Stockfish and 7 for the rest, one sitting; the Mac in
use, load average 3 to 6):

| | DAISY, Rosetta | DAISY, lifted to arm64 | PISCO before | #196 (main) | PISCO now | Built for arm64 |
|---|---|---|---|---|---|---|
| Stockfish 19 `bench`, nodes a second | 626,986 | 80,697 | 202,933 | 370,720 | **492,782** | 1,239,659 |
| DAISY's benchmark, with `qsort` | 1.018 s | 1.140 s | 1.499 s | 1.245 s | **1.190 s** | 0.759 s |
| DAISY's benchmark, without | 0.842 s | 0.625 s | 1.187 s | 1.045 s | **1.043 s** | 0.719 s |
| A long loop with a call inside | | | | 1.219 s | 1.203 s | |
| A 29-line program, start to end | | | | 0.060 s | 0.059 s (Node alone: 0.029 s) | |

Every run printed the same checksum, and every Stockfish run searched 2,497,913 nodes. Stockfish under PISCO is at
2.4 times its speed before the work, 1.33 times #196's, 6.1 times DAISY's lifted output and 0.79 of its Rosetta
one. The Mac's own speed moves between sittings (its Rosetta number was 725,926 in the morning), so compare inside
this table only.

**The Linux machine** (a Xeon, two cores' worth of a shared host, Node 24.22), medians of 3 runs for Stockfish, 9
for the benchmark and 15 for the 29-line program, nothing else running:

| | Before | #196 (main) | Now | Built for the machine |
|---|---|---|---|---|
| Stockfish 19 `bench`, nodes a second | 152,460 | 266,444 | **335,380** | 1,067,940 (its own Linux build, AVX-512 code) |
| Stockfish's module | 42.8 MB | 52.1 MB | 33.2 MB | |
| Stockfish's build (`pisco build`, 2 cores) | | 30 min 42 s | 19 min 5 s | |
| DAISY's benchmark, with `qsort` | 1.326 s | 0.784 s | 0.802 s | 0.506 s |
| DAISY's benchmark, without | 0.968 s | 0.653 s | 0.665 s | 0.467 s |
| A long loop with a call inside | | 1.115 s | 1.123 s | 0.859 s |
| A 29-line program, start to end | 0.153 s | 0.078 s | 0.078 s (Node alone: 0.024 s) | |

The lifted Stockfish runs its SSE4.1 code (the virtual CPU reports no AVX); its native build on this machine chose
its AVX-512 code, so that column is not like for like ([research/daisy-speed.md](research/daisy-speed.md) has the
SSE4.1 build's native number, about 700,000).

**Why the benchmark gained less on the M1.** Timed under V8's compilers alone (#197's build, earlier in the work):
on the M1 the fast one alone takes 1.157 s and the better one alone 1.117 s; on the Linux machine, 1.513 s and
0.934 s. Entering the loop again reaches the better code on both machines (the default, 1.030 s on the M1 then,
beats both alone), but on arm64 the better code is not much better for this program. Its main function is 86 % of the run there. Its hot loop is the
program's CRC, which the x86 compiler wrote with SSE shuffles between scalar steps; each round moves values between
the vector and the integer registers.

## What is left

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
- **A loop with two ways in does not count**, and neither does a Linux program's loop with a call inside (a Linux
  program's function is entered where its calls return to as well, so such a loop has more than one way in).
- **Not measured**: the browser (no Chrome on the machine the work was done on; the browser runs the same V8).

## How to measure

```sh
tests/run.sh loops bench                       # the fixtures: right first
BASE=windows-x64 tools/build-app.sh <exe> out/<app>      # its log says how many loops count their rounds
node web/run-node.mjs out/<app>/app.wasm <exe>
node --cpu-prof --cpu-prof-dir=/tmp/prof web/run-node.mjs out/<app>/app.wasm <exe>   # where the time goes
LIFTER_AGAIN=0 ...                             # no loop counts its rounds (the lifter reads it; a lift of its own for pisco build)
```

A machine that is building something gives timings that are wrong by half: wait for it, or count CPU time.
