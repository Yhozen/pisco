---
date: 2026-11-27
analysed:
  pisco: e59d56e9f1e6561e96729e6da9615a705bc7905b
  toolchain: wasi-sdk 34 (clang 23.1.0), rustc 1.99.1, Node 24.22.2, the 4-core x86-64 test VM
status: proof of concept (tests/regsum); not in the lifter. Second pass the same day: findings 2 and 3 corrected
stale: measured on e59d56e. The scripts are as they ran then: they call tools/build-title.sh and read title.c,
  title.env and title.wasm, which main has since renamed (build-app.sh, app.c, app.env, app.wasm), so they need
  those names changed to run again. docs/speed.md has what main did since about the same costs
---

# Register summaries: does keeping guest registers out of `Cpu` across calls pay?

## The hypothesis

An outside review of PISCO's design proposed two things, ranked in this order:

1. **Per-function register summaries**: for each lifted function, which registers it reads (live-in) and may write,
   propagated over the call graph, so a call passes and returns only those registers, as SSA values (wasm locals),
   instead of synchronising the whole `Cpu` struct. A conservative full-state path stays for what cannot be
   analysed.
2. **Lifting to LLVM IR instead of C**: more control over how the semantics are represented. The same review said
   this matters less than (1).

[status.md](../status.md) lists "register locals across calls" as a next step for speed, and
[how-it-works.md](../how-it-works.md) says the `Cpu` struct is passed as `restrict` "so clang keeps them in wasm
locals between calls". This POC measures both claims.

## What was built (`tests/regsum/`)

- `work.rs`: two call-heavy shapes, built from one file three ways: an x86-64 ELF to lift, wasm32 straight from
  rustc (what a compiler targeting wasm would write), and native.
  `fib(35)` is recursive. `loop_mix(300M)` calls a non-inlined 3-instruction helper from a loop, the shape of game
  code's small math and hash helpers.
- `summarize.py` works on the **real lifter's output** (`target/release/lifter`). For every function it can analyse
  (no `rt_call`, no helper that takes `c`, callees analysable too), it computes by fixed point over the call graph:
  - which registers it may write;
  - which registers are live at its entry;
  - which of the registers it writes its direct callers read afterwards.

  From those it emits a specialised copy `s_<addr>(args…)` that keeps registers in a local array (SROA makes them
  SSA values) and returns a struct of them. The original `f_<addr>(Cpu*)` stays for the runtime's dispatch and
  indirect calls. The *wrapped* output goes further: `f_<addr>(Cpu*)` becomes a wrapper that loads the live-in
  registers from `Cpu`, calls a copy returning everything the function may write, and stores those back, so the
  struct is touched only at the boundary. A pending `c->resume` (Linux re-entry) still takes the original body.
- `run.sh` builds every variant and checks it with `bench.mjs` against the lifted build, on fib(0..20) and mix(0..12345).
  The check covers the return value, all 16 registers after the call and the whole guest stack. It then times each
  variant, best of 5.
- `title.sh` applies the same transform to the whole `fixtures/bench` title, linked with the real runtime and run
  by `web/run-node.mjs`. Every checksum is compared with the native build.

Flags needed nothing: the lifter already keeps them in a local `Flags f` per function, and they do not cross calls.

## Results

`tests/regsum/run.sh`, in ms, best of 5 (V8 in Node 24):

| build | fib(35) | mix ×300M |
|---|---:|---:|
| native x86-64 (rustc) | 24 | 431 |
| compiled: rustc → wasm32 | 20 | 434 |
| **lifted (today)** | **107** | **876** |
| summarized, C's struct return | 85 | 873 |
| summarized, multivalue return | 39 | 873 |
| **wrapped, multivalue return** | **41** | **434** |
| lifted, callees not inlined | 107 | 1,376 |
| summarized multivalue, callees not inlined | 38 | 890 |
| wrapped multivalue, callees not inlined | 39 | 447 |

"Callees not inlined" puts `noinline` on the lifted functions only (the `add64`/`logic64` helpers still inline). It
models a callee in another of the lifter's `--split` files: `tools/build-title.sh` compiles each file separately,
without LTO.

