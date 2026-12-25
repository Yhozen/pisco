<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
# tools/proofs: a proof of concept in four provers

The proofs behind [docs/research/formal-verification.md](../../docs/research/formal-verification.md). Nothing here is
part of a build. The default `tests/run.sh` runs three parts, the forms on the CPU or in Unicorn with no prover
(`tests/run.sh insn`: `x86/native.sh`; `insn32`: `x86/native32.sh`; `insnseq`: `x86/seq.sh`; `insnseq32`:
`x86/seq32.sh`; `rv64insn`: `rv64/check.sh`; `a64insn`: `a64/check.sh`); `tests/run.sh proofs`
runs all of it.

```sh
tools/proofs/setup.sh            # CBMC, TLC, Lean, Rocq, Z3 and cvc5 into ~/tools/proofs (Linux x86-64)
tools/proofs/run.sh              # the four legs; a leg without its tool is skipped in one line
tools/proofs/run.sh x86          # one leg (x86 rv64 a64 lean rocq tla smt)
```

The CBMC legs (`x86/`, `rv64/`, `a64/`) keep each run's answer in `~/.cache/pisco-proofs` (`PROOFS_CACHE`; `off`
for none), by a key of what CBMC reads: `cache.py` takes the harness as CBMC preprocesses it for the unit, keeps the
functions `prove()` reaches by name and the declarations and types they name (and anything whose name it is not
sure of), numbers the lifted functions' `f_<address>` names, and hashes that with CBMC's version and the options. A
run with a known key is not run again: a change to one lifted form proves its unit again, and a change in
`rt/cpu.h` the units whose functions it touches. Proved runs and runs stopped at their limit are kept (the second
still reported as not finished; `PROOFS_RETRY=1` runs them again); a failure or an error never is. `PROOFS_FRESH=1`
audits the store: nothing is taken from it, and a kept answer a fresh run does not give fails the leg. `cache.py test`
checks what the key must see and must not (`run.sh` runs it first); `cache.py key <cbmc> <arguments>` prints the text
a unit's key hashes.

