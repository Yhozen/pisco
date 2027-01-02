# Speed: what lifted code costs, and what was done about it (2026-12-07)

Lifted code is C, one function per function of the program, compiled to WebAssembly. This page records the work on
how fast that code runs: what was compared, what was changed, what each change measured, and what is left.
**Short answer: on an M1, Stockfish's `bench` under PISCO in Node runs at 0.79 of the speed of DAISY's Rosetta
output (492,782 against 626,986 nodes a second); before the work it ran at 0.32, and DAISY's lifted arm64 output
runs at 0.13. On DAISY's own small benchmark PISCO is still behind both of DAISY's outputs on the M1. What is left
is mostly calls, and on arm64 V8's better compiler, which gains little over its fast one on this code. The way past
both is a native build of the lifted C; it is not built.**

The work was done twice on the same day, in two pull requests, and this page is the two put together. The first
(#196: lazy flags, the `pextrw` fix, `qsort`, Node's start) has its own record ([folded](folded.md#daisy-speed-196)).
The second (#197) is the rest of this page. Where the two solved the same thing two ways, both were measured and one
was kept ([the two side by side](folded.md#speed-196-197-side-by-side)).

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
request and are measured in its record ([folded](folded.md#daisy-speed-196)); the others have a line in
`fixtures/loops` that must print what the same source prints built for the machine (`tests/run.sh loops`), and their
numbers are from when each was made.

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
7. **The compiler's memory analysis looks further** (`tools/build-app.sh`,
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
the loop's first instruction reads go with them, and in 32-bit code all of them (`AGAIN_F`): the direction flag is one
of the function's flags, and no instruction's list of flags names it. A loop that lost it copied backwards and then
forwards (`fixtures/loops` has such a copy, with and without a call inside). Each such call doubles the count before
the next, and after 19 no more are made. The lifter says how many loops count (`1655 loops count their rounds, in
689 functions; 1015 of them have a call inside`, for Stockfish).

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
its AVX-512 code, so that column is not like for like. Its SSE4.1 build, the one PISCO runs, does about 700,000
natively, measured under Wine with libgcc's CPU check patched to see no OSXSAVE ([folded](folded.md#daisy-speed-196)).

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

## The speed gate

The instruction tests ([formal-verification.md](research/formal-verification.md), `tests/run.sh insn insn32
insnseq`) found real bugs, and some fixes added work to code that was right: `idiv r/m32` runs about 11 more wasm
instructions per division. Narbacular Drop and Tag run well, so no change may make lifted code slower without
anyone seeing it (rule 9 of [plan.md](plan.md)). Two checks see it:

- **The cost table** (`tests/run.sh cost`, a default step, about a minute): `tools/perf/cost.py` lifts the forms of
  `insn` (2,931, 64-bit) and `insn32` (2,110, 32-bit, as a Windows program), compiles them with an app's flags
  (`crates/pisco/src/build.rs` `cflags`; the 64-bit forms at `-O2`, the 32-bit ones at `-O1`, Narbacular Drop's
  level, and `-O2`), and reads `clang -S`. The 32-bit forms include 267 x87 ones and the memory forms: what the
  two games run (their recipes give the CPU only `fpu`, `tsc` and `cx8`), so the table covers the games'
  instructions. For each form's function: its count of wasm instructions and a hash of
  their opcodes, operands' numbers left out (addresses move when forms are added). The step fails when a form's
  line is not the one in `tools/perf/cost64.txt` or `cost32.txt`, and names the forms with their counts, old and
  new. A pull request that changes the lifted code records the tables again (`COST_RECORD=1 tests/run.sh cost`), and
  its diff shows which forms changed. It says *that* the code changed, not what it costs. It is skipped when the
  clang is not `packaging/toolchain.lock`'s wasi-sdk (another clang emits other code).
- **Speed by running** (`tests/run.sh perf`, not a default step; `tools/perf/ab.sh <ref> [perf32 bench nd tag]`):
  `<ref>` is checked out in a git worktree (`out/perf/base`) with its own `pisco`, lifter and build cache, and this
  checkout is the head. The same programs are built by both and run in Node:
  - `fixtures/perf32` (below), lifted and compiled at `-O1`, and `fixtures/bench` at `-O2`: each workload's ms; the
    checksums must be the same on both sides.
  - Narbacular Drop and Tag: `pisco build recipes/<app> --yes` on each side (the installers fetched once from
    DigiPen into `~/.pisco/inputs`; a download that fails skips the game in one line), then the recorded session
    with `SW_STRICT=1 SW_CLOCK=16667 SW_D3D9_STATS=1` under `tools/perf/frames.mjs`, which stamps each `pisco:
    checkpoint` line with the wall time and the CPU time of the process and those under it (every thread's
    `schedstat`, in ns). Measured: CPU ms a frame from `level-title` to `level` (1,050 frames in Narbacular Drop's
    first level) and from `tutorial` to `tutorial-4` (slides); Tag from `level2-gun` to `erase` (618 frames in
    level 2, painting). The wall time a frame is said beside it (`-wall`), not gated: with another job on this
    4-core machine, base against base, Narbacular Drop's level moved 8.7 % in wall time and 0.3 % in CPU time. Each
    run's checkpoint lines must be the side's recorded trace
    (`recipes/narbacular-drop/traces/menu-to-level.txt`, `recipes/tag/traces/level2-paint.txt`), and every run of
    a side the same. Tag's moved with lifted code that computed the same values (a few Direct3D calls more or fewer
    a checkpoint, every checkpoint at the same frame; [the triage](research/formal-verification.md#triage-2026-12-09)),
    and with where its heap began: a 32-bit app's blocks are the runtime's malloc's, after the runtime's data, and
    48 bytes of strings in `rt/process.c` (#278) gave a few texture `AddRef` and `Release` calls more or fewer a
    checkpoint, the same draws; so did an `SW_` variable of 200 bytes more (the environment is malloc's too). Both
    were the heap: Tag draws its paint in the order of its objects' addresses (the triage, *Found*), and a change
    to the lifted code makes the data before the heap longer or shorter. The heap now starts at a 1 MiB boundary
    after them (`rt/process.c`'s `main`): with 48 bytes less of the runtime's data, or 777 bytes more of `SW_`
    variables, the trace is the same. It moved once more with the same cause (#364): `GetVersion` read the
    version from the registry, whose values are malloc's blocks, so they were made at the C runtime's first call
    and not at D3DX's first registry call, later. The version is now read without loading the registry
    (`rt/windows/registry.c`), and the trace is the recorded one. And a third time (#463): Tag has the DirectX SDK's
    code that asks Windows Management for the video memory, and the first answer to it left some 70 small blocks in
    the heap (tables, objects, the names of their methods). They are now in the runtime's data
    (`rt/windows-x86/wmi.c`), and the trace is the recorded one. It moved again when the entries of Direct3D 9's
    tables of shaders and pipelines grew (San Andreas's texture stages and stencil test, 2026-12-22): the tables were
    malloc's blocks too. With blocks of the old sizes in their place the trace was the recorded one, so the entries'
    size was all of it. A table's first 64 entries are now the runtime's own data (`rt/windows-x86/d3d9_gpu.c`), so
    that an entry can grow, and the trace was recorded again: 4 calls more in 28 million, all of them a texture's
    `AddRef` and `Release`, the same draws and bytes. And once more (#690): the C runtime's `__mb_cur_max` was a block
    of 8 bytes made before the app's first, which put each small block after it elsewhere. It is the runtime's data
    now (`rt/msvcrt.c`), and a 32-bit program of ours has its blocks where `main` has them. A moved Tag trace now says the app did other work, or that the data and the
    environment crossed the next 1 MiB boundary ([memory.md](memory.md#32-bit-apps-an-image-that-must-load-low): the
    runtime's `HeapSize` table depends on absolute addresses), and stops a fix until that is understood.
    In CI the gate runs (`.github/workflows/proofs.yml`, the `speed` jobs) on a pull request that touches any file
    the two games are built from, not only `rt/cpu.h`, `rt/avx.h` and the lifter: #278 changed `rt/process.c`, which
    that list did not name, and Tag's trace moved on `main` with no job to see it ([the
    list](../tools/proofs/README.md#the-nightly)).
  - Each round runs base, head, then base again; seven rounds; a workload's time is the least of its runs. The two
    base series give the noise (`base again`). A workload fails when head is slower than base by more than 3 %, or
    twice the noise if that is more. `PERF_LIMIT` sets the floor, `PERF_LIMITS` a workload's own
    (`<app>:<window>=<percent>`). `PERF_PAIRS` sets the rounds; one round is a smoke test, not a measure (it failed a workload base against base).
  - **On GitHub's runners** (`CI` set) the floor is 5 %, and 10 % for Narbacular Drop's tutorial
    (`nd:tutorial=10`). It was 10 % for all until the runners' noise was measured: 22 runs of
    `.github/workflows/proofs.yml`'s speed jobs (2026-12-11 and 12-12): 20 pull requests that did not change the
    games' code, so head against base is noise too, and 2 nightlies against `tools/perf/baseline`. The largest
    moves, head against base and base against base again:

    | Workload | head slower than base, at most | head against base, mean of the sizes | base again, at most |
    | --- | --- | --- | --- |
    | Narbacular Drop, level | +4.1 % (base again +0.7 %) | 1.0 % | 3.8 % |
    | Narbacular Drop, tutorial | +5.3 % (+3.3 %), +5.2 % (-0.5 %) | 2.3 % | 8.7 % |
    | Tag, level 2 | +2.3 % | 0.7 % | 4.5 % |

    With these floors and twice the noise, none of the 66 would have failed; at 3 % for all, 4 would have. The
    tutorial is short (0.1 ms a frame).
  - `tests/run.sh perf` compares with `PERF_REF` (default: the commit where `HEAD` left `origin/main`) and runs
    `PERF_WHAT` (default: all four). `tools/perf/baseline` holds a pinned commit, `tools/perf/ab.sh baseline` uses
    it: the nightly compares with it, so small steps cannot add up unseen; it moves in a pull request of its own,
    when a cost has been measured and accepted (one it found, and the move after its fix: [Narbacular Drop's
    drift](#narbacular-drops-drift-since-040-2026-12-21)). Exit status 1 when a workload fails or a check does not
    hold, 2 when it cannot run.
  - Time: the first run builds each game on both sides (Narbacular Drop about 4 minutes a side, Tag 11 to 22), then
    a round takes about 30 s for Narbacular Drop (a session of 10 s), 4 minutes for Tag (76 s), 12 s for `perf32`.

### perf32

`fixtures/perf32` is for a machine without the games: a 32-bit Windows program with no C runtime and no SSE,
built as `fixtures/x87` is (`-march=i586 -mfpmath=387`), its hot loops in assembly where Visual C++ 7.1's idioms
matter. Its six workloads come from a `node --cpu-prof` of each game's session (the lifted functions with the most
self time, their instructions read in the games' executables with `objdump`), not from a guess:

| Workload | What it stands for |
|---|---|
| `filter` | Narbacular Drop's hottest lifted function (6.3 % of its session's main thread): D3DX's texture filter, float pixels averaged and stored as bytes with `fistp`, the control word set to truncate around the loop |
| `ftol` | the C runtime's `_ftol2` (1.3 %): `fistp qword`, `fild`, the difference's sign, `adc` and `sbb`, called for every value |
| `cull` | the game's own tests of spheres and planes (four of its ten hottest functions): dot products, `fcomp`, `fnstsw ax`, `test ah, 0x41` / `jnp` |
| `matrix` | Tag's hottest lifted function, 12 % of all its session's time: `D3DXMatrixMultiply`, its columns held in four registers, `fld st(3)`, `fmul` from memory, `fxch`, `faddp`, and `ffree` instead of pops |
| `transform` | D3DX's vector code (Tag's third): points through a matrix, divided by w, normals normalized with `fsqrt` |
| `parse` | D3DX's table-driven parser and its text measuring (the integer code among the hot functions): 16-bit tables read with `movsx`, a stack of states, bytes scanned to a zero |

What the profiles showed: lifted code was 34 % of Narbacular Drop's session in its main thread (the rest: the
runtime's MP3 decoder and mixer, the GPU ring, the draw calls) and 57 % of Tag's. In the 30 hottest lifted functions
of each, weighted by their time: about 45 % integer moves and address arithmetic, 20 % branches and compares, 16 to
22 % x87 loads and stores, 10 to 12 % x87 adds and multiplies, 2 to 3 % x87 compares, and almost no division (one
`div` in the first 1.5 KB of the 60 functions). The tools that read the profiles were throwaway scripts; the way is
`NODE_OPTIONS="--cpu-prof --cpu-prof-dir=<dir>" pisco run <image> --session ...` (the game's thread is the worker's
profile, `*.1.*.cpuprofile`), self time summed by function name, and `objdump -d` of the executable at the address in
the name (`f_<address>`; a DLL loaded elsewhere than its preferred base is shifted, as Tag's `d3dx9_35.dll` at
0x600000).

**Checked:** base against base (the same commit built twice, its Tag image the same digest) and a slowed helper:
`fpush` in `rt/cpu.h` given four volatile adds made `perf32`'s x87 workloads 15 to 180 % slower and failed them,
`parse` (integer) +0.4 %, passed; an extra compare in `add32`'s flags failed `tests/run.sh cost`, naming 41 64-bit
and 29 32-bit forms.

Base against base (70046a5c built twice, seven rounds, 2026-12-09, this 4-core Xeon shared with other agents' builds,
load average 1.7 to 2.1): head against base, then the second base series against the first.

| Workload | head vs base | base again |
|---|---|---|
| `perf32` filter, ftol, cull, matrix, transform, parse | -0.3, +1.1, 0.0, -1.5, -1.8, -1.4 % | +0.3, 0.0, +0.2, -0.9, -0.5, -1.8 % |
| `bench` calls, bytes, sort, float, memory (26 to 760 ms) | 0.0, -1.3, +4.4, +3.8, -4.3 % | +7.7, -5.3, +7.6, +1.9, -4.8 % |
| Narbacular Drop's level, CPU / wall | -0.3 / -8.7 % | -0.3 / +4.5 % |
| Narbacular Drop's slides, CPU / wall | 0.0 / -7.7 % | +7.2 / +17.0 % |
| Tag's level 2, CPU / wall | +3.6 / +4.8 % | +2.4 / +4.6 % |

`perf32` is within 1.8 %, Narbacular Drop's level within 0.3 % in CPU time. Not within 1.5 %: `bench` (its short
workloads), Narbacular Drop's slides (140 ms of CPU in the window; this run's CPU time was the 10 ms clock ticks,
since then every thread's `schedstat`) and Tag (2.4 to 3.6 % on a busy machine). Wall time on a shared machine
moves by 5 to 17 %; that is why the games are gated on CPU time. On a quieter run (load 1.2) the noise was 0.0 to
1.8 % for `perf32`, 0.9 to 2.1 % for the games.

**`bench` fails an A/A run here** (2026-12-12, the atomics fix, #307). The gate gave `bench bytes` +4.2 % (base again
+0.8 %), a FAIL, for a change that left `bench`'s wasm the same instruction for instruction. A control with the two
sides' `app.wasm` identical, every constant included (the base worktree at a path as long as head's), gave `bytes`
+4.2 % (base again +6.7 %), +4.2 % (base again 0.0 %: a FAIL) and -2.4 %, and `sort` -5.7, -1.2 and -3.7 % in three
runs. So the least of seven runs is not enough for `bench`'s short workloads on this machine: base again can stay
near 0 while head sits 4 % off. Read a `bench` FAIL only after the same comparison with the two sides' wasm equal
(or `llvm-objdump -d` of both showing only moved constants). Where those constants come from: `ab.sh` builds the
base in `out/perf/base`, 14 characters deeper than head, and `stb_image.h`'s asserts hold `__FILE__`, so every
`ab.sh` run of `bench` moves the end of the string pool by that many bytes; nothing after the pool moves.

### The audit: what the fixes cost

Two comparisons with HEAD (70046a5c's lifted code; `tools/perf/ab.sh`, seven rounds, load average 0.6 to 2.4, CPU
time for the games):

- **f97c12f** (before #217): everything between, the runtime's changes too.
- **HEAD without the fixes** (a branch made for this, not merged: HEAD with #217's `crates/lifter` and `rt/cpu.h`
  changes and the shift-by-CL flags fix of `insnseq` reversed): what the instruction fixes alone cost.

| Workload | HEAD vs f97c12f (noise) | HEAD vs HEAD without the fixes (noise) |
|---|---|---|
| `perf32` filter | +1.0 % (0.3) | -2.0 % (1.3) |
| `perf32` ftol | +0.6 % (0.6) | -0.6 % (0.6) |
| `perf32` cull | +1.3 % (0.5) | -0.7 % (0.5) |
| `perf32` matrix | +0.9 % (0.0) | +0.3 % (0.3) |
| `perf32` transform | 0.0 % (1.8) | -2.9 % (0.3) |
| `perf32` parse | +0.4 % (0.2) | -0.4 % (0.0) |
| `bench` calls, bytes, sort, float, memory | 0.0, -0.7, +1.0, 0.0, -4.7 % | 0.0, 0.0, +2.9, 0.0, +1.5 % |
| Narbacular Drop's level | -3.0 % (2.5) | -1.3 % (1.6) |
| Narbacular Drop's slides | -0.3 % (1.0) | +1.2 % (0.9) |
| Tag's level 2 | +9.8 % (0.9), not the same work | +3.1 % (2.0) |

- **The fixes cost nothing measurable** on `perf32`, `bench` and Narbacular Drop: every row is within the noise or
  faster. Tag's level 2 is 3.1 % slower with them, against 2.0 % of noise: inside the gate's limit (4.0 %), and
  above its noise. The profiles found almost no division in the games' hot code, so where those 3 % come from is
  not known; it is the number for A2 to look at.
- **The fixes change what Tag computes**: without them its run reaches every checkpoint at the same frame but makes
  a few Direct3D calls more or fewer (607,768 against 607,766 calls by `menu-start`, and so on to the end), the
  same on all seven runs. With them it is the recorded trace. Narbacular Drop's trace is the same either way.
- **Against f97c12f, Tag does other work:** its session's checkpoints fall 118 to 142 frames later at HEAD (the
  virtual clock's rules changed between), and from `level2-gun` to `erase` it makes 1,352,825 Direct3D calls
  against 1,322,640 (2.3 % more) in other scenes. Its +9.8 % is not the lifted code alone: the second comparison is the one for
  the fixes.

### Narbacular Drop's drift since 0.4.0 (2026-12-21)

The nightly of 2026-12-21 failed its Narbacular Drop job (#406): on 118b555, the level was +5.3 % in CPU time a
frame against `tools/perf/baseline` (0.4.0), above the 5 % floor, with base again at -1.4 %. The wall time a frame
did not move (-1.3 % in the job run again). Measured since, all `tools/perf/ab.sh <baseline> nd` on GitHub's runners,
seven rounds, in a workflow of a branch made for this (runs 50781309956, 50785269558, 50787069365; the branch is
deleted):

- **It is not noise.** 118b555, six runs: the level +5.3, +5.1, +5.5, +6.0, +3.1, +4.8 %, the tutorial +8.5,
  +10.3, +7.6, +10.2, +11.9, +10.2 %. `main` at 935b873 (#404 since, a Direct3D 11 change): the level +5.9, +2.2,
  +4.8 %. The runners were AMD EPYC 7763, 9V74 and 9V45 and Intel Xeon 6975P-C and Platinum 8370C; aefd5da was
  +5.6 % on a Xeon 6975P-C, so it is not one maker's.
- **One run is not a measure of a commit.** 62c4297 was +5.0 % once, then +0.4, +0.8 and -0.5 %. A commit's runs
  were up to 5.5 points apart while base again stayed under 2 %: `base again` is the noise inside a run, not
  between two machines. The nightly's level before: -1.1 % on 12-18, +3.3 % on 12-20 (4868e6b).
- **It came in steps, over several pull requests.** The level against the baseline, the mean of each commit's runs,
  in `main`'s order:

  | `main` at | the change it merged | runs | level, mean |
  | --- | --- | --- | --- |
  | f4fb365 | #361 bsr/seh32 | 4 | -1.9 % |
  | bc6476a | #375 bsr/picture-modes | 2 | -1.5 % |
  | 5ff7c25 | #376 bsr/picture-processors | 2 | -0.3 % |
  | 94b9c97 | #373 bsr/gpu-sync-lazy | 2 | +2.9 % |
  | 64b2d9c | #377 bsr/pipelines | 2 | +3.6 % |
  | 452a5ce | #372 bsr/gpu-sync-deferred | 3 | +3.9 % |
  | ac5b14c | #381 bsr/gpu-sync-memory | 2 | +4.2 % |
  | aefd5da | #379 bsr/picture-longest-frame | 3 | +6.0 % |
  | 118b555 | the nightly's, 23 merges later | 6 | +5.0 % |

  Each of these pull requests passed its own gate, head against its base: #373 +2.1, +1.7, +3.5, +4.8, +3.3 %
  (five runs, all slower); #372 +0.2, +2.2, +1.1, +3.7, +2.0 %; #377 +1.1, +2.6 %; #379 +2.1, +1.1, +0.8 %; #381
  +1.0, -1.6 %. No one of them is over the floor; together they are. This is what the baseline is for.
- **None of them changes what Narbacular Drop runs each frame, that we found.** #379's clock (`rt/clock.c`,
  `[quirks] longest_frame`) returns early on a virtual clock, and Narbacular Drop's recipe has no such quirk. #373's
  runtime part is `rt/windows/d3d11.c`, a library Narbacular Drop's image does not load, and in `rt/d3d12_cmd.h`
  (which Direct3D 9's front end includes) a flag's `#define` and comments; its Node part is the null back end's
  account of what the page would send (`web/gpu/null.js`, `sent.js`), which runs on Node's main thread beside the
  app's: a count for each buffer and texture write, an account and a trace line built at each present, and a list of
  buffers by address kept on each create and destroy.
- **On another machine it is not there.** On a 4-core Intel Xeon at 2.5 GHz (a cloud VM), `main` (935b873) against
  the baseline: the level +0.8 % (base again -0.8 %), the tutorial +0.0 %. On that machine, the same image with the
  null back end's account for Direct3D 9's records turned off (a switch made for this, not kept): the level's CPU
  ms a frame, five runs each, taken in turns, 2.533 at least both ways (means 2.62 with it and 2.57 without). One
  profile of the whole session each (`node --cpu-prof`): Node's main thread busy 1,611 ms at the baseline and
  1,726 ms at `main`, the app's thread 7,502 and 7,812 ms; one run each, not a measure.

**Where it goes, by thread** (measured after, on 2026-12-21). `tools/perf/frames.mjs` was made to write each
thread's CPU time (`/proc/<pid>/task/<tid>/schedstat`) at each checkpoint, in a workflow of a branch made for this
(runs 50819973116, 50822323968 and 50824273040; the branch is deleted). Six rounds a job, on GitHub's runners (4
vCPUs: AMD EPYC 7763, 9V45 and 9V74, Intel Xeon 6973P-C and 6975P-C). The window is `level-title` to `level-hint`
(390 frames) and not the gate's `level`: that one ends where the session does, and the app's threads are often gone
when it is read. A side's number is the median of its runs (base and base again together), in CPU ms a frame.
`main` (9abdce2) against the baseline, four jobs:

| Thread | baseline | `main` | |
| --- | --- | --- | --- |
| Node's main thread: the null back end | 0.20 to 0.25 | 0.26 to 0.30 | +20 to +31 % |
| V8's own threads (`V8Worker`: the garbage collector's helpers, the compiler) | 0.24 to 0.26 | 0.29 to 0.33 | +21 to +25 % |
| the app's thread: the lifted code | 0.74 to 1.00 | 0.75 to 1.02 | +1.0 to +2.3 % |
| all | 1.19 to 1.50 | 1.31 to 1.62 | +7.3 to +10 % |

Two jobs of `main` against itself: each thread within 3.2 %, all within 1 %.

- **Not the lifted code.** The app's thread is 1 to 2 % slower. #373's runtime part leaves Narbacular Drop's
  `app.wasm` the same bytes (8,901,575 at its parent and at it); #373 against its parent, two jobs: Node's main
  thread +14 and +16 %, the app's and V8's threads within 2 %. Its parent with only #373's `web/`: the main thread
  +7 and +11 %.
- **Node's main thread and V8's threads, 40 % of what the gate counts, grew by a fifth to a third.** With the null
  back end's account turned off (a patch made for this: no count of writes, no list by address, no account at each
  present), `main` against `main`, three jobs: the level -2.4, -3.8 and -3.4 % in the gate, the main thread -9 to
  -27 %, V8's threads -13 to -17 %.
- **Profiles** (`node --cpu-prof`, a sample each 100 µs, and `--trace-gc`; two jobs on EPYC 9V74): the main thread
  busy 0.27 and 0.35 ms a frame at the baseline, 0.37 and 0.42 at `main`; of that the garbage collector 0.032 and
  0.035, then 0.069 and 0.061. Scavenges 0.110 and 0.108 a frame, then 0.117 and 0.122, each longer (0.23 ms, then
  0.31); at `main` two full collections in the session, at the baseline none.

What the null back end did for each of Direct3D 9's records (in this window 167 draws a frame, six vertex buffers
made and six destroyed, fifteen locks), and did not need to:

- **a trace line's text made for every record, the trace off too** (`trace()` checked after it was given the
  text). Before 0.4.0 already. Without it V8's threads take half the time: it made most of the garbage.
- **a promise for every record**, so the ring's reader woke the writer at every record: `null.js`'s `handle` was
  `async`. Since #358, whose reader wants a promise only from a record that must finish before the next
  ([rendering.md](rendering.md#what-a-draw-costs-the-back-end)); the page's back end gave none for the others.
- **a walk over the list of buffers by address, at each buffer made and destroyed** (#373). Direct3D 9's buffers
  have no address, and were in the list all the same.
- **the format of every resource ever made, kept** (#377): a map that only grew, six entries a frame.

None of the four is the account of what the page would send, which stays. Since the fix (2026-12-21) the null
back end does the four no more: `tracing()` before a line is made, `handle` returns a promise only for a wait that
has not come and for a list's execute, only buffers with an address go in the list (found by halving it), and a
resource destroyed is forgotten. The same workflow, six rounds a job, three jobs a row (the level and the tutorial
as the gate says them; the threads in `level-title` to `level-hint`):

| | level (gate) | tutorial (gate) | all threads | main thread | V8's threads | app's thread |
| --- | --- | --- | --- | --- | --- | --- |
| the fix against `main` | -18.6, -18.9, -16.4 % | -2.9, -6.7, -2.6 % | -20 to -22 % | -51 to -52 % | -46 to -49 % | -3 to -4 % |
| the fix against the baseline | -11.0, -16.7, -14.9 % | +8.3, +7.0, -1.3 % | -13 to -18 % | -38 to -47 % | -35 to -40 % | -2 to -3 % |

Each part alone against `main`, two jobs each, the level in the gate: the trace's text -12.3 and -12.9 % (the main
thread -28 and -35 %, V8's threads -47 and -50 %); the promise -6.0 and -3.3 % (the main thread -13 and -20 %); the
list by address -1.4 and -3.0 %, and the map of formats -0.1 and +3.7 %, both inside the noise. The wall time a frame
moved -2 to -4 % against `main`, -1 to -4 % against the baseline. Every run's trace was the recorded one.

Still not known: the tutorial. It is 0.07 to 0.12 ms a frame, four fifths of it the app's thread; at `main` it was
+2.4 to +7.6 % against the baseline (four jobs), and the fix takes 3 to 7 % off that, not all of it. What is left
was not split further.

`tools/perf/baseline` moved from 0.4.0 (70046a5c) to the merge of that fix (031c09be, #410) on 2026-12-21. With the
fix the level was 11 to 17 % under 0.4.0: room the nightly would have let a new drift take before it said so. What
the move accepts: the account of what the page would send (#373), which stays, and what was left of the tutorial
against 0.4.0 (+8.3, +7.0, -1.3 %), which was not split further. Tag passed the nightly's check against 0.4.0 in each of the
seven nightlies to 2026-12-21; its change since 0.4.0 was not measured apart.

### AArch64

The gate's programs are x86 ones, so they say nothing of the AArch64 front end (`crates/lifter/src/a64.rs`, which
`tools/multiisa` uses). `fixtures/a64bench` is its own: fib, FNV, a heapsort, a float transform that clang turns
into NEON, random loads, and two shapes iOS code has, Objective-C message sends through a dyld-style stub and C++
virtual calls. `tests/run.sh a64bench` checks the lifted checksums against the host's; `tools/perf/a64/ab.sh
<lifter> <lifter>` times two lifters' code in Node beside the same C compiled straight to wasm (`direct.wasm`, the
most the lifted code could be). A change to the C the AArch64 front end writes says its numbers from there.

wasm has no fused multiply-add, and Arm's FMLA and FMADD round once, so by default each lane calls libm's `fmaf` or
`fma`, in software (UIKit's and Core Graphics' CGFloat is a double). Built with `-msimd128 -mrelaxed-simd
-DA64_WASM_RELAXED_FMA` (`CFLAGS` to `ab.sh`), `rt/linux-a64/a64.h` uses the engine's relaxed multiply-add instead,
which is the host's fused one where it has one (x86 with FMA3, every arm64) and not where it has not, so a page
loads that build only after it has checked (`tests/a64fma/probe.mjs`), and the default one otherwise; Safari has no
relaxed SIMD and gets the default. `tests/run.sh a64fma` checks both builds against this machine's `fmaf` and `fma`
on 2 million cases each. The float workload, Node 24 on x86 with FMA3, the median of 7: 280 ms by default, 155
relaxed (`direct.wasm` 55); the other six the same.

Big copies and fills: libsystem_platform's memmove and memset move 64 bytes a turn through q registers, which the
lifted code does lane by lane. `LIFTER_A64_HLE=<file>` (lines of an address and memcpy, memmove, memset or bzero)
leaves such a routine to the host (`rt/linux-a64/a64.h`'s `A_HLE_*`), which in wasm built with `-mbulk-memory` is
one `memory.copy` or `memory.fill`. `fixtures/a64copy`, 300 rounds of 1 MB copies and 4 KB fills, Node 24, the median
of 7: 62.6 ms lifted, 42.1 lifted with `-msimd128`, 30.5 with both routines by the host (and 152.8 without
`-mbulk-memory`, where `memmove` is a byte loop: the option wants it). `tests/run.sh a64hle` checks the checksums.

The condition flags: the lifted code keeps N, Z, C and V in globals, which the C compiler must store at every compare.
`LIFTER_A64_FLAGS=abi` keeps them in each chunk's locals instead, which the AAPCS64 allows (no function may count on
them after a call or at its entry); a chunk writes them back only where a branch leaves it, since a guest function
can span chunks (`fixtures/a64flags`). `fixtures/a64bench` for this machine (x86, the median of 7): fib 27 to 24 ms,
objc 177 to 163, virt 257 to 209, the rest the same. In Node 24 it is mixed (the median of 11: fib 35.8 to 31.6 ms,
virt 424 to 405, sort 578 to 597, and with `LIFTER_A64_TARGETS` and `-flto` objc 155 to 187), so it is off unless
asked for. `tests/run.sh a64flags` checks it.

The registers: the lifted code keeps x0-x30 in one array, `X[32]`, so the C compiler may take a store to one element
for a store to any other only where it can see both indexes. `LIFTER_A64_XREGS=scalar` makes them 32 globals of their
own, `X_0` to `X_31` (`rt/linux-a64/a64.h`'s `A_XREGS_SCALAR`); the runtime still reads `X`, so `a_run` and the
lifted calls into `a_jit` and `SVC80` copy the 32 across. In Node 24 (`fixtures/a64bench`, `-msimd128
-mbulk-memory`, the median of 9) fib goes from 35.7 to 31.4 ms and the rest stay within 5%; with `LIFTER_A64_TARGETS`
and `-flto`, fib 30.4 to 25.7 ms, and sort and objc move by up to 10% either way between builds that differ only in
where `X_0` to `X_31` are defined and whether `a_run` copies them (how LTO inlines the entry), so read those as noise.
For this machine it is slower (fib 26.5 to 32.2 ms: in a position-independent binary each global is a load of its
address first), so it is off unless asked for, and meant for wasm. `tests/run.sh a64xregs` checks it, with the
platform call, the host's `memcpy` and the JIT's mix.

## How to measure

**The page's drawing, against a frozen version.** `tests/run.sh drawcost` draws the frames of three captures with this tree's back end and with that of the commit in
`tests/drawcost/frozen`, in turn. It fails when a draw is lost, when the device is asked for anything more often or given more bytes (of uploads and submits, whose number
is a matter of time, 2 in 100 more are let pass), or when a frame takes more than 1.3 times as long. It needs no graphics card, so CI runs it. It fails when each upload is copied twice, and when each
draw sets its pipeline twice. What only costs V8 time is seen from 1.3 times on: what slowed Metro Exodus by a sixth (`Array.fill` a draw) is not. A change that has to ask for more says why and moves the commit.

**A game in Chrome, two versions in turn.** `node tools/perf/page-ab.mjs <game.json> <ref> [<ref>]`, on the machine with the game and the card: each version's page
code with the same built game, one run after the other, a browser profile for each. The file says how the game is brought to the place that is measured, and stays on that
machine. Draws a frame are compared first: two versions that draw unlike amounts are not compared in speed.

```sh
tests/run.sh loops bench                       # the fixtures: right first
BASE=windows-x64 tools/build-app.sh <exe> out/<app>      # its log says how many loops count their rounds
node web/run-node.mjs out/<app>/app.wasm <exe>
node --cpu-prof --cpu-prof-dir=/tmp/prof web/run-node.mjs out/<app>/app.wasm <exe>   # where the time goes
LIFTER_AGAIN=0 ...                             # no loop counts its rounds (the lifter reads it; a lift of its own for pisco build)
tests/run.sh cost                              # did a form's lifted code change? (COST_RECORD=1: it was meant to)
tools/perf/ab.sh origin/main perf32 bench      # this checkout against main, the fixtures (a few minutes)
tools/perf/ab.sh origin/main nd tag            # and the games (fetched by pisco build --yes; Tag an hour the first time)
```

A machine that is building something gives timings that are wrong by half: wait for it, or count CPU time (the
games' rows in `ab.sh` are CPU time for that reason).

**What was looked at and left** (2027-01-02, an audit of the two weeks before). The store of translated shaders is emptied when either translator changes: the one for Direct3D 12 uses 20 parts of
the other, so that is right, and for Direct3D 11 it costs 1.9 s of translation once (2,753 shaders). Upload memory may be 64 parts of 2 MiB: Metro used 9, Gothic on Direct3D 12 up to
51. Compute shaders' modules let go and made again: 553 in a minute of Metro, as many as in December.