`tests/regsum/title.sh`, the whole bench title with the runtime, best of 5. The summaries reached the three functions
of the title that have no `rt_call`: `fib`, `fnv` and `gather`.

| workload | native | lifted today | summarized | wrapped |
|---|---:|---:|---:|---:|
| calls, fib(32) | 5 | 23 | **9** | **9** |
| bytes, fnv 64 MB | 101 | 134 | 134 | 134 |
| sort, heapsort 2M | 259 | ~550–650 | ~550–650 (not analysed) | ~550–650 |
| float, 4×4 transform | 26 | 59 | 60 | 60 |
| memory, 20M random loads | 136 | 157 | 157 | 162 |

All checksums equal native's. Heapsort is noisy run to run, and its function is not one the POC analyses.

Read these with the second pass below: it corrects findings 2 and 3 and adds how V8 was running the loops.

## What this says

1. **The hypothesis holds for calls: 2.6× on recursive calls, 2× on a helper in a loop, bit-exact.** With summaries
   and multivalue returns, lifted `fib` goes from 5.4× to 2× compiled wasm. `loop_mix` reaches the speed of compiled
   wasm. In the whole title, `fib(32)` goes from 23 ms to 9 ms (native: 5 ms).
2. **Corrected. The slow `loop_mix` was the Linux resume switch, not aliasing.** The test program is a Linux ELF, so
   each function starts with `switch(c->resume){case <return address>: goto ...}`. A case is a second way into the
   loop that holds the call, and clang's loop passes skip a loop with two entries: the registers went to `c->r` on
   every iteration. Without the switch the lifted loop runs at compiled speed (434 ms). A Windows title has no such
   switch. See the second pass for what does keep registers in memory in a real title.
3. **Corrected. Multivalue return decides it, but LLVM IR does not scope it better than C.** In C a struct return
   goes through memory (107 → 85, not 39). Multivalue returns need `-Xclang -target-abi -Xclang experimental-mv`.
   A function written in LLVM IR that returns `{i64, i64, i64}` with `"target-features"="+multivalue"` is still
   lowered through memory unless the same ABI option is given: checked with wasi-sdk 34. The option is per object
   file either way. A lifted file's only outside interfaces are `void f(Cpu*)` and the `rt_*` functions, so the
   option is safe there if the file's 128-bit helper (`__multi3`) is built with it too, as `title.sh` does.
   **So summaries do not need LLVM IR.**
4. **What is left on fib** (2× compiled wasm): the pushed return address and callee-saved registers still go to
   the guest stack (kept for fidelity: unwinding and SEH read it). Also, a function has one specialisation: fib's
   returns are everything it writes, because its outside caller needs them all.

## Second pass: what else was measured

### The benchmark's loops ran in V8's baseline code

Each workload of `fixtures/bench` enters its hot function once. V8 does not replace a running wasm function with
its optimised code, so that one loop runs to its end in the baseline compiler's (Liftoff's) code. `fib` is the
exception: it is called millions of times. With `node --no-liftoff`, every function is compiled by the optimising
compiler first, which is what a function called every frame gets. `fixtures/bench`, ms:

| workload | native | lifted, default | lifted, `--no-liftoff` |
|---|---:|---:|---:|
| calls, fib(32) | 5 | 23 | 24 |
| bytes, fnv 64 MB | 103 | 134 | 106 |
| sort, heapsort 2M | 278 | 550–620 | 315–380 |
| float, 4×4 transform | 23 | 58 | 50 |
| memory, 20M random loads | 136 | 158 | 182 |

So the lifted code is at 1.0 to 1.4 times native on bytes, sort and memory once optimised, 2.2 on float and 4.6 on
calls. The tables in [memory.md](../memory.md) and [hosts.md](../hosts.md) show the default column. Sort moves
by 15 % between runs on the test VM. `tests/memcost/times.mjs` prints both columns (`NODE_FLAGS`).

### Three more ways to keep registers out of `Cpu`

`tests/regsum/run.sh`, ms (called five times, so optimised code):