| Leg | What is proved | About | By |
|---|---|---|---|
| `x86/` | 1,525 instruction forms leave every register and flag as Intel's manual says, from every state; three that push and pop RFLAGS run on the CPU, not proved | the C `crates/lifter` writes for the instruction's bytes, with the real `rt/cpu.h` | CBMC 6.11 (a SAT solver under a C front end) |
| `rv64/` | 298 integer forms of the RV64 front end (RV64IMAC, the compressed forms at their fields' edges, loads, stores, atomics) leave every register, the next pc and memory as the RISC-V manual says, from every state; 152 floating-point forms run against it in Unicorn, not proved | the C `crates/lifter/src/rv64.rs` writes for the instruction's bytes (`lifter --rv64-one`), with the real `rt/linux-rv64/rv64.h` | CBMC 6.11; Unicorn 2.1 for the oracle |
| `a64/` | 1,403 AArch64 integer, load, store and system forms (but for the 16 indirect branches, run only) leave X0-X30, SP, NZCV, the next pc and the memory as the Arm ARM says, from every state; 1,507 floating-point, vector and SIMD&FP load and store forms run against it in Unicorn, not proved | the C `crates/lifter/src/a64.rs` writes for the instruction's word (`lifter --a64-one`), with the real `rt/linux-a64/a64.h` | CBMC 6.11; Unicorn 2.1 for the oracle |
| `lean/Pisco.lean` | `rt/cpu.h`'s flag formulas and the lifter's lazy conditions at 8, 16, 32, 64 bits; `mulhu64` is the high half of the product | a transcription of the C and the Rust | Lean 4.36: `bv_decide`, `omega`, `grind` |
| `rocq/Pisco.v` | the lazy conditions at every width at once; one formula at 8 bits; `mulhu64` | a transcription | Rocq 9.3: `lia`, `ring`, `vm_compute` |
| `tla/GpuRing.tla` | the GPU ring loses no record, keeps their order, and shows every record without a timeout's help | a model of `rt/gpu_ring.c` and `web/gpu/ring.js` | TLC 2.19 |

## The nightly

`.github/workflows/proofs.yml` runs at 02:23 UTC every night, and on a pull request that touches what the proofs
read or what the two games are built from: the runtime's core (`rt/*.c`, `rt/*.h`) and `rt/windows/`,
`rt/windows-x86/`, `bases/windows-x86/`, `crates/lifter/`, `crates/pisco/`, the two recipes, `fixtures/perf32/`,
`fixtures/bench/`, `packaging/toolchain.lock`, `tools/proofs/`, `tools/perf/` or the workflow. Until 2026-12-12 the
list stopped at `rt/cpu.h` and `rt/avx.h`, and #278's change to `rt/process.c` moved Tag's trace with no job to see
it. A change to another platform's runtime (`rt/windows-x64/`, where the Vulkan work is) does not start it.

- **prove**: `run.sh x86`, `rv64`, `a64` and `tla`, one job each. The CBMC legs' `~/.cache/pisco-proofs` is a cache per
  leg, saved by every run but a pull request's, so a run proves only what changed since the last one on `main`. On
  Sundays it is audited: `PROOFS_FRESH=1` proves every unit again, and the leg fails when an answer the store kept (a
  proof, or a run not finished) is not what CBMC gives now (`fresh-differs.txt` in the leg's artifact). Unicorn
  and `llvm-mc` are installed, so the RV64 and AArch64 forms also run in Unicorn; a leg that says `skip` fails.
- **deep**: `run.sh lean rocq`, Sundays only (Rocq is built each time).
- **fuzz** (not on pull requests): `insn` and `insn32` from 20,000 states a form, and `insnseq` and `insnseq32`
  with 2,000 functions each, all from a seed of the date, so each night runs states no night ran before (until
  2026-12-12 `insn` and `insn32` ran the same fixed states every night). The job's summary and the issue give the
  seed; `PROOFS_SEED=<yyyymmdd> PROOFS_VECTORS=20000 tests/run.sh insn insn32` and `PROOFS_SEQ_SEED=<yyyymmdd>
  PROOFS_SEQ_COUNT=2000 tests/run.sh insnseq insnseq32` run it again here. Without `PROOFS_SEED` (or with 0) the
  states are the fixed set the default steps run.
- **speed**: `tools/perf/ab.sh` for Narbacular Drop and Tag, against the pull request's base or, nightly,
  `tools/perf/baseline`. It skips in one line while `tools/perf/ab.sh` is not in the tree, and a game when DigiPen's
  download does not answer.
- **report**: a failed run (nightly or by hand) comments on the open issue titled "nightly proofs", label `nightly`,
  or opens it, with the failing jobs, the run and the seed; a green one closes it. On a pull request it prints the text.

Cold (no store), on GitHub's 4-core runner: x86 50 minutes, a64 20, rv64 15, tla 1, Rocq 9 (its build), Lean 1.

By hand: `gh workflow run proofs.yml` (`-f deep=true` adds Lean and Rocq; `-f fail=true` makes a job fail, to test
the issue). Each job's `out/proofs/` (logs, `findings.txt`) is the run's artifact.

## x86/

- `gen.py`: the one list of instruction forms. From it come the assembly, each form's statement, and the prover's
  units.
- `x86spec.h`: what Intel's manual says each instruction does, in plain C on wide integers. It is written from the
  manual, not from `rt/cpu.h`, and it is the trusted part: `native.c` runs every form's bytes on this machine's CPU
  against it.
- `x86sse.h`: the same for the vector unit (SSE, AVX), on YMM0-15 as bytes and MXCSR. For floats it writes out what
  the manual adds to IEEE arithmetic (which NaN comes out, the default NaN, MIN and MAX, DAZ, FTZ of a result tiny
  after rounding, the integer indefinite, RC; the value itself is this machine's arithmetic under `fesetround`), and
  marks RCP's and RSQRT's
  lanes as within the manual's bound only; FMA is this machine's `fma` under the same rules. The forms that use it (`vec=True` in `gen.py`, `mxcsr=` for another
  MXCSR) run on the CPU and as wasm only; they are not proved.
- `harness.c`: the statement. For all sixteen registers: the lifted C and the specification leave the same registers,
  outside the bits the manual leaves undefined, and the lifted C stops only where the CPU faults.
- `native.sh`: assembles and lifts the forms (`lift`), and runs them on the CPU against the lifted C and
  `x86spec.h` (`test`). `run.sh x86` and `tests/run.sh insn` both call it. `call.s` runs a form's bytes with the
  state's registers, YMM0-15 and MXCSR (AVX2 needed). `native show <form> <vector> [seed]` makes one of a form's
  random states again and shows what each side leaves. `PROOFS_VECTORS` (2,000) states a form, from `PROOFS_SEED`
  (unset or 0: the fixed set; `insn32` takes it too).
- `wasm.c`, `wasm.mjs`: the same lifted C built as an app's is (wasi-sdk, wasm32, `-O2 -ffreestanding`, setjmp as
  wasm exceptions, `rt/cpu.h` and `rt/avx.h` on the real `wasm_simd128.h`) and run in Node. `native runs` writes the
  states the CPU run starts from, `wasm.mjs` runs them, and `native random ... <results>` compares the results with
  the CPU's. A run is `run.h`'s record: the registers, XMM0-15, the high halves of YMM0-15 and MXCSR in and out, so
  a form on the vector unit (whose helpers are wasm SIMD and are only declared in the build for this machine) needs
  no other format.
- `prove.py`: runs CBMC on the units, then on each failed form alone for its counterexample, and runs that on the
  CPU.
- `known.txt`: the forms that fail today, with the kind of failure: none since the research page's 29 were fixed.
  The leg fails when a run's list differs, and `native.sh test` when the lifted C (built for this machine or as
  wasm) differs from the CPU in a form it does not list, or agrees with it in one it lists. The CPU test's kinds are
  `result`, `stop` and `nan` (only the bits of NaNs differ); `wasm` marks a difference of the wasm build alone,
  `either` one that comes and goes with the compiler (allowed, not asked).

Adding an instruction is one `form(...)` line in `gen.py` and, if the manual's operation is new, a function in
`x86spec.h`.

### 32-bit code and DOS programs

The same test for the lifter's 32-bit path, against this machine's CPU in 32-bit mode, with no prover
(`tests/run.sh insn32`):

- `gen32.py`: 2,110 forms of 8, 16 and 32 bits (gen.py's helpers; `rcl`, `rcr`, `loop` and `jecxz` among them), 267 of
  them x87 (one `x87(...)` line each: the control word the states start from, 0x27F, 0x07F or 0xE7F, and what ST(0) to
  ST(3) and `SLOT`, 16 bytes of the window, hold), 416 on memory: addressing modes, the integer groups on a memory
  operand, the stack (`push`, `pop`, `pushad`, `popad`, `enter`, `leave`, `call` and `ret`, the flags pushed and popped
  in 16 bits), the string instructions with DF both ways, `xchg`, `xadd`, `cmpxchg` and the `lock` forms. The last 8 are
  the flags' other bits through `popfw` and `popfd` (the upper half that `popfw` leaves, DF set and cleared, NT popped
  with bits 12 to 15, the test for an 80286) and a segment register read into a register of 32 and of 16 bits and into
  memory (GS, whose selector is 0 here as in a Windows program; the other selectors' values are the system's and are not
  checked). They come last because a form's states are told by its place: one put before another would change that
  one's. The flags go in by `cmp ebp, 0x80000000; sahf` and
  come out by `mov ebp, eax; lahf; seto al`. `SET` says what a form's registers hold (an address in the memory window, a
  count, a bit offset; the kinds are `native32.c`'s `state`). `le` writes the assembled bytes into a DOS extender's
  program (LE) at the PE32's addresses.
- `x87spec.h`: the x87 from Intel's manual, a soft float on 80-bit values: one rounding to 24, 53 or 64 bits by
  the control word's PC and RC, the 15-bit exponent at every precision, the manual's NaN rules (Table 4-7), the
  condition codes of each instruction, `fprem`'s partial remainder. The transcendentals are the host's `long double`
  library after an exact reduction by the x87's 66-bit pi, within 2^-58.
- `x86spec32.h`: what a 32-bit test function runs around its instruction, memory (loads, stores, the stack, PUSHAD,
  ENTER, BT on memory, the string instructions' loop), BTS, BTR, BTC; the rest is `x86spec.h`'s.
- `run32.h`: the memory window, 4 KiB at 0x100000 at the same address on every side (the stack, then data), how it
  is filled, and one run as a record for the wasm build: the registers, the x87's control and status words, TOP and
  registers as 80-bit images, and `SLOT`. `x87_to_cpu` and `x87_from_cpu` move them into and out of the lifted C's
  doubles as `rt/cpu.h`'s `f80_load` and `f80_store` do.
- `call32.s`: runs a test function's bytes in 32-bit mode from a 64-bit process (a far return to Linux's 32-bit code
  segment, 0x23, and back to 0x33). The x87 goes in by `fxrstor` and out by `fxsave`; the host's is put back.
- `fixed.h`: the fixed addresses of `native32.c` and `seq32.c` (the code at 0x20001000, the window). The program starts
  itself again once with its addresses not random, and prints its mappings when an address is taken all the same.
- `native32.c`: each form from `PROOFS_VECTORS` (2000) states on the CPU, through the specification and through
  the lifted C, the window mapped at its address (`MAP_FIXED_NOREPLACE`), filled before each run, compared after it
  and put back; built once on the PE32's C and once (`-DGUEST_DOS`) on the LE's, where a divide error is also run
  resuming after the instruction. `native32 case <form> <eax..edi>` shows one state, and the bytes written; `native32
  case <form> @<n> [seed]` the form's nth (with the x87's registers on each side); `native32 classes` says why each
  x87 form differs. The x87 is compared as doubles: the CPU's registers rounded to 53 bits, C1 and the exception
  flags masked, the tag word not compared. Where a register differs, the specification runs again with each
  arithmetic result rounded as `rt/cpu.h`'s design rounds it (to a double, then at PC=00 to a float: `x87spec.h`'s
  `xf_reg_as`), and the kind says how the value differs: `x87dr` when it is that value with the x87's exponent (the
  double rounding at 24 bits), `x87range` when it is that value with a double's or a float's exponent range and the
  x87's gives another, `x87` for anything else.
  `native32 runs` writes the states for the wasm build, `native32 random ... <results>` compares its results.
