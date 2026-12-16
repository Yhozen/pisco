---
date: 2026-12-16
measured:
  pisco: this branch, on main at 7d99bdb with #353 (fixtures/a64bench, tools/perf/a64)
  jit: Unicorn 2.1.4 (QEMU's TCG), its C library from the unicorn Python package
  clang: 18.1.3 (Ubuntu), the AArch64, x86-64 and wasm32 targets
  node: 24.22.3
  host: the 4-core x86-64 test VM, nothing else running
status: research; tools/aotjit and the lifter options it uses (LIFTER_A64_JIT, LIFTER_A64_ONLY, LIFTER_A64_TARGETS);
  the overnight branches a64-fma-test, a64-relaxed-fma, a64-hle and a64-flags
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
- **The cost is compiling.** clang `-O2` took 0.4 s for the benchmark's 773 instructions (about 2,000 instructions
  a second, natively). So only hot code is worth lifting, in the background, and kept once compiled.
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
   got calls back into the JIT (`a_jit`, here Unicorn) until that function returns.

What the lifter needs for that, and has not got: a lift from a range of memory or a Mach-O image (the dyld shared
cache's) instead of an ELF; the registers in kwemu's CPU structure instead of globals, and one set a thread.

## Not measured

- **kwemu's own JIT.** Measuring it needs unkernel's npm package and wasi-sdk, which this machine has not got;
  unkernel's README says its JIT is 1.6 to 2.3 times its interpreter, and the multiisa demo's notes say pisco's
  lifted CoreMark ran about 5 times kwemu's JIT. The comparison here is with QEMU's TCG, natively.
- **iOS itself.** Nothing here ran Apple's code. How much of iOS's time is in few enough functions to lift is the
  first thing to measure in unkernel, with the profile above.
- **Compiling in the tab.** The 2,000 instructions a second are native clang; clang in wasm is slower.

## Next

- A profile in kwemu (instructions and entries a function, indirect targets), and a dump of it from a session of
  the iOS demo: the size of the hot set, and how often it changes.
- The lift from memory or a Mach-O image, and the hand-off at a function's entry in kwemu.
- Float and NEON in wasm where relaxed SIMD does not fuse: lanes kept as wasm SIMD values instead of bytes. (The
  exact fused multiply-add from the double product was tried: slower than the call, above.)
- A translation cache for the shared frameworks: the dyld shared cache is the same on every visitor's machine of one
  iOS build, so its hot functions' lifted modules could be compiled once a visitor and kept in the browser's storage
  (OPFS), keyed by the code's hash, never sent anywhere.
- Lifting in workers: clang per function, several at once, so the second tier catches up sooner after a launch.