| build | fib(35) | mix ×300M | mix, callee not inlined |
|---|---:|---:|---:|
| lifted (today) | 107 | 872 | 1,369 |
| split: the resume switch in a cold copy (`resume_split.py`) | 96 | 434 | 1,308 |
| locals: all 16 registers copied out and back around each call (`locals.py`) | 277 | 457 | 1,777 |
| summaries, multivalue | 40 | 872 | 889 |
| wrapped, multivalue | 41 | 434 | 447 |
| abi: callee-saved registers and rsp kept, checked at each return; multivalue | 64 | 872 | 895 |

`tests/regsum/linux.sh`: the same workloads as a Linux program (`linux-bench.rs`), with the Linux runtime,
`--no-liftoff`, ms. "helper" is `mix` in a loop, 100M times.

| build | calls | sort | helper | others |
|---|---:|---:|---:|---|
| native | 5 | 270 | 144 | |
| lifted (today) | 22 | 330–380 | 305 | |
| split | 29 | 420–460 | 145 | same |
| split, `Cpu*` declared `noescape` | 28 | 340–420 | 144 | same |
| locals | 60 | 440 | 155 | same |
| wrapped, multivalue | 11 | 330–380 | 143 | same |

- **A Linux title pays for the resume switch in every loop that holds a call clang inlines**: 2.1 times here.
  Moving the switch to a cold copy fixes it and the loop runs at native speed. It costs 60 % more lifted code
  (33 → 53 KB), and `fib` and `sort` got slower in that build, by layout and by the next point.
- **In a real title the `Cpu` pointer escapes.** A function that reaches `rt_call` or `rt_syscall` hands `c` to
  the runtime, so clang must assume a guest store can hit `c->r`. In `sort` every register write is a store to
  `Cpu` inside the loop. Declaring the pointer `noescape` on the six `rt_*` prototypes and the lifted functions
  removes the reloads but showed no gain beyond noise here.
- **Registers in locals with a full copy around calls is not a way out by itself**: loops come out clean
  (helper 155) but each call costs 32 memory operations, and `fib` is 2.7 times slower than today. The other
  recompiler studied in [memory-costs.md](memory-costs.md) is built this way, and uses summaries to shrink the
  copies. Today's `restrict` design already gets most of that from clang.
- **Keeping callee-saved registers instead of returning them is slower on V8** (64 against 40). V8 has no
  callee-saved registers, so a value live across a call is spilled and reloaded. A value that goes through the
  callee and comes back in a return register is not.
- **Summaries with multivalue returns stay the only variant that wins on calls** (2.0 to 2.7 times), and
  *wrapped* is the only one that wins or ties everywhere.

## Limits of the POC

- It works on the lifter's C text with regular expressions. It analyses only functions that never name `c` apart
  from their resume prelude and direct calls. Any `rt_call` (imports, indirect calls), x87, vectors in `X[]`, or a
  helper that reads `c->r` (`div64x`, `mul64x`) keeps a function out, along with its callers.
- Params are live-in ∪ results (no must-write set yet), so some dead arguments are passed, e.g. `rax` into `mix`.
- The `c->resume` path of the wrapper is not exercised by these tests. Exceptions (landing pads, `setjmp`) are
  not handled: such functions are not analysed.
- Two shapes and one small title. No game.

## If this goes into the lifter

In the order it probably pays:

1. Emit the summaries in `crates/lifter`, where the instructions' real uses and definitions are known (no regexes).
   Include a must-write set and keep a conservative `f_` entry for dispatch.
2. Wrap every analysed function at its outside entry (finding 2). This is the larger win for loops that call or push.
3. Build the lifted files with the multivalue ABI and give them their own `__multi3` (a Linux title also needs
   the binary128 helpers its x87 code calls). LLVM IR is not needed for this.
4. For Linux titles, give the copies no resume switch (the wrapper keeps it): that is what made *wrapped* fast on
   `loop_mix`.
5. Grow what can be analysed: `rt_call` to an import with a known summary (the runtime's C functions read few
   registers), and indirect calls with a guarded direct path.