- `wasm32.c`, `wasm32.mjs`: each program's lifted C built as a 32-bit app's is (`build.rs`'s flags: wasm32 with
  threads and atomics, `-O2`; its own translation unit), linked above the window (`--no-stack-first`,
  `--global-base`), a reactor that Node calls per run; a trap of wasm's ends that run only, as a stop.
- `native32.sh`: `can`, `lift` (clang for `i686-pc-windows-msvc`, lld-link, the lifter on both programs), `test`.
  `known32.txt`: where the lifted C differs today, by program, build (`*` for any), form and kind (the x87's
  classes, each with an example). A line names a form, or `*`: a class line allows its kind (`x87dr`, `x87range`)
  in every form, so a form that meets the double rounding by chance needs no line, and any other difference in it
  still fails. From 2,000 states up a line that names a form must still find it differing so; a class line is not
  asked (as `known.txt`'s `either`).

### Sequences

gen.py's forms in random functions, with branches and loops, against this machine's CPU, with no prover
(`tests/run.sh insnseq`): what a single form cannot show, a flag read far from where it was written, the lifter's
passes over a whole function, partial register writes and the vector unit mixed with the general registers.

- `seq.py`: the generator. A function is blocks of gen.py's integer forms and (in three functions of ten) its vector
  forms, their registers renamed; flag readers (`setcc`, `cmovcc`, `adc`, `sbb`, `cmc`, `lahf`) on conditions
  whose flags are defined; moves of counts (0, 8, 32, 64, ...); if/else diamonds; loops counted by a register, some
  past 256 rounds (rt/cpu.h's AGAIN). A flow analysis over the function's instructions, from what each one does to
  each flag by Intel's manual, checks that no reader reads an undefined flag and gives the flags undefined at the
  end. `CASES`: the fixed functions, among them each finding, minimized. Left out of the pool: what `known.txt`
  lists, FMA, other MXCSR modes, RCP, RSQRT, DPPS, DPPD and the float arithmetic of two sources (which NaN comes
  out is clang's choice).
- `seq.c`: each function from random states (`state.h`, shared with `native.c`) on the CPU (`call.s`) and as the
  lifted C, compared on every register, XMM, YMM, MXCSR but its exception flags, and the flags the function's end
  leaves in AH and R10B but those undefined there. A run of the lifted C that has not ended in a second stops (a
  loop on a wrong condition). `seq show <function> <state>` makes one state again.
- `seq.sh`: `can`, `test <out>` (lifts under the defaults, `LIFTER_AGAIN=0`, `LIFTER_LOCAL_REGS=1` with AGAIN 0,
  `LIFTER_LOCAL_REGS=all` with and without AGAIN; the same C is built once; each built for this machine and as wasm
  with `wasm.c`), `min <out> <function> <config> [wasm]` (the fewest lines of a function that still differ).
  `PROOFS_SEQ_SEED` (1), `PROOFS_SEQ_COUNT` (200), `PROOFS_SEQ_STATES` (100) choose the run; `PROOFS_LIFTER`
  another lifter binary.

### 32-bit sequences

The same for 32-bit code, with the x87 the two games compute with (`tests/run.sh insnseq32`): a compare's
condition codes read through `fnstsw ax` and `sahf` or `test ah` several instructions later, the x87 stack's depth and
TOP across branches and loops, the control word changed around a loop, AGAIN and the parts of a long body in 32-bit
code, the integer forms' memory operands among the x87's.

- `seq32.py`: the generator and its analysis. A function starts at control word 0x27F or 0x07F (Direct3D 9's) with 0
  to 3 registers holding values, and is gen32.py's integer forms (but what `known32.txt` lists and the two whose
  result is undefined), their registers renamed and their address registers set into the data by guards (run32.h's
  kinds); flag readers; and x87 code shaped like the games' (`docs/speed.md`, `fixtures/perf32`): loads from a table
  of floats, doubles of 24 and of 53 bits and integers that `seq32.c` fills for each state; dot products (`fld`,
  `fmul`, `faddp` or `fsubrp`, `fxch`); arithmetic from memory and between registers; `fchs`, `fabs`, `fsqrt`,
  `frndint`; stores (`fst`, `fstp`, `fist`, `fistp`, `fisttp`) to scratch, read back by integer code; compares
  (`fcom`, `fucom`, `ficom`, `ftst`, `fxam`, popping 0 to 2) read by `fnstsw ax` and then `test ah, imm`, `sahf`, or
  `and ah`, `cmp ah` and `movzx`, or by `fnstsw m16` and `and`; `fcomi`; `fcmovcc`; `_ftol2` and Visual C++ 6's
  `_ftol` called, `_ftol` inline; the control word set to truncate and put back (the filter's), or to another
  precision or rounding; `ffree` of each register in place of pops (the matrix's). Diamonds and loops as `seq.py`'s (a
  loop's x87 values its own); now and then integer code between a compare and its `fnstsw`; half of the loops start
  with a reader of the flags the last round left, summed into memory each round (where AGAIN enters the function
  again, those flags come back once). An analysis follows every path to a fixed point: the flags (`seq.py`'s table,
  the 32-bit forms', the x87's: `fcomi` writes ZF, PF and CF, `fcmovcc` reads them, `sahf` writes five, and a call
  leaves all undefined, the lifter's rule for a Windows program); C0 to C3 (a compare defines C0, C2 and C3, `fxam` C1
  too, anything else leaves them undefined, and AX after `fnstsw` is read only for its defined bits and then cleaned);
  the stack's depth (no overflow, no underflow, the same on the ways into a label); and bounds of every register's and
  scratch slot's value: magnitude, whether it may be zero, its sign, its significant bits. Every value stays a double
  in range (no NaN, infinity or denormal; no division by what may be zero; no square root of what may be negative),
  and at 24 bits an operation that rounds takes operands of 24 bits or a result the double holds exactly, so the
  lifted C's double rounded to a float is the CPU's one rounding (Figueroa 1995: 53 >= 2 * 24 + 2); with the rounding
  not to nearest only exact operations run, and rounding down no sum that may be zero (-0 in that mode alone). So
  `known32.txt`'s x87 classes cannot occur, and every bit is compared. `CASES`: the games' idioms by hand, and
  `rounding`: `fist`, `fistp` and `frndint` rounding down and up, at 53 and at 24 bits, and `fxam` of -0 (seed 1's
  random functions never round down). `check` runs the pool and 300 functions through the analysis.
- `seq32.c`: each function from random states on the CPU in 32-bit mode (`call32.s`) and as the lifted C (a PE32,
  or with `GUEST_DOS` an LE), compared on EAX to EDI, the flags the end leaves in AH and AL but those undefined, the
  8 KiB window (`seq32.h`: run32.h's, with the x87's tables above it), the control word, the status word's defined
  bits and each register that holds a value, its 80 bits. A run of the CPU outside the analysis's model (an
  exception flag but PE, a register not a double in range, another depth) is `MODEL`, the generator's fault: exit
  status 2. `seq32 show <function> <state>`. `seq32w.c`: the same lifted C as wasm (`wasm32.mjs` takes its record's
  size from `w32_size`).
- `seq32.sh`: `can`, `test <out>` (the PE32 lifted with the defaults, `LIFTER_AGAIN=0` and `LIFTER_PART_BYTES=256`,
  the LE with the defaults and `LIFTER_AGAIN=0`, which writes the same C; each built for this machine and as wasm),
  `min <out> <function> <program>:<config> [wasm]`. `PROOFS_SEQ_SEED` (1), `PROOFS_SEQ_COUNT` (150),
  `PROOFS_SEQ_STATES` (60), `PROOFS_SEQ_JOBS` (3 builds at a time), `PROOFS_LIFTER`.
- `known32seq.txt`: differences found and not fixed, each minimized to a case. None now: the first, `xadd` of a
  register with itself, was fixed and is the fixed case `xadd_same` in `seq32.py`.
  `test` runs each and fails when one agrees with the CPU (fixed: move it to the research page). The generator
  leaves each out.

## rv64/

The x86 leg's process for the RV64 front end (`crates/lifter/src/rv64.rs`, `rt/linux-rv64`). This machine is no
RISC-V one: Unicorn (QEMU's RISC-V core, through its C library from PyPI's `unicorn` wheel) stands in for the CPU.

- `gen.py`: the forms. Each is assembled by `llvm-mc` (a compressed form with `+c`, the others without, so nothing is
  compressed behind the list's back) and lifted by `lifter --rv64-one`, the C the front end writes for one
  instruction.
- `rvspec.h`, `rvfspec.h`: what the RISC-V manual (Volume I, 20240411) says, on 128-bit integers; the F and D
  extensions on this machine's IEEE arithmetic with the manual's own rules written out (NaN-boxing, the canonical
  NaN, FMIN and FMAX, the conversions' clamping, FCLASS).
- `harness.c`: the statement, for the integer forms. For all 31 registers and all memory: the lifted C leaves the
  registers the manual says, goes to its pc (or makes its call), touches only the bytes the manual names and writes
  what it says. Memory is a window of 24 bytes around the operand: `LD` and `ST` are redefined on it with
  `rv64.h`'s meaning, the one place the proof does not use the runtime's own text.
- `emu.c`: each form's bytes in Unicorn against the specification and the lifted C from 2,000 states each.
  Unicorn's RISC-V core is QEMU 5.0's, from before NaN-boxing and before F 2.2's FMIN and FMAX: where that shows,
  the lifted C is compared with the manual only, and the line says so.
- `wasm.c`, `wasm.mjs`: the same lifted C built as an app's is (wasi-sdk, wasm32, `-O2 -ffreestanding`) and run in
  Node from the same states, then compared the same way.
- `rounding.c`: `rv64.h`'s rounding modes other than to nearest (its slow path, which the forms in Unicorn seldom
  reach) against this machine's own, `fesetround`; ties away from a wider format. Inputs at the edges.
- `check.sh`: `lift`, and `test` (rounding.c, then both runs; `run.sh rv64` and `tests/run.sh rv64insn` call it).
  `prove.py`: CBMC on the integer forms, a counterexample run in Unicorn. `known.txt`: the forms that differ today,
  by kind (none).

## a64/

The same process for the AArch64 front end of #216 (`crates/lifter/src/a64.rs`, Capstone's decoding). This host has
no AArch64 CPU, so Unicorn 2.1.4 (QEMU's AArch64 core, from its Python wheel; `PROOFS_PYTHON` names the python3 that
imports it) stands where the CPU stands for x86.

- `gen.py`: the one list of forms, one instruction each, 4 bytes apart from 0x400000, on X3 to X6, SP and XZR;
  loads and stores through X4 or SP with an index in X5. Assembled by `llvm-mc`.
- `a64spec.h`: the Arm ARM's pseudocode (AddWithCarry, ShiftReg, ExtendReg, DecodeBitMasks and the bitfield
  operation, ConditionHolds, CountLeadingSignBits, Mem[]) in plain C, written from the manual, not from `a64.h`.
- `harness.c`: the statement. For every X0-X30, SP, NZCV and memory: the lifted C and the specification leave the
  same registers, flags, next pc and memory; the lifted C reads and writes no byte the manual does not; it does not
  trap. Memory is a window of 64 bytes at any address below 4 GiB (the lifted code's memory is 32 bits); a state
  where an address is 4 GiB or more, or where the manual raises an alignment fault (`ldar`, `ldxr`, `stlr` not
  aligned), is outside the statement. The LSE atomics reach memory through three macros of `a64.h` (`MP`, `ARMW`,
  `ACAS`) that the harness has as plain loads and stores of the window (one thread); a compare-and-swap whose
  compare fails is written in `gen.py` as storing the old value back, the same memory, so that every run of a form
  stores the same number of times (with a store only on a match CBMC took 90 s and 5 GB a form). The atomics are
  proved 10 to a unit, the other groups 40. The exclusive stores (`stxr`, `stlxr`, `stxp`, `stlxp` and the byte and
  halfword ones) are the lifter's one-thread model, not the Arm ARM: the store happens and the status is 0, as the
  Arm ARM has it after an exclusive load of the same address; `emu.c` runs that load first in Unicorn (`gen.py`'s
  `ARM`, into x9 and x10, put back after), so Unicorn's monitor checks the store's data and status.
- `emu.c`: the words run in Unicorn, through `a64spec.h` and through the lifted C, from `PROOFS_VECTORS` (2000)
  states each, in one C program on Unicorn's library. `emu case <form> <x0..x30 sp nzcv>` shows one state.
- `fpgen.py`, `a64fspec.h`, `fpemu.c`: the same for floating point and SIMD. 1,507 forms on V3 to V6 (and X3 to X6),
  4 bytes apart from 0x600000: the scalar floating point, the vector integer forms on every arrangement, the moves
  between lanes, the loads and stores of SIMD&FP registers. `a64fspec.h` is the manual's FP pseudocode
  (FPProcessNaNs, FPDefaultNaN, FPMulAdd, FPToFixed, FPConvertNaN, FPCompare) for the 127 scalar forms, and the
  manual's Operation for the six I8MM forms (`usdot`, `sudot`, `smmla`, `ummla`, `usmmla`), which Unicorn 2.1.4 stops
  on: there the statement stands in for it; the other vector forms are compared with Unicorn alone. FPCR is 0, as Linux starts a process. `fpemu random <n>` runs each form
  in Unicorn, through its statement and through the lifted C; `fpemu runs <n>` writes the same states for
  `fpwasm.c`, the lifted C built for wasm32 as an app's is and run in Node (`rv64/wasm.mjs`).
- `check.sh`: `can`, `lift`, `test` (as `x86/native.sh`; `test` runs `emu`, links its forms' lifted C as an app's
  (`intlink.c`: wasm32 with threads and `-matomics`; a CAS that called clang's `__atomic_compare_exchange`, which wasm
  has not got, was found so), then runs `fpemu` on this machine and as wasm). `emu` and `fpemu` are built with UBSan's checks (`ubcheck.h`, in
  place of its runtime), and a form whose lifted C has undefined behaviour in C fails, as does one Unicorn stops on in
  every vector with no statement to stand in. `prove.py`: as `x86/prove.py`. `known.txt`: the forms that fail today,
  of either list.

Not covered: FPCR and FPSR (`msr fpcr` is ignored), a proof of the floating-point and vector forms, an exclusive store
that fails (one with no exclusive load before it, which the lifter's one-thread model lets succeed), the registers that change by themselves (the counter-timer,
RNDR), `bl` and the proof of `br`, `blr` and `ret` (the group `ibranch`, arm64e's `braa`, `blraaz`, `retab` and the
rest with them, runs in Unicorn only: `emu.c` takes `a_run` as the call it is), `pacga` (Unicorn's max CPU traps it:
no key to turn off), and sequences of instructions. Unicorn runs the max CPU (`uc_ctl`): pointer authentication with
its keys off, as the lifter has it (`pac*` and `aut*` leave a pointer as it is; `xpac*` is run on pointers with no
code in them, and proved on every one), RCpc, FP16 and FJCVTZS; the default Cortex-A72 has none of them. The forms
Unicorn has wrong or lacks (the narrow `ldsmax` and `ldsmin`, which it compares unsigned; DIT, SSBS, MTE with tag
access off, Apple's SPRR register, TPIDR2_EL0 and the lifter's ID registers) are compared with `a64spec.h` instead
(`UNICORN_WRONG` in `gen.py`) and proved.
