---
date: 2026-12-16
measured:
  pisco: this branch, on main at 7d99bdb with #353 (fixtures/a64bench, tools/perf/a64)
  jit: Unicorn 2.1.4 (QEMU's TCG), its C library from the unicorn Python package
  clang: 18.1.3 (Ubuntu), the AArch64, x86-64 and wasm32 targets
  node: 24.22.3 (*What was measured*); 22.23.5 for the overnight branches and from *Against a JIT that writes wasm* on
  host: the 4-core x86-64 test VM, nothing else running
status: research; tools/aotjit and the lifter options it uses (LIFTER_A64_JIT, LIFTER_A64_ONLY, LIFTER_A64_TARGETS);
  the overnight branches a64-fma-test, a64-relaxed-fma, a64-hle, a64-flags, a64-xregs, a64-hybrid, a64-live,
  a64-interp, a64-retier, a64-cache, a64-fastlift, a64-wide, a64-bigfn, a64-shared and a64-cross; tools/aotjit/a2w.py and vsjit.sh, a
  simple AArch64-to-wasm translator to measure against; tools/aotjit/hybrid.sh, the two in one wasm process; tools/aotjit/live.sh, the
  tier-up from one to the other while the program runs; LIFTER_A64_LOCALS, the registers of chunks that call nothing
  in locals; live.mjs's RETIER, a second lift, QUICK, a quick first one, and CACHE, the lift kept;
  tools/aotjit/compilecost.sh, what a framework's worth costs to lift, compile and load; LIFTER_A64_NOSEGS and
  LIFTER_A64_SERVE, a lift of a few chunks of a big program; live.mjs's SHARED and tools/aotjit/shared.sh, a
  framework's lifted code kept for the next program; live-glue.c's CROSS, the callers that keep crossing into lifted
  code lifted too, LIFTER_A64_NORET, a function's re-entry after a call left to the JIT, a2w.py's CALLS, a caller's
  calls counted as work, and live-lift.sh's LIVE_CG, no MachineLICM (branch a64-cross); LIFTER_A64_MAXT, a site's
  targets past 1,000 found by lookup, and no SLP vectorizer (branch a64-megasite); LIFTER_A64_IC, inline caches at
  call sites, and live.mjs's IC, which feeds them from the running program (branch a64-ic)
---

# iOS in a tab with a JIT: what pisco's lifted code adds

iOS can run in a browser tab on unkernel (Linux built for wasm), its AArch64 code run by an emulator that compiles
it to wasm as it goes (a JIT). This page asks whether pisco, which lifts AArch64 code to C and compiles it to wasm
ahead of time, can make that faster, and how the two would work together. It measures on `fixtures/a64bench`, seven
workloads with two shapes iOS code is full of: Objective-C message sends through a dyld-style stub and C++ virtual
calls.

Reported for one such demo, and not measured here (its post could not be read from this machine): Home about 8 s
after a saved machine is restored, 36 fps while swiping, and about 30 s for an app's first launch while the JIT
compiles it.

## Short answer

- **Yes, as a second tier above the JIT.** Lifted code ran 4 to 18 times faster than a JIT of the same kind (QEMU's
  TCG, through Unicorn) on every workload, natively. kwemu's own JIT was not measured (below, *Not measured*).
- **The mix works and needs no list made by hand.** The JIT runs the program and counts where it spends its
  instructions and where each `blr` and `br` goes; pisco lifts only the hot functions, with those call targets; then
  the JIT runs until it reaches a lifted function and the lifted code runs until that function returns. On the
  seven workloads the mix was 4 to 18 times faster than the JIT alone, and at most a quarter slower than everything
  lifted.
- **The JIT's call targets make lifted code faster too.** With them, pisco calls the common targets of an indirect
  call directly, where the C compiler can inline them: in wasm, message sends 1.7 times faster and virtual calls
  2.1 times. With the two other changes of this branch (below) and LTO, 2.3 and 2.25 times main's.
- **Against a JIT that writes wasm, pisco's gain is in calls.** A simple translator that writes one wasm function
  per guest function and leaves the optimizing to V8 (`tools/aotjit/a2w.py`) ran the loops about as fast as pisco's
  lifted code; message sends and virtual calls ran 1.8 to 1.9 times faster lifted with the JIT's targets and LTO
  than the best of its three variants (*Against a JIT that writes wasm*, below). iOS's UI code is mostly the second
  kind: `objc_msgSend` on every method call.
- **The two run together in one wasm process at lifted speed.** With the translator running everything and pisco's
  lifted code for the hot chunks, calling each other wasm to wasm, the mix was as fast as everything lifted (message
  sends 3.4 times the translator's speed, virtual calls 3.6 times) (*Both in one wasm process*, below). Two things
  decide it: the hot set has to take the loops with the functions they call, and the flags must not be shared.
- **And the tier-up can happen while the program runs, on the JIT's own profile.** The translator counts entries,
  loops and call targets as it goes; after one run pisco lifts what turned out hot, in about a third of a second,
  and the module loads into the running process in about 1 ms. The runs after it were within about a fifth of
  everything lifted, message sends and virtual calls 4 to 5 times faster than the first, with no restart and no
  profile made beforehand (*Tiering up while it runs*, below).
- **And a second lift catches what the first missed.** Targets the JIT's profile had no room for kept crossing back
  into the JIT; lifting what the lifted code still calls the JIT for, in the background again, took frames of
  virtual calls with 64 targets from 5.4 to 3.1 ms and sends from 2.5 to about 1.8 (*A second lift*, below).
- **And the lift can be kept for the next start.** With the module kept, as a browser would keep it, a second start
  loaded it in 2.5 ms and ran frames lifted from the first: sends with 64 targets at 2.0 ms from the second frame,
  where a start without it spent its first 60 to 100 frames in the JIT at about 7 (*Keeping the lifted module*,
  below).
- **An interpreter's switch tiers up too.** A bytecode interpreter (a jump table, as a script engine without its
  JIT is) ran 1.7 times the translator's speed lifted, and twice as fast again once the lifted code kept the guest's
  registers in wasm locals inside chunks that call nothing: a frame's worth went from 5.0 to 2.5 ms after the
  tier-up (*An interpreter's switch, and registers in locals*, below).
- **The cost is compiling, and loading is cheap.** clang `-O2` took 52 CPU-seconds for a framework's worth of code
  (234,000 instructions, about 4,500 a CPU-second, natively), 14 s on four cores; the lift itself 1.5 s. V8 then
  compiles the 5.3 MB module in 25 ms with Liftoff, 0.6 s with TurboFan on four threads. So only hot code is worth
  lifting, in the background, and the module is worth keeping in the browser once compiled (*A framework's worth*,
  below).
- **A lift in a big program costs what its hot code costs.** Lifting 16 hot chunks of a 1,500-function program
  took 1.9 to 2.8 s, most of it for the rest of the program; with only those chunks in the module and the lifter's
  analysis of the program done once at the start, 0.83 to 0.95 s. A function with 2,000 calls had made clang take
  162 s for wasm; now 3 s, with lifted code as fast as before (*A lift in a framework-sized program*, below).
- **Code that is wide rather than hot is for the JIT.** A frame that enters 2,000 functions a few times each ran
  about as fast lifted as in the JIT once V8 had compiled it (about 7 ms), after a minute of four cores' compiling.
  A kept module made its first frame 67 ms instead of 137 to 176 (*A frame that is wide, not hot*, below).
- **A framework's lifted code can serve the next app.** iOS maps its frameworks at the same addresses in every app
  of a boot, so a module lifted from one app's hot framework code is right for the next one with the same bytes. A
  second program loaded the first one's module in about 4 to 6 ms before its first run, with the same checksums.
  With message sends as the framework, its frames ran lifted from the second, 2.1 to 2.2 ms against about 9 in the
  JIT, with no profile, lift or compile of its own; on light code that lifts little faster, the gain was small
  (*A framework's lifted code for the next app*, below).
- **One `objc_msgSend` for many classes needs its callers lifted.** A frame that sends to 512 classes from 512
  call sites, all through `objc_msgSend`'s one indirect branch, is entered once a frame and so never hot by the JIT's
  counts; once `objc_msgSend` was lifted, each of its 102,400 sends crossed from the JIT and back, and the frame ran
  slower (about 10 ms) than in the JIT (6 to 7). Counting the return address of each entry into lifted code and
  lifting the code that keeps crossing made it 3.5 to 3.7 ms, and 2.3 to 2.4 once the JIT, not the lifted code,
  resumes a function after a call that went wrong. Counting each call as work lifts the frame in the first tier-up,
  so no frame runs slower than in the JIT in between (5.4 to 5.5 ms); a clang flag that keeps one optimization off
  made that lift 1.4 s instead of 4.8 (*One objc_msgSend, 512 classes*, below).
- **That leaves lifted frames within 1.3 to 2.2 times C compiled straight to wasm.** a64mega's frames and the sends
  to 512 classes, 6 to 7 ms in the JIT, ran in 1.0 to 2.7 ms after the second lift, against 0.73 to 1.8 for the same C
  compiled for wasm (*Against C compiled straight to wasm*, below).
- **And with thousands of classes.** With 2,048 classes behind `objc_msgSend`, the compares for each method ran
  slower than a lookup: a site with more than 1,000 targets now finds them in a bigger cache, and with clang's SLP
  vectorizer off the first lift of a frame of 2,048 calls compiles in 6.6 s instead of 18 to 22. Frames 26 to 30 ms
  against 43 to 51 in the JIT and 10.8 in C (*Thousands of classes*, below).
- **And an inline cache at each call site beats C straight to wasm.** With the method each send site went to (a
  profile by return address), the lift copies `objc_msgSend`'s lookup into the site and calls that method directly
  when the lookup finds it: a frame of 512 sends ran in 1.2 to 1.5 ms against 2.4 to 4.5 without, and from the running
  program (`IC=1`) 0.9 to 1.5 ms against 2.5 to 3.0 after the second lift (the JIT: 5.2 to 8.7); with 1,024 classes,
  2.2 to 6.6 ms against 7.5 to 9.5, under C's 4.8; with 2,048 classes, 10.3 to 14.5 ms against 28 to 29, and the JIT's
  48. The lower figures are from runs of 1,500 to 3,000 frames: V8 takes seconds to optimize a big frame after it
  loads (5 to 10 s at 2,048 classes), and runs of 300 caught it unoptimized, at 2,048 slower than without the caches.
  It costs compile time (11 to 14 s for the second lift, not 2 to 3; 32 s, not 18 to 21, at 2,048), so it is off
  unless asked for (*Inline caches at the call sites*, below).
- **The JIT makes the lifted code simpler.** A lifted function had to be enterable again after each of its calls (for
  a call that does not come back where it was made from), which made every loop with a call in it a loop with many
  entries; with a JIT beside it, the JIT can run the rest of the function in that rare case instead. Lifted loops
  with calls then ran 10 to 20% faster (a64mega's frames) and the frame with 512 calls compiled in 2.6 s instead of 7
  (`LIFTER_A64_NORET`, on in the live tier-up). It needs a JIT that can start in the middle of a function, as a JIT
  of blocks does; the stand-in here could not, and no workload here made that call.
- **Float in wasm can be nearly twice as fast** where the browser fuses multiply-adds: wasm's relaxed SIMD
  `relaxed_madd` is one fused instruction in V8 on x86 with FMA3 and on arm64, so `A64_WASM_RELAXED_FMA` (branch
  `a64-relaxed-fma`) makes AArch64's `fmadd` and `fmla` one instruction there instead of a call to an exact `fmaf`:
  the float transform 280 to 155 ms, the same checksum. Where relaxed SIMD does not fuse (or is missing: Safari),
  the results would differ in the last bit, so a page has to test it first (`tests/a64fma/probe.c`).
- **Big copies by the host**: `LIFTER_A64_HLE` (branch `a64-hle`) leaves memcpy, memmove, memset and bzero to the
  host, one `memory.copy` or `memory.fill` in wasm: copies and fills 2 times faster than lifted.

## What was measured

Native, ms, the least of 3 runs (`tools/aotjit/run.sh`; the checksums are the host build's on every column):

| workload | host build | JIT alone | mix | all lifted | all lifted, with the JIT's targets |
|---|---|---|---|---|---|
| fib | 4.9 | 451 | 24.7 | 25.2 | 24.8 |
| fnv | 112 | 465 | 127 | 117 | 109 |
| sort | 345 | 3,879 | 489 | 514 | 498 |
| float | 33.5 | 2,082 | 209 | 180 | 207 |
| gather | 154 | 1,110 | 154 | 122 | 152 |
| objc | 55.1 | 1,406 | 150 | 132 | 149 |
| virt | 72.7 | 1,244 | 204 | 198 | 209 |

Natively the JIT's targets change little: a call is cheap there. In wasm they are the largest gain (below). Runs on
this VM move by 10 to 20 % between sets, so read the columns of one table against each other.

The mix lifted 14 of the 16 functions: in each workload the fewest that cover 95 % of its instructions, and every
function entered 10,000 times or more. That second rule matters: with the first alone, a two-instruction method
called 20 million times stayed in the JIT, and the message sends took 21 s, because each crossing between the JIT
and lifted code costs more than the method.

In wasm, Node, median of 7 (`tools/perf/a64/ab.sh`), ms. Three runs of it, each with main beside: the first four
columns from the first; the targets from the second (main there: fib 30.7, objc 335, virt 565); both with LTO
from the third:

| workload | the C straight to wasm | main | this branch | with the JIT's targets | both with LTO: main | this branch, targets |
|---|---|---|---|---|---|---|
| fib | 4.5 | 31.8 | 30.7 | 28.4 | 30.0 | 23.8 |
| fnv | 137 | 137 | 133 | | | |
| sort | 399 | 561 | 569 | | | |
| float | 54.6 | 285 | 287 | | | |
| gather | 204 | 173 | 172 | | | |
| objc | 83.1 | 350 | 321 | 199 | 262 | 147 |
| virt | 148 | 556 | 414 | 272 | 369 | 251 |

The three changes to the C the AArch64 front end writes:

- **A return is bit 0 of the result.** A chunk's function returned the next address and set a global, `A_RET`, on
  `ret`; now `ret` returns the address with bit 0 set (code is 4-aligned), and `a_finish` loops while it is clear.
  One global store and load less a call.
- **The lookup of an indirect call's target is inline.** `a_chunk`'s cache hit is a `static inline` function in
  the header; the binary search behind it stays in the main file. Virtual calls 26 % faster in wasm.
- **`LIFTER_A64_TARGETS`**: a file of lines `<site> <target>...` (hex), a JIT's profile. A `blr` at a listed site
  compares the register with each target and calls that target's function directly; a `br` returns that
  function's result (the jump leaves this chunk). Any other address goes the usual way, so a wrong or old profile
  costs a compare, never a wrong result.

`tools/multiisa/a2c/a2c.py` writes the same C as before for the first two (checked byte for byte on the
benchmark), and has not got the options. `tests/run.sh a64insn` passes.

Tried and dropped: wasm tail calls for a branch out of a chunk (`musttail`; no change), `fmaf` inline with only its
common case (slower in V8, the function's size), `restrict` on guest memory (no change: clang already tells the
guest's memory from the registers), `-msimd128` (no clear change).

## The overnight branches

Each is one commit or a few on top of the last, each with a test in `tests/run.sh`, none merged. In wasm, Node 24 on
the x86 VM, median of 5 to 11, ms; all checksums the host build's:

- **`a64-fma-test`**: `tests/a64fma`, 2 million single-precision fused multiply-adds (edge cases and random) run
  in wasm against a64.h's `FMAS` built for this machine. It finds an unfused build (22,232 of 2 million differ).
- **`a64-relaxed-fma`**: `A64_WASM_RELAXED_FMA` (needs `-msimd128 -mrelaxed-simd`): `FMAS` and `FMAD` through
  `relaxed_madd`. 2 million cases each in single and double the same as the exact build's in Node 22 and 24, and
  100 million random single-precision ones. Float 280 to 155, fnv 134 to 117, the rest the same. Off, the
  compiled code is as before.
- **`a64-hle`**: `LIFTER_A64_HLE=<file>`, `fixtures/a64copy` (ldp/stp loops of q registers, as
  libsystem_platform's): 62.6 lifted, 42.1 with `-msimd128`, 30.5 with the host's `memory.copy` and `memory.fill`
  (152.8 without `-mbulk-memory`).
- **`a64-flags`**: `LIFTER_A64_FLAGS=abi`, N, Z, C and V in each chunk's locals (the AAPCS64 does not keep them
  across calls). Natively fib 27 to 24, objc 177 to 163, virt 257 to 209; in V8 mixed (fib 36 to 32, virt 424 to
  405, sort 578 to 597, objc with the JIT's targets and LTO 155 to 187), so off unless asked for.
- **`a64-xregs`**: `LIFTER_A64_XREGS=scalar`, x0-x30 as 32 globals of their own instead of the array `X`, so clang
  need not fear that a store to one register changes another. In V8 fib 35.7 to 31.4, the rest within 5 %; with the
  targets and LTO, sort and objc move by up to 10 % either way between builds that differ only in where the 32 are
  defined, so read that as noise. Natively slower (fib 26.5 to 32.2: each global's address is loaded first), so off
  unless asked for.
- **`a64-jit-baseline`**: `tools/aotjit/a2w.py` and `vsjit.sh` (*Against a JIT that writes wasm*, below).
- **`a64-hybrid`**: `tools/aotjit/hybrid.sh`, a2w.py's code and pisco's lifted code in one wasm process (*Both in
  one wasm process*, below); `tests/a64hyb`.
- **`a64-live`**: `tools/aotjit/live.sh`, the tier-up from a2w.py to pisco while the program runs, on the JIT's own
  profile (*Tiering up while it runs*, below), with up to 64 call targets a site (*Many targets a site*, and
  `fixtures/a64mega`); `A_FIXED` in `rt/linux-a64/a64.h`; `tests/a64live`.
- **`a64-interp`**: `fixtures/a64interp`, a bytecode interpreter's switch through the live tier-up; a2w.py's jump
  tables; `LIFTER_A64_LOCALS=1`, the registers of a chunk that calls nothing in locals (*An interpreter's switch, and
  registers in locals*, below). Off with `LIFTER_A64_XREGS`, which keeps them as scalars already.
  `tools/aotjit/compilecost.sh`, what a framework's worth costs to lift, compile and load (*A framework's worth*).
- **`a64-retier`**: `live.mjs`'s second lift of what the lifted code still calls the JIT for (*A second lift for what
  still goes back to the JIT*, below).
- **`a64-cache`**: `live.mjs`'s `CACHE`, the lifted module kept for the next start (*Keeping the lifted module for
  the next start*, below).
- **`a64-fastlift`**: `live-lift.sh` compiling each file on a core of its own, and `live.mjs`'s `QUICK`, a quick
  lift with no LTO before the optimized one (*A quick lift first, an optimized one after*, below).
- **`a64-wide`**: a lift of a few chunks of a big program without the rest of it (`LIFTER_A64_NOSEGS`, no stubs),
  and the lifter's analysis done once at the start (`LIFTER_A64_SERVE`); `bigprog.py`'s wide frame (*A lift in a
  framework-sized program*, below).
- **`a64-bigfn`** (on `a64-wide`): a call that does not come back where it was made from returns instead of jumping
  to the dispatch switch, so that clang compiles a function with 2,000 calls for wasm in seconds (*A function with
  2,000 calls*, below).
- **`a64-shared`** (on `a64-bigfn`, with *Running it*): a framework's hot code lifted into a module of its own and
  kept for the next program that maps the same bytes at the same addresses (*A framework's lifted code for the next
  app*, below).
- **`a64-cross`** (on `a64-shared`): `live-glue.c` counts the return address of each entry into lifted code, the
  re-tier lifts the code that keeps crossing, a re-tier of more than `LTOMAX` chunks has no LTO, and
  `LIFTER_A64_NORET` leaves a function's re-entry after a call to the JIT (*One objc_msgSend, 512 classes*, below).

The relaxed fused multiply-add with the JIT's call targets and LTO, against main (median of 7; the benchmark has no
big copies, and the flags are left off):

| workload | the C straight to wasm | main | relaxed FMA, targets, LTO |
|---|---|---|---|
| fib | 4.4 | 33 | 31 |
| fnv | 128 | 134 | 109 |
| sort | 393 | 557 | 581 |
| float | 52 | 292 | 162 |
| gather | 207 | 176 | 193 |
| objc | 84 | 351 | 154 |
| virt | 149 | 574 | 260 |

Tried and dropped tonight, each with the same checksums: the registers as a chunk's locals with stores before calls
(sort 551 to 544, noise); the flags as locals with saves around calls (objc 342 to 400); an exact fused multiply-add
from the double product and a check of the halfway case, in one lane (457, slower than the call) and four (290 to
395); `fmla` as an f32x4 fused multiply-add with the NaN check (213) and without (143, but not exact); `-O1` and
`-Os` (float 485 and 571); V8's `--wasm-inlining-call-indirect` and `--wasm-deopt` (no change). Compiling: clang
`-O2` about 1,750 instructions a second, `-O1` 27 % faster; the lifter 20 ms for the benchmark; V8 compiles the
lifted module in under 1 ms.

## Against a JIT that writes wasm

The table above sets pisco against QEMU's TCG, natively. The demo's JIT writes wasm, which V8 then optimizes, so
`tools/aotjit/a2w.py` stands in for it: each guest function translated on its own into one wasm function, as a
JIT sees it, with a compare fused into the branch after it, forward branches as `br` and backward ones through a
`br_table` loop. Three variants: the guest registers in wasm locals (stored round every call and loaded again),
in memory at every use (a block JIT's way), and in locals with the call targets the profile saw called directly
(an inline cache). It translates the integer workloads only, not float's NEON arithmetic. `tools/aotjit/vsjit.sh 7`,
Node, median of 7, ms (the checksums the same on every column; `tests/run.sh a64a2w` checks them):

| workload | the C straight to wasm | JIT, registers in memory | JIT, in locals | JIT, locals and targets | pisco | pisco, targets and LTO |
|---|---|---|---|---|---|---|
| fib | 10.0 | 37.5 | 29.6 | 29.7 | 35.2 | 30.5 |
| fnv | 129 | 190 | 150 | 148 | 109 | 109 |
| sort | 389 | 800 | 596 | 595 | 571 | 579 |
| gather | 174 | 190 | 189 | 192 | 172 | 171 |
| objc | 95.7 | 297 | 389 | 384 | 316 | 154 |
| virt | 160 | 339 | 634 | 637 | 402 | 191 |

V8 does well with simple code in a loop: fib, sort and gather are within 5 % of pisco's (sort is pisco's own
weakness: 1.5 times the straight C). The gap is in calls. Keeping registers in locals costs a store and a load of
each round every call, so the memory variant is the faster one there; neither inlines across guest functions, and
pisco's lift, with the targets and LTO, lets clang do that: message sends 1.9 times and virtual calls 1.8 times the
best variant's speed. Between two sets of these runs the JIT's message sends moved from 297 to 493 ms (in memory)
and 384 to 521 (in locals); pisco's from 154 to 157.

So a JIT that writes wasm should stay the first tier, and it is good enough for loops; what pisco adds is the
second tier for call-heavy code, and the profile it needs (which functions, and where each `blr` and `br` goes) is
the same one the JIT keeps for its own inline caches.

## Both in one wasm process

`tools/aotjit/hybrid.sh` runs the two together the way a browser would: a2w.py translates every function, pisco
lifts the hot chunks only (`LIFTER_A64_JIT=1 LIFTER_A64_ONLY`, with the profile's call targets and `-flto`), and the
two modules share one memory. The lifted module owns the memory and the registers; the translator's module
(`a2w.py` with `HYBRID`) uses its guest memory and its `X`, `SP` and vector registers, calls a hot function through
that chunk's own export, and is called back through a slot in the lifted module's table (`tools/aotjit/hy.c`,
`hyb.mjs`). Both ways are wasm to wasm, with no JavaScript between. Node, median of 7, ms; the hot chunks from
`tools/aotjit/run.sh`'s profile; the checksums the same on every column (`tests/run.sh a64hyb` checks four hot sets):

| workload | translator alone | everything lifted (targets, LTO) | the mix |
|---|---|---|---|
| fib | 29.6 | 30.5 | 30.4 |
| fnv | 146 | 109 | 108 |
| sort | 560 | 579 | 573 |
| gather | 189 | 171 | 168 |
| objc | 520 | 153 | 154 |
| virt | 683 | 189 | 188 |

Three things showed up on the way there:

- **The flags stay each module's own.** With the lifted module's N, Z, C and V exported for the translator to use,
  the lifted code was a quarter to a half slower (objc 159 to 200 ms, virt 190 to 279): exported, they escape, and
  clang has to keep every flag store that LTO otherwise drops. The two modules meet only at calls and returns, where
  the AAPCS64 keeps no flags, so nothing needs them shared. The registers in `X` cost nothing exported.
- **The hot set has to take the loop with what it calls.** With only `msg` and `objc_msgSend` lifted (a system
  library lifted, the app's code in the translator), each message send crosses twice, and message sends were no
  faster than the translator alone (474 against 384 to 520 ms; virtual calls 670 against 671). With the hot set
  by function rather than by pisco's chunk, objc's and virt's loops stayed in the translator and the mix took 2.3
  and 3.8 times as long as everything lifted (357 and 707 ms); by chunk, as now, the same.
- **A crossing costs about a call.** The first version went through `a_run`'s lookup each time and made virtual
  calls 2 times slower than the translator alone; a direct export a chunk (`h_<hex>`) brought it to the same.

## Tiering up while it runs

`tools/aotjit/live.sh` does what a browser would do with no profile made beforehand. Each workload starts in the
translator alone (`a2w.py` with `LIVE=1`), which keeps its own profile in memory: a count a function of its entries
and backward branches, and the first four targets of each `blr` and `br`. After the first run `live.mjs` takes the
functions entered or looped 10,000 times or more, lifts their chunks with the targets the translator saw
(`live-lift.sh`), and instantiates the module on the running process's memory and table. Each translated function
looks at a word of its own at its entry; for a hot one that word is now the table slot of its chunk's export, and
it calls that instead. Nothing restarts and nothing is rebuilt but the lifted module.

The lifted module is not position-independent: it is linked at a fixed place in the shared memory and table, and it
finds the guest's memory where the translator keeps it, as a constant (`A_FIXED` in `rt/linux-a64/a64.h`; the
default build is the same as before, byte for byte). Its registers are its own symbols, copied in from the
translator's at each lifted chunk's entry and back at its return, and around each call back into the translator
(`tools/aotjit/live-glue.c`). Node, ms, one run of each; the checksums the same on every run (`tests/run.sh
a64live` checks that, and that the tiered functions leave the translator):

| workload | run 1 (translator, counting) | lift, compile and load | run 2 | runs 3 to 8, median | everything lifted, from the table above |
|---|---|---|---|---|---|
| fib | 33.4 | 232 | 26.4 | 23.9 | 30.5 |
| fnv | 274 | 464 | 172 | 120 | 109 |
| sort | 898 | 455 | 701 | 631 | 579 |
| gather | 214 | 481 | 170 | 176 | 171 |
| objc | 776 | 340 | 211 | 182 | 153 |
| virt | 1030 | 294 | 393 | 210 | 189 |

The machine is noisy: from one such run to the next, objc's steady runs were 135 to 185 ms and virt's 160 to 210.
Two versions before this one were slower, both for want of knowing what can alias what:

- **A position-independent module**, as Emscripten's dynamic linking makes, ran about half as fast: every access to
  a register went through the GOT.
- **The registers at the translator's fixed addresses too**, as constants, cost a quarter to two fifths: with
  everything lifted and nothing else changed, virt 185 to 247 ms, objc 153 to 189, fnv 109 to 153 (median of 9).
  Two pointers made from integers can be anywhere, so clang could no longer tell a guest store from a register's and
  reloaded the registers after each one. A symbol of the module's own that it copies in and out cannot be the
  guest's memory, and a crossing is a call or a return, rare once the loops are lifted.

Lifting and compiling is the lifter and clang run natively from Node; loading the module took about 1 ms each
time. Three things to know:

- **Counting costs while it counts.** The translator with the counters took up to 1.9 times as long as without them
  (fnv 274 against 146 ms, sort 898 against 560; fib was no slower). The code that stays translated keeps counting
  after the tier-up; a translator would stop counting a function once it is hot, or translate it again without the
  counters.
- **Run 2 is still warming up.** V8 compiles the new module with its baseline compiler first and optimizes it a
  moment later; virt's second run took 393 ms and the ones after it about 210.
- **The JIT's targets matter here too.** Lifted without them, objc's steady runs took about 309 ms instead of 180.
  The targets the translator saw were the ones Unicorn's profile found.

## Many targets a site

The benchmark's send and virtual call sites see four targets at most; `objc_msgSend`'s `br x17` in an app sees as
many as there are methods. `fixtures/a64mega` has one send site and one virtual call site that see 4 or 64
targets (64 methods and 64 virtual functions, each a little different). Everything lifted against a2w.py alone,
Node, median of 5, ms:

| workload | a2w.py | lifted | lifted with all 64 targets (LTO) |
|---|---|---|---|
| sends, 4 targets | 551 | 272 | 155 |
| sends, 64 targets | 596 | 261 | 157 |
| virtual calls, 4 targets | 592 | 379 | 193 |
| virtual calls, 64 targets | 660 | 409 | 251 |

(The 64 targets for the last column came from the symbols, not from a profile.) So the lifted code stays 2.6 to 3.8
times as fast as the translator with the 64 targets known, and 1.6 to 2.3 times with none: a call to a target it
does not know goes through `a_chunk`'s cache and an indirect call, as the translator's goes through its map, and the
code around the call still gains. With the targets known, clang turns the compares into a search and inlines the
methods.

The translator's profile used to keep the first four targets a site, with a compare for each on every call. It
now keeps up to 64 (`NTARGETS`): a target goes in the first free one of four slots from its hash, so a call costs
the same however many targets the site has seen. With `tools/aotjit/live.sh` (`FIXTURE=a64mega`), median of runs 3
to 10, two rounds each, ms:

| workload | first run (translator, counting) | after the tier-up, 4 targets kept | after the tier-up, 64 kept |
|---|---|---|---|
| sends, 64 targets | 610 to 780 | 224 to 230 | 171 to 221 |
| virtual calls, 64 targets | 905 to 1030 | 410 to 420 | 295 to 309 |

The four-target workloads were the same either way, within the noise. The profile kept 56 of the 64 (a slot's four
places from the hash were taken for the rest), and `tests/run.sh a64live` checks that it keeps at least 40.

## Frames: the tier-up without a pause

A UI calls the same code once a frame, so a function is entered again and again and can switch at its next entry,
where V8 cannot switch a running loop. `fixtures/a64mega` also has a frame's worth of each workload (200,000 sends
or 500,000 virtual calls), and `FRAMES=1 tools/aotjit/live.sh` runs each 300 times: after frame 10, the lift and
clang run in another process while the frames go on in the translator (`live.mjs` with `ASYNC`, as a worker
would in a browser), and the module is loaded between two frames once it is ready. Node, ms a frame:

| workload | a2w.py alone | the translator, counting | lift and compile, frames meanwhile | after the tier-up | everything lifted, no targets |
|---|---|---|---|---|---|
| sends, 4 targets | 5.8 | 6.4 | 387 ms, 43 frames | 1.5 | 2.8 |
| sends, 64 targets | 8.3 | 6.4 | 643 ms, 76 frames | 2.5 | 3.4 |
| virtual calls, 4 targets | 5.8 | 6.5 | 409 ms, 48 frames | 1.9 | 3.7 |
| virtual calls, 64 targets | 8.3 | 7.4 | 810 ms, 73 frames | 5.3 | 4.6 |

The second and the last columns are medians of 21 with `tools/aotjit/hybrid.sh`'s `hyb.mjs` (a fresh instance
each frame), the rest medians of one `live.sh` run: frames after the first in the translator, and the last half of
those after the tier-up. No frame waited for the compiler, and loading the module took 1 to 2 ms. In frames a second
of the CPU's part, sends went from about 150 to 400 to 650, virtual calls from about 150 to 190 to 520.

The first version made frames slower after the tier-up, not faster (sends with 64 targets 6.8 to 8.7 ms, virtual
calls 7.0 to 16.7): each method ran 3,000 times a frame, under the 10,000 that made a function hot, so the methods
stayed in the translator, and every call to one from the lifted loop crossed and copied the registers both ways.
`live.mjs` now lifts the targets the hot code's call sites saw as well, however few times each was called: the
lifted code calls them directly, and clang inlines them.

### A second lift for what still goes back to the JIT

The profile keeps 56 of the 64 targets of a64mega's virtual call site, and every call to the other 8 from lifted code
crossed into the JIT and back: frames with 64 targets stayed at 5.4 ms after the tier-up. `live-glue.c` now counts
each call back into the JIT by its address, and five runs after the tier-up `live.mjs` lifts the hot chunks again
with everything the lifted code called the JIT for 1,000 times or more (`RETIER`, on by default), into a second
module that takes the first one's place, in the background as the first. Those functions are also added to the
targets of each hot call site whose profile filled up, so the lifted code calls them directly there. Node, ms a
frame, two `FRAMES=1 live.sh` runs:

| workload | in the JIT | after the tier-up | after the second lift |
|---|---|---|---|
| sends, 64 targets | 6.3 to 6.8 | 2.2 to 2.9 | 1.6 to 1.9 |
| virtual calls, 64 targets | 7.2 to 7.4 | 3.2 to 5.4 | 3.1 |

The second lift took 0.8 s, as the first, and added 6 to 8 chunks; the four-target workloads have nothing to add
and are not lifted again. An app's message send site sees many more targets than the profile's 64 slots hold, so a
tier-up in steps, each from what the last one still sent back, is the shape it would take in unkernel too.
`tests/run.sh a64live` checks that the virtual calls are lifted a second time.

### A quick lift first, an optimized one after

Most of a lift's half second is clang's optimizer and code generator on about 120 KB of C (the lift itself took 12
ms, a parse alone 65 ms). `live-lift.sh` now compiles each file on a core of its own before the link, and the code
of a chunk is no longer copied into its `h_` entry under LTO (which doubled it): 700 to 770 ms became 550 to 650 for
a64mega's 61 chunks. With no LTO at all it is 340 to 390 ms, for frames up to a fifth slower. So with `ASYNC`,
`live.mjs` lifts quickly first, with no LTO, and then always lifts again with it (the second lift above): three
tiers, the JIT, a quick lift and an optimized one. Frames left the JIT after about 40 runs instead of 60 to 80. `-Os`
compiled a third faster than `-O2` but left virtual calls slower, and one file with everything in it was no faster
than LTO; neither is used.

### Keeping the lifted module for the next start

The demo restores a saved machine to reach Home in seconds; the lifted module can be kept the same way. With
`CACHE=dir`, `live.mjs` keeps the last module it lifted (the first lift's or the second's), keyed by a hash of the
program, the JIT's module and the workload, with the chunks it holds and where its functions go in the table, as a
browser would keep it in its storage. A later start with the same key loads it before the first frame: no profile,
no lift, no compile. `FRAMES=1 live.sh 30`, Node, ms a frame:

| workload | first frame, JIT | frames until the lift is in | first frame, cached | from the second, cached |
|---|---|---|---|---|
| sends, 64 targets | 9 to 12 | 60 to 100 at about 7 | 5.9 to 6.3 | 1.9 to 2.0 |
| virtual calls, 64 targets | 16 to 27 | 60 to 100 at about 7.5 | 5.9 to 10 | 3.1 to 4.3 |

Loading the module took 2 to 2.5 ms. The first frame is V8 compiling the lifted functions as they are first called
(Liftoff, lazily). `tests/run.sh a64live` checks that a second start loads the first one's module. In unkernel the
key would be the code's own hash (a dyld shared cache's, or an app's binary), so one visit's lift serves the next.

## An interpreter's switch, and registers in locals

Much of what an app runs is a `switch`, and a script engine without its JIT (JavaScriptCore on iOS without JIT
entitlements) is one large switch run millions of times. clang compiles one to a jump table: a `br` through a
register to a block of the same function. `fixtures/a64interp` is such an interpreter (17 bytecodes; work 0 runs a
36-bytecode loop 3 million times, work 1 30,000 times, a frame's worth), and `FIXTURE=a64interp tools/aotjit/live.sh`
runs it. a2w.py follows clang's jump table now: a `br` whose register was just set to a table's base plus an entry
shifted by two goes to its block through the function's loop head, every address of such a function leading a block
(what a JIT that recovers the table would do). pisco's lift goes back to its chunk's `dispatch` switch.

The lift was 1.7 times the JIT, not more: its registers are the global `X`, and every bytecode's block loads and
stores the ones it uses, where a2w.py's are wasm locals. `LIFTER_A64_LOCALS=1` gives a chunk that calls no other code
a local copy of the registers it names (it shadows `X`), loaded at its entry and stored back before each return, so
clang keeps them in registers across the dispatch. `tools/aotjit/live-lift.sh` turns it on. Node, ms:

| work | a2w.py alone | pisco | pisco, registers in locals | tier-up, before | tier-up, after |
|---|---|---|---|---|---|
| interpreter, 3 million loops | 637 | 367 | 310 | 480 | 258 to 366 |
| interpreter, a frame | 7.3 | 3.8 | 3.2 | 5.0 | 2.5 |

The first three columns are medians of 9 with `hyb.mjs`, the last two medians of runs 3 to 8 of two `live.sh`
rounds each, without and with the locals (the first run is in the translator). Three ideas did not pay:

- **Locals in every chunk**, stored back before each call and loaded after it: objc 235 to 491 ms and virt 355 to
  534 in fixtures/a64bench, because every call moved every register the chunk names. Only chunks that call nothing
  get them; with that, fixtures/a64bench and a64mega's frames are the same within noise.
- **The flags in locals too** (the flag helpers of `a64.h` as macros): the interpreter went from 286 to 377 ms.
- **A dense dispatch**, a table of the chunk's addresses and one `br_table` in place of a switch on sparse addresses:
  no faster natively (250 and 270 ms), so not tried in wasm.

## A framework's worth

`tools/aotjit/compilecost.sh` times each step on a program the size of an app's or a framework's code
(`tools/aotjit/bigprog.py`: 2,000 functions with loops, switches and calls, 234,000 instructions at `-O2`). Natively,
on the four-core machine:

| step | time |
|---|---|
| lift (pisco) | 1.5 s; 33 files, 21 MB of C |
| clang `-O2`, every file | 14 s on four cores, 52 CPU-s |
| link (wasm-ld) | 0.06 s |
| a2w.py (Python) | 14 s |
| V8, the lifted module (5.3 MB): lazily / Liftoff / TurboFan / TurboFan on one thread | 7 ms / 25 ms / 0.6 s / 2.1 s |
| V8, a2w.py's module (7.6 MB), the same | 17 ms / 51 ms / 0.7 s / 2.2 s |

`work(1)` ran in 76 ms lifted and 93 ms translated (medians of 5, `RUN=1`). Other levels (`OPT`, measured once):
`-O1` 13.1 s on four cores (50 CPU-s) for 99 ms a run, no cheaper; `-O0` 3.1 s (12 CPU-s) but 216 ms a run, more than
twice the translator's, and a 17 MB module. clang's time is spread over its passes: in one file's report the front and
middle end took 0.68 s and the back end 0.55 s, with InstCombine (0.23 s) and instruction selection (0.33 s) the
largest; a parse alone of all 33 files took 1.35 s.

Three things follow. A lift of everything that runs is a minute of a core's time natively, more in a tab, so the lift
is for the hot set only, in a worker. Once compiled, a module loads in tens of milliseconds, so keeping it (in the
browser's storage, keyed by a hash of the code) makes the next session's tier-up immediate, the same kind of saving
as the demo's restored snapshot. And a wasm-writing JIT costs V8 about the same to compile as lifted code of the same
size, so what the tier-up buys is the C compiler's work, not V8's.

### A lift in a framework-sized program

The lifts above were of small programs. In `bigprog.py`'s program of 1,500 functions (`tools/aotjit/live.sh
FIXTURE=big`), a tier-up of 16 hot chunks failed: the lift still held a function for every other chunk of the
program, each a stub that called the JIT, with a slot in the dispatch tables and in wasm's table, and 3 MB of C that
copied the program's bytes. Its module needed more of the table than live.mjs had kept for it. Three changes fixed it
and made the lift cost what its hot code costs:

- **Only the lifted chunks.** With `LIFTER_A64_ONLY`, a call into a chunk that is not lifted now calls `a_jit`
  itself, and the dispatch tables hold the lifted chunks with `c_none` between them. Without `LIFTER_A64_ONLY` the
  output is byte for byte what it was.
- **No copy of the program** (`LIFTER_A64_NOSEGS`): its bytes are in the JIT's memory already. live.mjs keeps 1,024
  slots of the table and four a chunk for each lift, reads what the module needs from its table import, and fails
  rather than let it take another module's slots.
- **The lifter's analysis once, at the start.** Decoding every word of the program and finding its functions costs
  what the whole program does: 0.55 to 0.7 s here, most of a small lift. `LIFTER_A64_SERVE=1` does it once and then
  lifts each request in a child forked where the analysis ended; live.mjs starts it with the program (`SERVE=0` does
  not), so it runs while the first frames run in the JIT.

The 16 chunks' lift and compile, from the profile to a module: 1.9 to 2.8 s before, 1.1 to 1.5 s with the first two
changes, 0.83 to 0.95 s with the analysis done at the start (the tier-up after 800 runs; 1.35 to 1.47 s with
`SERVE=0`).

### A function with 2,000 calls

`bigprog.py N wide` adds a frame of a UI's shape: every function called directly in turn, four times over, as a UI
goes over its views. Lifting it found a function clang could hardly compile: `wide()`, with its 2,000 calls, took
clang `-O2` 162 s for wasm (6.7 s for x86-64). Each call checked that it came back to the instruction after it, and
jumped to the chunk's dispatch switch when it had not (a `longjmp`): 2,000 edges into one block, which wasm's
backend handles badly. The chunk now returns that address instead, and `a_finish` comes into it again through the
same switch, so nothing else changes: it compiles in 3 s (1.5 s for x86-64), and `fixtures/a64bench` runs as fast as
before (`tools/perf/a64/ab.sh`, 7 rounds, within noise). On this branch the return is written with
`LIFTER_A64_JIT=1`, which every live lift uses; the lift without options is main's. The default lift changes in a
pull request of its own, #357, with `tools/multiisa/a2c/a2c.py` changed to match. iOS has functions of that size: generated code, and long
methods that set up a view.

### A frame that is wide, not hot

That frame enters each of 2,000 functions a few times and none 10,000, so the tier-up above finds nothing hot. With
everything it enters lifted (`MIN=1`; 2,003 chunks, the quick lift without LTO, in the background):

| | ms a frame (medians) |
|---|---|
| in the JIT, once V8 has compiled it | 6.7 to 7.4 |
| lifted | 6.0 to 10.3 (three starts; 7.3 to 7.4 with the module kept) |
| the first frame: JIT, lifted from the kept module | 137 to 176, 67 |

The lift and compile took 55 to 57 s of four cores, with the frames going on beside it. So code that is wide rather
than hot gains nothing from the lift once V8 has compiled the JIT's code: what pisco adds is in calls through `blr`
and `br`, which this frame has none of, and in the first frames when the module is kept (V8 compiles less, and
lazily). Such code is for the JIT; a module kept from an earlier session helps its first frames, if it was lifted at
all.

### A framework's lifted code for the next app

An app spends much of its time in the frameworks (UIKit, Core Animation, `objc_msgSend`), and iOS maps them, the dyld
shared cache, at the same addresses in every app of one boot. So what one app's tier-up lifted of a framework's code
is right for the next app too, wherever its bytes are the same, and the next app need not wait for its own profile
and lift for it. `tools/aotjit/shared.sh` links `bigprog.py`'s 1,500 functions (its `lib` mode) as a framework at
8 MB into two programs of their own (`fixtures/a64shared`): `a` calls into it at `f0` and `f1`, `b` at `f1` and `f2`.
With `SHARED=dir` and `SHARED_AT` (the framework's range), `live.mjs` lifts the hot chunks in that range into a module
of its own, in the background, at a fixed place in the table and memory, and keeps it under a hash of the range's
bytes; a program whose range has the same bytes loads it before its first run.

Two things it needs. The lifter's chunks differ between programs: `f0` is a chunk in `a` and not in `b`, which never
calls it, so the module keeps the entries the program that lifted it had, with the chunk each was in, and the next
program enters it only there. And the JIT no longer counts what the shared module runs, so the program's own tier-up
takes the shared chunks with its hot code: a call from one module to another goes through the JIT, and with the
shared chunks left out of `b`'s own module its frames were slower after its tier-up (1.5 against 1.2 ms).

`b`, 40 runs, its own tier-up after the tenth, MIN=100, five starts each (ms, the medians of the five):

| | first run | runs 2 to 10 | after its tier-up |
|---|---|---|---|
| on its own | 4.8 | 1.8 | 1.2 |
| with `a`'s module (30 chunks, load 4.2 to 5.9 ms) | 4.1 | 1.8 | 1.2 |

Same checksums. The gain is small here because this code runs only about a fifth faster lifted than in the JIT, and
because `a`'s module covers `f1`'s calls and not `f2`'s: between the two, each call from the JIT to the module and
back crosses.

With message sends as the framework (`FW=mega`: `fixtures/a64mega`'s sends to 64 classes through
`fixtures/a64bench`'s `objc_msgSend`), `c` sends 200,000 messages a frame and `d` four times 50,000 with work of its
own around them. All of `d`'s hot code was in `c`'s module (67 chunks), so `d` lifted nothing (`tier-up: nothing hot
beyond the framework's module`) and ran on it from its first frame; five starts each, the medians:

| `d`, ms | first run | second | runs 2 to 10 | after the tier-up |
|---|---|---|---|---|
| on its own (its tier-up's lift and compile 0.5 s) | 12.8 | 10.4 | 9.0 | 2.1 |
| with `c`'s module (load 3.8 to 4.8 ms) | 5.9 | 2.1 | 2.2 | 2.2 |

That is the cache of *Keeping the lifted module* across apps, not only across starts of one app: an app's first
launch would find the frameworks it shares with the apps before it already lifted, and the lift and compile (0.5 s
here, a minute for a wide frame's worth) would be paid once for all of them.

### One objc_msgSend, 512 classes

`objc_msgSend` is one function with one indirect branch for every message an app sends, so its targets are as many as
the methods it reaches, and the code that calls it is everywhere. `tools/aotjit/sitesprog.py` writes 512 classes with
a method each and a frame that sends to each of them from a call site of its own, 200 times (102,400 sends a frame,
`live.sh FIXTURE=sites`). The frame is entered once a frame, so the JIT never counts it hot; it lifted
`objc_msgSend`, its compare chain and the methods, and from then on each send went from the JIT into lifted code and
back, which made the frames slower than in the JIT.

The fix counts, in each entry into lifted code (`live-glue.c`'s `live_cross`), the return address the guest left in
`x30`, in a table of 65,536 pairs at 276 MB; the re-tier (*A second lift*, above) lifts the chunks that made at least
`RETIERMIN` entries, as it lifts the targets that kept going to the JIT. The re-tier's own module does not count, as
nothing is lifted after it.

That re-tier, 515 chunks with 513 call targets at the branch, took 22 to 28 s to lift and compile with full LTO. The
frame's chunk has an entry after each of its 512 calls (a callee that does not come back through the JIT comes into
the chunk again there), and clang's WebAssembly Fix Irreducible Control Flow pass took 88% of the 6.5 s that chunk
alone takes; with LTO it all ran in one codegen unit, on one core. Compiled file by file with no LTO, it took 7 to
8 s, and the frame ran faster too. LTO stays for the small re-tiers, where it is faster (a64mega's frames: 1.5 against
1.9 ms with sends to 4 classes, 2.5 against 3.0 with 64); past `LTOMAX` chunks (256) the re-tier has none.

Frames, ms (the medians of each run; runs alternated):

| | in the JIT | after the tier-up | after the re-tier | the re-tier's lift and compile |
|---|---|---|---|---|
| before (no crossing count) | 6.9 | 11 | 9 to 10 | |
| crossings counted, full LTO (4 runs) | 6.1 to 6.6 | 10.1 to 12.9 | 4.6 to 5.3 | 22 to 28 s |
| crossings counted, no LTO (3 runs) | 6.0 to 8.7 | 10.1 to 10.2 | 3.4 to 3.5 | 7 to 8 s |
| and `LIFTER_A64_NORET` (2 runs) | 6.2 to 7.4 | 11.0 to 11.8 | 2.3 to 2.4 | 2.6 s |

Most of those 7 s were the frame's chunk alone, and most of that was the irreducible loop: the chunk could be
entered again after each of its 512 calls, so its loop had 513 entries. That entry is for a call that does not come
back where it was made from (a `longjmp`, an exception), which a function with only the lifter to run it needs. With
the JIT beside it, `LIFTER_A64_NORET=1` drops those entries, and when such a call happens the JIT runs the rest of
the function (`a_jit`), as it runs any code that is not lifted. That asks of the JIT that it can start in the
middle of a function, at the address after a call: a JIT of blocks, as QEMU's and most are, starts anywhere, while
`a2w.py`, which translates whole functions and follows the guest's calls with wasm's own, cannot run a `longjmp` at
all, lifted code or not (a fixture that tried trapped in its first run, in the JIT), so nothing here exercises that
path. A chunk with no calls keeps its old form, as it is the
kind whose registers stay in locals (with the `a_jit` fallback there too, the interpreter ran in 5 ms instead of
2.6). The lift without the option is byte for byte the same. Frames after the re-tier, ms, two runs each,
alternating:

| a64mega's frames | sends, 4 classes | sends, 64 | virtual calls, 4 targets | virtual, 64 |
|---|---|---|---|---|
| re-entered after each call | 1.4 | 1.9 | 2.6 to 2.7 | 2.9 to 3.0 |
| `LIFTER_A64_NORET` | 1.3 | 1.7 | 2.1 to 2.2 | 2.5 |

The interpreter (2.6 to 2.8 ms) and `fixtures/a64bench` through `live.sh` were the same within noise.

That left the time between the two lifts: after the first tier-up the frame stayed in the JIT and crossed into the
lifted `objc_msgSend` at each send, so the frames ran slower (9.8 to 11.5 ms) than before it (6.6 to 7.1), until
the re-tier. `a2w.py` now counts each call a function makes as work, as it counts each entry and each loop
(`CALLS`, on; `0`: off), so the frame, entered once a frame and making 512 calls, is hot with the code it calls and
goes into the first lift. That first lift then took 4.6 to 5.2 s instead of 0.3, nearly all of it clang's
WebAssembly Register Stackify pass on the frame's chunk: every load and store of a global (the registers) uses the same
`i32.const 0` as its base, MachineLICM hoists that constant out of the loops into one value with thousands of uses,
and Stackify puts a copy back at each use, shrinking the value's live interval each time, which is quadratic.
Without MachineLICM (`live-lift.sh`'s `LIVE_CG`, default `-mllvm -disable-machine-licm`) that chunk compiled in 1.3
s, the re-tier in 1.9 to 2.0 s instead of 2.7 to 2.8, and a64mega's frames, `fixtures/a64bench` and the framework of
2,000 small functions (`compilecost.sh`, no gain there) ran as fast. Frames, ms, two runs each:

| sends to 512 classes | in the JIT | after the first tier-up | after the re-tier | first lift | re-tier |
|---|---|---|---|---|---|
| calls not counted | 6.6 to 7.1 | 9.8 to 11.5 | 2.3 to 2.6 | 0.3 s | 1.9 to 2.8 s |
| calls counted, with MachineLICM | 5.0 to 5.2 | 5.4 to 5.5 | 2.4 to 2.5 | 4.8 to 4.9 s | 2.8 s |
| calls counted, without (now) | 6.4 to 6.5 | 5.4 to 5.5 | 2.5 to 2.6 | 1.4 s | 1.9 to 2.0 s |

So no frame is slower after a tier-up than before it, and the frames are at their fastest about 3.5 s after the
first lift starts.

In an app this is the case of a view's drawing code, run once a frame and calling `objc_msgSend` many times from many
places: it has to be lifted with what it calls, or every send pays for two crossings.

### Against C compiled straight to wasm

How much is left above the tier-up: `fixtures/a64mega`'s frames as C compiled straight to wasm (with `fixtures/a64bench/direct.c`'s
send in C, as `vsjit.sh` builds it), against the same frames in `live.sh` (`FRAMES=1`, 120 frames, the re-tier after
the first lift). Node, ms a frame, medians; the C module's of 50 runs in one instance:

| frame | C straight to wasm | in the JIT | after the tier-up | after the re-tier |
|---|---|---|---|---|
| sends, 4 targets | 0.73 to 0.79 | 6.1 | 1.3 | 1.0 |
| sends, 64 targets | 0.88 to 0.92 | 7.3 | 2.4 | 1.3 |
| virtual calls, 4 targets | 1.51 | 6.4 | 2.3 | 2.3 |
| virtual calls, 64 targets | 1.45 to 1.78 | 6.0 | 5.1 | 2.6 |
| sends to 512 classes (`FIXTURE=sites`) | 1.24 | 6.1 to 7.0 | 5.4 to 5.5 | 2.4 to 2.7 |

So the frames ran within 1.3 to 2.2 times C once the second lift was in, from 3 to 8 times in the JIT. The two
harnesses differ (`live.sh` puts the guest's memory back before each frame, outside the time), so the ratios are
rough. What is left is the guest's registers in memory across calls and the compare chains of the indirect branches:
a lookup by table instead of compares past 16 targets compiled faster but ran no faster, and the registers as wasm
globals of their own (`LIFTER_A64_XREGS=scalar`) gained nothing here.

### Thousands of classes

UIKit sends to thousands of methods through the one `br` of `objc_msgSend`. The same frame with 1,024 and 2,048
classes (`FIXTURE=sites CLASSES=n`, 600 frames) showed two limits. With 2,049 targets, the compares the lift makes
for each target the JIT saw ran slower than a lookup, and the frames after the re-tier were no faster than in the
JIT (42 to 58 ms against 43 to 51). The first lift, a frame of 2,048 calls, took 18 to 22 s to compile, 11 s of it
in clang's SLP vectorizer. Now a site with more than 1,000 targets gets no compares (`LIFTER_A64_MAXT`, 1000 in
`live.mjs`): the lifted code finds the target in its cache of chunks, which with a JIT is 16,384 entries with a
multiplicative hash instead of 1,024 by the address's low bits. And `live-lift.sh` turns the SLP vectorizer off
(`LIVE_CG`), with frames as fast. With 513 targets the compares stay: they ran faster than the lookup there (2.4 to 2.5
ms against 3.2 to 3.4). Node, ms a frame, one run each:

| classes | C straight to wasm | in the JIT | after the re-tier, before | after the re-tier, now | first lift, before / now | re-tier, before / now |
|---|---|---|---|---|---|---|
| 512 | 1.17 to 1.24 | 6.4 to 7.6 | 2.4 to 2.7 | 2.4 to 2.5 | 1.4 to 1.6 s / 1.3 to 1.4 s | 1.9 to 2.5 s / 2.1 s |
| 1,024 | 4.82 | 14.4 to 17.9 | 9.4 | 8.4 | 4.1 to 4.4 s / 1.9 s | 4.5 to 5.2 s / 2.3 s |
| 2,048 | 10.8 | 42.8 to 50.7 | 42.4 to 58.1 | 26.6 to 30.2 | 18 to 22 s / 6.6 to 6.7 s | 19 to 22 s / 8.5 s |

The per-send cost of C rises with the classes too (11 to 26 ns: 2,048 classes' caches and objects no longer fit the
CPU's caches), and the lifted frames stay within 1.7 to 2.8 times it, the JIT's at 3 to 6.5.

### Inline caches at the call sites

Each of those 512 sends goes through `objc_msgSend`'s one `br`, which sees every method, but each call site sees
one. A JIT's inline cache keys the target by the site; the lifter can do the same given the method each site's send
went to, by its return address. `LIFTER_A64_IC=<file>` takes lines of a return address and a target: at such a `bl`
the lift copies the callee's code in, up to its `br` (loads and register arithmetic on the copy's own registers and
flags, a `br` with one known target checked and followed, as the stub's into `objc_msgSend`, and each conditional
branch kept on the way to the last `br`), checks that the `br` goes to the predicted method, and calls it directly,
where clang can inline it. When the run leaves that way, or the method is another, nothing it did is kept (it only
read memory) and the call goes the usual way. `tests/a64ic` checks it on 512 sites, two of them predicted wrong, with
the checksum of C compiled straight to wasm.

The profile comes from the first lift: with `live.mjs`'s `IC=1`, its code keeps, at each `br` with two or more
targets, the target it took by `x30` (`LIFTER_A64_ICPROF`, 32,768 slots), and the second lift gets every site whose
`br` saw one method, with LTO, so that the methods, in other files, can be inlined. A chunk with more than 512 such
sites (`LIFTER_A64_ICIN`) gets a small function a site instead: in the caller, clang took 30 s instead of 6 on a
frame of 1,024 (SROA and WebAssembly's irreducible control flow pass, which grow with the frame's blocks). Node, ms a
frame:

| | 512 classes | 1,024 classes | 2,048 classes |
|---|---|---|---|
| C straight to wasm | 0.76 to 1.24 | 1.5 to 4.8 | 10.8 |
| lifted from a file (`tests/a64ic`), without / with | 2.4 to 4.5 / 1.2 to 1.5 | 11.3 to 15.0 / 3.0 to 3.6 (an earlier version, in the caller) | |
| after the second lift, without / `IC=1` | 2.5 to 3.0 / 0.9 to 1.5 (the JIT: 5.2 to 8.7) | 7.5 to 9.5 / 2.2 to 6.6 (2.9 in the caller, an earlier version; the JIT: 11 to 20) | 28 to 29 / 10.3 to 14.5 (the JIT: 48, over 1,300 runs) |
| that second lift's compile, without / `IC=1` | 2.1 to 2.8 s / 11.1 to 11.8 s | 2.4 to 7.6 s / 11.3 to 14.2 s (36 s in the caller) | 18 to 21 s / 32 s |

The first lift's code, which keeps the profile, ran as fast (5.6 against 5.7 ms). At 2,048 classes the frame is one
wasm function with 2,048 copies of the lookup, and V8 takes 5 to 10 s to optimize it after it loads: runs of 300
frames (`live.sh 300 10`) measured it before that and showed the caches slower (35 to 46 ms against 27 to 35), runs of
1,500 (`live.sh 1500 10`) 10.3 to 14.5 ms against 28 to 29. Loaded on its own and timed for a minute, that frame ran
23 ms for the first 5 s and 6.3 ms after, against 24 ms without the caches and 6 to 10 ms for C straight to wasm; with
V8's baseline compiler off (`--no-liftoff`), 7.2 ms from the start. The same caches written in C (a check of the
class, or the copied lookup, before a direct call) ran 1.2 and 1.7 ms against C's 5.1 there, so most of what remains
is the lift's. The compile is the cost everywhere, so `IC` is off unless set. A hand-made version of the same, with
the lookup in the frame itself, ran in 0.82 to 1.04 ms against C's 1.05 to 1.26: C pays for the lookup at every send,
the cache only for its check.

## Running it

Needs clang 18 with its AArch64 and wasm32 targets, ld.lld, wasm-ld, Node 22 or later, python3 with capstone (and
Unicorn 2.1.4 for `tools/aotjit/run.sh`), and the lifter built (`cargo build --release --bin lifter`; `LIFTER` names
another). Nothing here fetches or runs Apple's code.

| command | what it shows |
|---|---|
| `tests/a64live/run.sh` | every part below, checked, in about a minute |
| `FRAMES=1 KS=5 tools/aotjit/live.sh` | a64mega's frames (sends, 64 targets): the JIT, the quick lift in the background, the optimized second lift; the medians of each |
| `FRAMES=1 KS=7 tools/aotjit/live.sh` | the same with virtual calls, where the second lift adds the targets the profile had no room for |
| `CACHE=/tmp/c FRAMES=1 KS=5 tools/aotjit/live.sh 40 10`, twice | the second start loads the first one's module before its first frame |
| `FIXTURE=a64interp KS=1 tools/aotjit/live.sh 3 1` | a bytecode interpreter's switch, tiered up |
| `FIXTURE=big MIN=100 tools/aotjit/live.sh 820 800` | 16 hot chunks of a 2,000-function program, with the lifter's analysis done at the start (`SERVE=0`: without) |
| `FIXTURE=big KS=2 MIN=1 ASYNC=1 QUIET=1 RETIER=0 tools/aotjit/live.sh 300 10` | the wide frame, everything it enters lifted (about a minute of four cores) |
| `FIXTURE=sites ASYNC=1 QUIET=1 tools/aotjit/live.sh 200 10` | a frame of sends to 512 classes through one `objc_msgSend`, lifted with what it calls (`CLASSES` sets the count) |
| `IC=1 LTOMAX=4000 FIXTURE=sites ASYNC=1 QUIET=1 tools/aotjit/live.sh 300 10` | the same with inline caches at the send sites, from the first lift's profile |
| `tests/a64ic/run.sh` | inline caches from a file, against the lift without them and C straight to wasm |
| `tools/aotjit/shared.sh 40 10` (`FW=mega`) | a framework lifted in one program and loaded by the next, against that program on its own (message sends as the framework) |
| `tools/aotjit/compilecost.sh` (`RUN=1`) | what a framework's worth costs to lift, compile and load |
| `tools/perf/a64/ab.sh <lifter> <lifter>` | `fixtures/a64bench` lifted by two lifters, timed |

`live.mjs`'s knobs, as environment variables: `MIN` (entries in a run that make a function hot, 10,000), `NTARGETS`
(targets a site, 64), `ASYNC` (lift in the background; on with `FRAMES`), `QUICK` (a first lift without LTO; on with
`ASYNC`), `RETIER` and `RETIERMIN` (the second lift, and the calls into the JIT that make a target worth it, 1,000),
`LTOMAX` (the re-tier's size past which it has no LTO, 256 chunks), `CACHE` (a directory for the kept module), `SERVE` (the lifter started with the program; on), and `live-lift.sh`'s
`LIVE_LTO`, `LIVE_OPT` and `LIVE_CG` (clang's code generation flags, `-mllvm -disable-machine-licm -mllvm -vectorize-slp=false`); `LIFTER_A64_MAXT` (the most targets a site gets compares for, 1000; empty: no limit); `IC` (inline caches at call sites from the first lift's profile, `1`; off) and `LTOMAXIC` (the second lift's size past which it has no LTO with them, 4096 chunks); `a2w.py`'s `CALLS` (each call counts as work; on); the lifter's `LIFTER_A64_NORET` (on; `0`: off); `SHARED` and `SHARED_AT` (the framework's module, above). `OUT` keeps `live.sh`'s files.

## How the two would work together in unkernel

1. **kwemu's JIT stays the first tier.** It runs every instruction of iOS from the start, as now.
2. **It keeps a profile**: instructions or blocks a function, entries a function, and the targets of each `blr` and
   `br` (objc_msgSend's `br x17` most of all). `tools/aotjit/jit.c` does it with Unicorn's hooks; in kwemu it is a
   counter in the code it emits.
3. **pisco lifts the hot functions in the visitor's tab**: the lifter (Rust, which builds for wasm) and clang in
   wasm (`tools/build-clang-wasm.sh`), in a worker, at the background's pace; the module kept in the browser's
   storage, keyed by a hash of the code it came from. iOS's code never leaves the visitor's machine and is never
   hosted; a profile is a list of addresses.
4. **The hand-off is a function's entry.** kwemu checks a table when it enters a function (as tabc-pisco's
   `kw_run` hook and the multiisa demo's `kwaot` do for a whole program); lifted code that reaches code it has not
   got calls back into the JIT (`a_jit`, here Unicorn) until that function returns. `tools/aotjit/hybrid.sh` does
   this in wasm, with a2w.py as the JIT: what a lifted module exports and imports is there, and
   `tools/aotjit/live.sh` does it while the program runs, from the JIT's own counters.

What the lifter needs for that, and has not got: a lift from a range of memory or a Mach-O image (the dyld shared
cache's) instead of an ELF; the registers in kwemu's CPU structure instead of globals, and one set a thread.

## Not measured

- **kwemu's own JIT.** `a2w.py` is a stand-in, written for this comparison; kwemu's JIT may keep registers,
  compile blocks or link them differently. Measuring it needs unkernel's npm package and wasi-sdk, which this machine has not got;
  unkernel's README says its JIT is 1.6 to 2.3 times its interpreter, and the multiisa demo's notes say pisco's
  lifted CoreMark ran about 5 times kwemu's JIT. The comparison here is with QEMU's TCG, natively.
- **iOS itself.** Nothing here ran Apple's code. How much of iOS's time is in few enough functions to lift is the
  first thing to measure in unkernel, with the profile above.
- **Compiling in the tab.** The 4,500 instructions a CPU-second are native clang; clang in wasm is slower.

## Next

- A profile in kwemu (instructions and entries a function, indirect targets), and a dump of it from a session of
  the iOS demo: the size of the hot set, and how often it changes.
- The lift from memory or a Mach-O image, and the hand-off at a function's entry in kwemu.
- Float and NEON in wasm where relaxed SIMD does not fuse: lanes kept as wasm SIMD values instead of bytes. (The
  exact fused multiply-add from the double product was tried: slower than the call, above.)
- The framework's module kept in the browser's storage (OPFS), as `SHARED` keeps it in a directory: the dyld shared
  cache is the same in every app of one iOS build, so each visitor would lift its hot code once, for all apps, and
  never send it anywhere. A cheaper crossing between the JIT and a module would make a partly covered app gain more.
- Lifting in workers: clang per function, several at once, so the second tier catches up sooner after a launch.
