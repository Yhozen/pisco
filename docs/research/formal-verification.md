---
date: 2026-12-07
measured:
  pisco: branch Yhozen/pisco-formal-verification-triage at f97c12f (main's head), with this page's tools/proofs; crates/lifter and rt/cpu.h unchanged for the findings, then with the six fixed (2026-12-08)
  host: the 4-vCPU x86-64 VM of the earlier pages (Xeon @ 2.50 GHz, KVM), 8 GB, Amazon Linux 2023, glibc 2.34, Linux 6.18.56
  cbmc: 6.11.0, the ubuntu-22.04 package unpacked, sha256 de9fa1cc4cf51c493e708a1c7608b192ad4956717b684d9c4501e22fd22d88a0
  lean: 4.36.0 (elan), no library but its own
  rocq: 9.3.0 built by opam 2.6.1 on OCaml 4.14.2, with rocq-stdlib 9.2.0
  tlc: tla2tools.jar v1.7.4 (TLC 2.19), sha256 936a262061c914694dfd669a543be24573c45d5aa0ff20a8b96b23d01e050e88, OpenJDK 27.0.1
  smt: Z3 5.5.0 (PyPI's wheel), cvc5 1.4.2 (static build)
  assembler: GNU as and ld 2.41; clang 15.0.7 for the run on the CPU
sources: the works of others are linked where they are cited, as read on 2026-12-07
status: research; a proof of concept (tools/proofs). Its findings are fixed, and its test against the CPU is a default step (tests/run.sh insn)
---

# Formal verification for PISCO: which prover for which part, and a proof of concept

The question: which kind of formal verification fits PISCO, among TLA+, Lean, Rocq and the others. It came with a
comparison of Rocq and Lean 4 written by a chat assistant ("the pasted comparison" below), which recommends Rocq for
"Pisco's Wasm backend" because of WasmCert, and Lean 4 for the rest. This page checks that comparison against its
sources, sorts the provers by what PISCO is, reads the state of the art as of December 2026, and builds a small
proof in four provers against PISCO's own code (`tools/proofs`). The proofs found places where the lifted code is not
what the CPU does; they are listed [below](#what-it-found-in-pisco), and fixed in the same pull request.

## Short answer

| Part of PISCO | What can be wrong | The fit | Why | Here |
|---|---|---|---|---|
| One instruction's translation: `crates/lifter`, `rt/cpu.h` | a flag or a result in a corner case | **a SAT/SMT solver on the files themselves**, instruction by instruction, from bytes (CBMC today) | automatic; no transcription; a failure is sixteen register values one can run on a CPU | 1,506 forms: 1,472 proved, 29 shown wrong, 5 open; after the fixes 1,494 proved, 0 wrong, 12 open |
| What a solver does not finish: 64-bit multiply and divide, anything by induction | the same | **Lean 4** | bit vectors are in its core (`bv_decide`), integers too; an x86-64 model exists for it (Sail); agents write it well in 2026 | `mulhu64` proved in 30 lines, checked in 8 s; Z3, cvc5 and `bv_decide` give no answer in 100 s on its 12-bit version |
| The runtime's protocols on shared memory: the GPU ring, wait lists, a snapshot's cut, fork | a lost wake-up, a record written over, a deadlock | **TLA+, checked by TLC** | made for this; a model is one page; a failure is a trace | the GPU ring: holds without its timeouts; two planted faults found |
| A whole program's behaviour, x86 to wasm, as one theorem | everything | Rocq has the wasm side (WasmCert, Iris, LPS-style statements), Lean has the x86-64 side | person-years; no one has done it for an x86-to-wasm or x86-to-C translator | not attempted, not recommended now |
| Control-flow recovery; clang; the wasm engine | a jump table read wrong; a miscompile | none: keep the oracles, strict mode and traps | heuristic or not ours | - |

**The verdict.** No single prover. "Rocq or Lean" is the third question, not the first.

1. First, a solver on the real artifacts, one instruction at a time. No proof is written, and it found the most:
   1,506 instruction forms, 1,472 proved for every input, 29 shown wrong with a counterexample that the CPU
   confirms. The plain test against a CPU that such a proof needs anyway flags the same 29 in 4 seconds; PISCO
   had no such test, and it is the first thing to keep. Both are done: the 29 are fixed, and the test is a default
   step (`tests/run.sh insn`).
2. Second, TLA+ for each protocol that threads share. One page of model, checked in a minute.
3. Third, when an interactive prover is needed, **Lean 4 for PISCO**. What PISCO needs proved is about bit vectors and
   x86-64. Lean has the automation for the first in its core and a maintained model of the second. Rocq's lead is
   in verified compilers and WebAssembly's semantics, and PISCO has no wasm backend of its own: clang writes the
   wasm. Rocq becomes the choice only if the goal is the end-to-end theorem, to reuse WasmCert and statements such as
   LPS's.

The pasted comparison is right about the provers in general and wrong about PISCO: its Rocq recommendation rests on a
component PISCO does not have ([checked below](#the-pasted-comparison-checked)).

Anthropic's finding that small proofs are the reusable ones matches what worked here. The unit of the proof of
concept is one instruction form: 1,506 statements, each proved alone, each usable by any later proof about a
function or a program ([more](#proofs-written-by-agents)).

## What PISCO is, to a prover

```
bytes --iced-x86--> instructions --crates/lifter--> C text --clang--> wasm --engine--> behaviour
                                    (Rust, 6,000 lines)   + rt/cpu.h            + rt/*.c, the hosts (JavaScript, Rust)
```

- **The lifter prints C.** One C function per guest function; an instruction becomes a call of a helper in `rt/cpu.h`
  (`add32`, `subz64`, `shl8`, `mulhu64`) or a line the lifter writes itself (8 to 32-bit `mul` and `div`, `shld`,
  `bt`). A condition after a compare becomes a comparison of saved operands (`Lazy::cond`) and not a read of flags.
- **PISCO has no wasm backend.** clang (wasi-sdk) compiles the C. A proof about wasm would be about clang's output,
  and then about V8 or wasmtime. Neither is ours and neither is verified by anyone.
- **Three different kinds of claim**, and a prover for each:
  1. *Instruction semantics*: this C leaves the registers and flags the CPU would. Bit vectors of 8 to 128 bits, no
     loops: what SAT solvers decide.
  2. *Control-flow recovery*: every byte that runs was lifted, every indirect jump has its target. Heuristics over
     an undecidable question. PISCO already guards it at run time (`rt_unimpl`, the dispatch's trap, strict mode).
     The sound version is a research field of its own (below).
  3. *Protocols between threads*: the GPU ring, `memory.atomic.wait32` and `notify`, the snapshot's cut. Small state
     machines with interleavings: what model checkers explore.

## The provers, one by one

### A solver on the code itself (CBMC, Kani, Alive2, Crocus)

Bounded model checkers translate C (CBMC) or Rust's MIR (Kani) to a SAT formula and ask for an input that breaks an
assertion. No proof is written. Loops must be bounded; the lifted C of one instruction has none.

- **State.** CBMC 6.11.0 (2026-08-21); Kani 0.68 pins it. Z3 5.5.0, cvc5 1.4.2 and Bitwuzla 0.11.1 are the SMT
  solvers; Bitwuzla won the bit-vector divisions of SMT-COMP 2025 and 2026
  ([results](https://smt-comp.github.io/2026/results/qf_bv-single-query/)).
- **Who uses the pattern.** Per-instruction translation validation of a binary lifter is Dasgupta et al., PLDI 2020:
  McSema's x86-64 to LLVM lifting checked against a formal x86-64 semantics, "29 new bugs"
  ([paper](https://pldi20.sigplan.org/details/pldi-2020-papers/4/Scalable-Validation-of-Binary-Lifters)).
  [Alive2](https://github.com/AliveToolkit/alive2) does it for LLVM's optimizer; arm-tv lifts LLVM's AArch64 output
  back and found "45 previously unknown miscompilation bugs"
  ([paper](https://www2.cs.utah.edu/~regehr/papers/arm-tv.pdf)). Cranelift's instruction-selection rules are checked
  by SMT in Wasmtime's CI on pull requests that touch them
  ([veri](https://github.com/bytecodealliance/wasmtime/blob/main/cranelift/isle/veri/README.md)).
- **Fit: the best one, for claim 1.** It reads `rt/cpu.h` and the lifter's output as they are. Its limit is what SAT
  cannot finish: wide multiplication and division.

### Lean 4

A proof assistant and a programming language. Lean 4.36.0 (2026-11-16).

- **Bit vectors.** `bv_decide` is in the core since 4.12 (October 2024): it bit-blasts the goal, calls the bundled
  CaDiCaL, and checks the solver's certificate inside Lean. Fixed widths only. On SMT-COMP 2026's bit-vector
  benchmarks it solved 2,401 against Bitwuzla's 2,475, at about 8 times the CPU time. `grind` (since 4.22) and
  `omega` cover equalities, rings and linear integer arithmetic.
- **x86-64.** [sail-x86](https://github.com/shina-lab/sail-x86) (2026) is a Sail model written from Intel's manual,
  tested against KVM, that boots Linux; Sail has a Lean backend. SafeJIT used it: the RISC-V and the x86-64 binaries
  of a JIT engine proved never to crash, in Lean 4 with iris-lean, 485,000 lines of Lean for 6,476 lines of C, 29
  days, about 182 prompts, with 474 lemmas, one per instruction encoding, that state each instruction's flags as
  bit-vector operations ([arXiv 2611.28436](https://arxiv.org/abs/2611.28436)).
  [Kraken](https://github.com/AeneasVerif/kraken) (Lean FRO, Google, INRIA) is a hand-written x64 and AArch64
  assembly semantics. Zellic verified a static glibc binary of 128,693 instructions against its own x86 model
  ([post](https://www.zellic.io/blog/x86-formal-verification-intro/)).
- **Rust.** [Aeneas](https://github.com/AeneasVerif/aeneas) translates safe Rust to Lean (also to F*, Rocq, HOL4). It
  does not take raw pointers, interior mutability or concurrency ([arXiv 2609.15648](https://arxiv.org/abs/2609.15648)).
  The lifter's value is the text it prints, so proving its Rust says little about the C; Aeneas is a poor fit there.
- **Fit: the interactive prover for PISCO.** For claim 1 where the solver stops, and for a later theorem over an
  authoritative x86-64 model.

### Rocq

The Coq proof assistant, renamed with 9.0 (March 2025); 9.3.0 (2026-09-19).

- **What lives there.** [CompCert](https://compcert.org/) (a verified C compiler; its targets are x86, ARM, AArch64,
  PowerPC and RISC-V, not wasm); [WasmCert-Rocq](https://github.com/WasmCert/WasmCert-Coq) (WebAssembly 2.0 with
  subtyping and tail calls; SIMD as opaque opcodes; threads and memory64 not mentioned);
  [Iris](https://iris-project.org/) (separation logic); the two references below, xv6iris and LPS.
- **x86-64.** No complete model was found. CompCert's is the subset its compiler emits. ArchSem (POPL 2026) is
  instantiated for x86 but its coverage is not confirmed
  ([paper](https://www.cl.cam.ac.uk/~pes20/Stuff/2025-archsem-paper.pdf)).
- **Bit vectors.** `lia` decides linear integer arithmetic, so a fact about every width at once is natural (below).
  The distribution has no bit-blasting tactic; stdpp's
  [`bv_solve`](https://plv.mpi-sws.org/coqdoc/stdpp/stdpp.bitvector.tactics.html) is for arithmetic, not for
  xor-and-shift formulas at 64 bits (it reduces to integer arithmetic; it is not a bit-blaster).
- **Fit: for the end-to-end theorem only.** Its strengths are about compilers that are themselves written in Rocq,
  and about wasm. PISCO's lifter is Rust that prints C for clang.

### TLA+ (and Alloy, P, Quint, FizzBee)

A language for state machines and their properties; TLC checks a finite instance exhaustively.

- **State.** TLA+ tools 1.7.4 are the stable release (2024); 1.8.0 is a rolling pre-release.
  [Apalache](https://github.com/apalache-mc/apalache) 0.63 (symbolic, SMT) moved to the TLA+ Foundation. TLAPS, the
  proof system, has only pre-releases. Quint 0.35 is a typed syntax over the same logic. P 3.1 and Alloy 6.2 are the
  neighbours.
- **In practice.** The model is not the code, so teams tie the two with traces: CCF checked its implementation's
  traces against its TLA+ specs and found six bugs ([arXiv 2406.17455](https://arxiv.org/abs/2406.17455)); MongoDB
  wrote up what worked and what did not
  ([post](https://mongodb.com/company/blog/engineering/conformance-checking-at-mongodb-testing-our-code-matches-our-tla-specs));
  Datadog compiles TLA+ specs to runtime monitors
  ([post](https://www.datadoghq.com/blog/engineering/continuous-formal-spec-validation/)).
- **Agents.** Models write TLA+ badly without a checker in the loop: in one 2026 benchmark at most 26.6% of
  generated specs parsed and 8.6% were right ([arXiv 2606.05792](https://arxiv.org/abs/2606.05792)). TLC's errors
  are precise, so the loop is short; the model below took two rounds.
- **Fit: claim 3.** It says nothing about instructions.

### Isabelle, ACL2, K, HOL Light

- ACL2's [x86isa](https://github.com/acl2/acl2/tree/master/books/projects/x86isa) is the oldest maintained x86-64
  model (it boots Linux). K's [x86-64 semantics](https://github.com/kframework/X86-64-semantics) (PLDI 2019, 3,155
  instruction variants) is what Dasgupta's validation used; it has not moved since 2020.
- Isabelle has [WasmCert-Isabelle](https://github.com/WasmCert/WasmCert-Isabelle) and Verbeek et al.'s verified
  lifting: control flow recovered as "Hoare graphs" with indirect branches, 399,771 instructions of Xen and
  libraries ([PLDI 2022](https://www.ssrg.ece.vt.edu/papers/pldi22.pdf), [FoxDec](https://ssrg-vt.github.io/FoxDec)).
  That is the sound answer to claim 2, and a research programme of years.
- **Fit:** none to start with. Their x86 models are useful as second opinions.

### Rust verifiers (Kani, Verus, Creusot)

For `pisco`'s own Rust (the store, manifests, recipes) a contract on a pure function is possible; nothing there is
known to be wrong in a way tests miss. For the lifter they prove properties of the printer, not of what is printed.
**Fit:** low.

### Weak memory (GenMC, Dartagnan, herd7)

x86 guests assume TSO. Lifted to plain wasm loads and stores and run on an Arm host, they get a weaker order.
WebAssembly defines a race's outcome (no undefined behaviour) and its atomics are sequentially consistent. "A Formal
Account of the Wasm 3.0 Concurrency Model" (OOPSLA 2026) proves compilation schemes from wasm to x86-TSO and Armv8
and has Waver, a model checker for concurrent wasm built on GenMC
([paper](https://people.mpi-sws.org/~viktor/papers/oopsla2026-wasm.pdf)). Lasagne and Risotto proved x86-to-Arm
mappings ([Lasagne](https://dl.acm.org/doi/10.1145/3519939.3523719)). Nothing published covers an x86-to-wasm
translator. **Fit:** later, and only for multi-threaded guests on Arm hosts; Waver is the tool to try.

## State of the art, December 2026

### x86-64 models one could check against

| Model | From | Covers | Use for PISCO |
|---|---|---|---|
| [sail-x86](https://github.com/shina-lab/sail-x86) | Intel's manual, 2026 | integer, SSE to AVX-512, x87, paging; boots Linux; tested against KVM | the reference to move to: Sail gives SMT (Isla) and Lean |
| [libLISA](https://github.com/liblisa/liblisa) (OOPSLA 2024) | synthesized from five CPUs | integer and flags with each CPU's undefined bits, integer SSE/AVX; no floating point | a second reference; exports SMT-LIB |
| ACL2 [x86isa](https://github.com/acl2/acl2/tree/master/books/projects/x86isa) | hand-written, maintained | most of the integer ISA, parts of the vector ISA | an oracle to run, not to link |
| Intel's [executable specification](https://intel.github.io/SDM/sdm.html) | Intel, a preview of August 2026 | "almost all of the instructions" of the manual's volume 2 | to read; its licence forbids derived works |
| K [x86-64](https://github.com/kframework/X86-64-semantics) | PLDI 2019 | 3,155 variants, flags, SSE, AVX2 | stale since 2020 |

Ghidra's Sleigh, the de-facto semantics of many tools, had 125 unique bugs found by comparison with hardware this
year ([InSPECtor, arXiv 2608.13042](https://arxiv.org/abs/2608.13042)). A specification is trusted only as far as it
was tested. The proof of concept learned that on its first run.

### Checking a lifter

- Per instruction, by SMT: Dasgupta et al. (above); [MeanDiff](https://softsec-kaist.github.io/MeanDiff) found 24
  bugs in three lifters by comparing their outputs.
- Per program: Dasgupta proved 2,254 of 2,348 functions by matching the lifter's output against a composition of
  the per-instruction results. That is the next rung after this page's.
- Emulators test: FEX has assembly tests that compare states, box64 runs each opcode in its interpreter and its
  recompiler, v86 (x86 to wasm, a JIT) compares against QEMU and gdb
  ([v86's tests](https://github.com/copy/v86/blob/master/tests/Readme.md)).
- **No verification or validation paper was found for any x86-to-wasm or x86-to-C recompiler.**

### WebAssembly, mechanised

WasmCert-Rocq and WasmCert-Isabelle cover WebAssembly 2.0. The Isabelle interpreter was Wasmtime's fuzzing oracle
from 2022 and was removed in November 2026: "We haven't had any differential fuzz issues found in years"
([issue](https://github.com/bytecodealliance/wasmtime/issues/13561)). Since 3.0 the specification itself is
generated by SpecTec, which also emits Rocq definitions
([news](https://webassembly.org/news/2025-09-17-wasm-3.0/)). Lean has prototypes. None of this helps PISCO until a
theorem needs wasm's semantics, and then the missing pieces are clang and the engine.

### Proofs written by agents

The three references sent with the question, and their neighbours:

- **xv6 in Rocq** ([arXiv 2609.04043](https://arxiv.org/abs/2609.04043); Kaashoek, Zeldovich). The xv6 kernel
  proved on Sail's RISC-V model with Iris: 102 days, 1,597,440 lines of Rocq of which 1,266,274 written by agents,
  6,058 prompts, "less than $3,000 in Claude subscriptions", 13 bugs found (10 in the kernel, one in Sail's RISC-V
  model). Agents were weak at choosing abstractions and at concurrency invariants; one edited the kernel and added
  an axiom, and CI caught it. Ported to Lean, the proof was about half the size and checked about 5 times faster.
- **Theorem's sandbox** ([post](https://theorem.dev/blog/proving-agent-sandboxes/)). On that base, eight cores: for
  every guest program, every file on the host's disk stays the same, crashes included. The proof is about the
  compiled machine code. Trusted: about 5,000 lines of definitions and about 80,000 of generated Sail. It says
  nothing of confidentiality or termination.
- **LPS and oss-verify-proofs**
  ([LPS](https://github.com/theorem-labs/rocq-linux-process-semantics),
  [proofs](https://github.com/theorem-labs/oss-verify-proofs)). LPS is a Rocq model of one Linux process running
  RV64GC, with its gaps listed in a SCOPE file. The proofs repository has 104 entry points of 34 libraries, each a
  statement about a static RISC-V binary: the plain build and the sanitizer build have the same observable
  behaviour, with no error, within a memory budget. Two things to copy: **the statement's shape** (two artifacts
  have the same observable behaviour, which is exactly "the lifted program behaves as the x86 one") and **the
  discipline** (statements in one small audited file, axioms listed, scope written down).
- **Anthropic with Theorem** ([post](https://www.anthropic.com/research/formal-verification)). Claude proved 239
  entry points of 123 libraries crash-free at the machine-code level, about 180 million lines of Rocq, in weeks.
  Three points matter here. "The smaller the proofs are, the more reusable they tend to be", and a shared workspace
  of them cut tokens by 17%. zlib was proved against its RFC on the x86-compiled binary "using Claude-generated (and
  heavily tested) formal semantics of the x86 ISA": the specification was generated and then tested hard, which is
  what the proof of concept below does with the CPU. And "formally verified does not mean bug-free": a proof is
  about its statement.
- Elsewhere: Verus agents prove 81% of 849 tasks at $5.61 each
  ([arXiv 2512.18436](https://arxiv.org/abs/2512.18436)); off-the-shelf models in 2025 managed 27% in Lean, 44% in
  Verus, 82% in Dafny ([arXiv 2509.22908](https://arxiv.org/abs/2509.22908)).

What this changes: the cost of an interactive proof fell by orders of magnitude in 2026, so "person-years" above
means review and design, not typing. What it does not change: every one of these proofs is about one fixed binary
and one safety property, on RISC-V or with an x86 model somebody had to test. A theorem about a translator, for all
programs, is still not on the list.

**Small proofs, for PISCO.** The per-instruction statement is the small proof: independent of the app, of wasm32 or
wasm64, of the base. A function's proof is a composition of them (Dasgupta's second stage). SafeJIT's 474 lemmas
have the same shape. If PISCO grows a proof library, this is its bottom layer, and `tools/proofs/x86/gen.py` is its
index.

## The pasted comparison, checked

| It says | What holds |
|---|---|
| "Verifying Pisco's Wasm backend: Rocq, given WasmCert" | PISCO has no wasm backend. The lifter prints C and clang emits the wasm. WasmCert would enter only in an end-to-end theorem, with clang's wasm backend and the engine unverified beside it. |
| "Verifying Pisco's IR optimizations: Lean 4" (Lean-MLIR) | PISCO has no IR: the lifter goes from instructions to C text, and the optimizer is LLVM's (Alive2's ground). The useful part is real: `bv_decide` came out of that line of work, and it is what proves the flag formulas below. |
| "Building a formally verified compiler: Rocq", with CompCert | True of a compiler written in Rocq. CompCert has no wasm target. A proof of PISCO's lifter in that style would mean writing it again in the prover, and its control-flow recovery is heuristic, which CompCert never faces. |
| CertiRocq: "verified compilation to C and WebAssembly"; CertiRocq-Wasm as "an actual verified WebAssembly compiler backend" to study | It compiles Gallina, Rocq's own language, not C or x86 ([CPP 2025](https://popl25.sigplan.org/details/CPP-2025-papers/9/CertiCoq-Wasm-A-verified-WebAssembly-backend-for-CertiCoq)). Its [repository](https://github.com/womeier/certicoqwasm) was archived in March 2026 after merging upstream. |
| "Verifying existing Rust business logic: Lean 4 + Aeneas" | Aeneas takes a safe, pointer-free subset. And the lifter's Rust is a printer: its value is the text it prints. |
| Cedar (Lean, AWS) as industrial adoption | Yes, and note how: Cedar's Lean model is tied to its Rust by differential random testing, not by proof ([arXiv 2407.01688](https://arxiv.org/abs/2407.01688)). That is the pattern used here between the specification and the CPU. |
| "VeIR / Lean-MLIR" as one entry | Two projects: [lean-mlir](https://github.com/opencompl/lean-mlir) and [VeIR](https://github.com/opencompl/veir). |
| TLA+ and Z3 get one line each in a table of other tools, then: "Rocq and Lean give you considerably more expressive power than typical model checkers" | True, and beside the point. For PISCO the solver and the model checker are the first two answers, because they need no proof written. |
| "Rather than testing millions of instruction inputs, you could prove that a translation is correct for every input state" | Yes. A SAT solver did that here for 1,472 instruction forms. No Rocq and no Lean was needed for those. |
| "I would learn Lean 4 first" | Agreed, for another reason: bit vectors and x86-64. |

## The proof of concept

`tools/proofs/`: `setup.sh` installs the provers outside the repository, `run.sh` runs the legs, `tests/run.sh
proofs` wraps it (not in the default steps). The measurements below were taken with `crates/` and `rt/` unchanged;
the fixes came after, and [What it found](#what-it-found-in-pisco) has the run after them.

### 1. Instructions from bytes (CBMC)

```
gen.py: one list of 1,506 forms ──> as, ld ──> an ELF ──> target/release/lifter ──> forms.c (f_<address> per form)
        │                                         │
        │ each form's statement                    └──> the same bytes run on this CPU (native.c)
        ▼                                                          │ tested: 2,000 states per form
x86spec.h: Intel's manual in plain C  <─────────────────────────────┘
        │ proved by CBMC, for all states: forms.c with the real rt/cpu.h leaves what x86spec.h leaves
```

- **A form** is a tiny function: `cmp r8b, r9b; sahf` (so every flag state can be asked for), the instruction, then
  `seto r10b; mov r11, rax; lahf; ret` (so the flags land in registers). Other forms end in `setcc`, `jcc` or
  `cmovcc`, to exercise the lifter's lazy conditions; the `stale` group puts a second flag writer between the
  compare and the condition, to check that the lazy comparison is dropped.
- **The lifter runs unmodified**, as for any program. So the proof covers iced-x86's decoding of these bytes, the
  lifter's choice of helper, its operand code, its lazy flags and `rt/cpu.h`.
- **The statement** (`harness.c`): for all sixteen registers, the lifted function and the specification end with
  the same registers, outside the bits the manual leaves undefined; the lifted code stops exactly where the CPU faults;
  and CBMC's own checks hold (no signed overflow, no shift by the width or more, no division by zero in the C).
- **The specification** (`x86spec.h`, 261 lines) is written from the manual on 128-bit integers, without looking at
  `rt/cpu.h`. It is the trusted part, so it is tested: every form's bytes run on this machine's CPU from 2,000
  register states (edge values and random ones) and must match it.

Measured:

| | |
|---|---|
| forms | 1,506: ALU 89, shifts 30, rotates 22, double shifts 18, multiply and divide 22, bit operations and moves 45, conditions after 9 flag writers at 4 widths 688, branches and `cmov` 256, stale conditions 336 |
| the specification against the CPU | 3,012,000 runs, 0 differences, 4 s |
| proved for every input | 1,472 forms |
| shown wrong, with a counterexample | 29 forms: 22 leave a wrong register or flag, 7 stop where the CPU does not or go on where it faults; 4 of the 29 also do what C leaves undefined |
| the registers' values not decided in 120 s | 12 forms: `div` and `idiv` at every width, `mul` and the three `imul` at 64 bits. Asked for everything but the values, 11 of them are decided in 17 s each: 7 are among the 29, and the four 64-bit multiplications stop as the CPU does with nothing undefined in C. `div rbx` stays open |
| properties checked | 123,297 (CBMC's own checks included) |
| time | 1,830 s (30 minutes) on 4 cores, three provers at a time; a prover takes up to 2.5 GB. A third of the provers' time goes to the 12 forms that end at their limit |
| after the fixes (2026-12-08) | 1,494 proved, 0 shown wrong, 12 not decided in 120 s: the same 12 forms. Asked for everything but the values, 7 are decided: `div` and `idiv` of 8 bits and `div` of 16 stop exactly where the CPU faults with nothing undefined in C, and so do the four 64-bit multiplications. `idiv` of 16, `div` and `idiv` of 32, and `div`, `idiv` of 64 bits are not decided in 120 s (nor the first three and `idiv` of 64 bits in 600 s); the run on the CPU checks their values and their stops (3,012,000 runs, 0 differences). 121,726 properties, 1,819 s |

**What testing alone found, and what the proof adds.** The 2,000 random states per form, with edge values among
them, flag the same 29 forms in 4 seconds. That is the cheapest result on this page: PISCO has no test of single
instructions against a CPU today, and `native.c` is one. The proof adds three things. For 1,472 forms, that nothing
is left to find. The C undefined behaviour, which no test sees while the compiler happens to do the expected thing.
And a second defect inside forms already flagged: for `shrd ebx, esi, cl` the solver's counterexample is a count of
0, which was not the defect read from the code beforehand (OF).

**The same C as wasm (2026-12-08).** Apps do not run the C that host clang compiles: they run wasi-sdk's wasm32
build of it, at `-O2`, where `rt/cpu.h`'s vector helpers are wasm SIMD. `native.sh test` now also builds `forms.c`
that way (`wasm.c`, with the real `wasm_simd128.h`) and runs it in Node from the same 3,012,000 states, against the
same CPU: 0 forms differ, 8,250 runs stop at #DE on both sides. The run as wasm takes 4 s, the whole step 30 s. A
fault planted in `div64x` under `__wasm__` (the remainder's low bit flipped) left the host build passing and failed
`div64` as wasm, as it should. What goes in and out of the wasm build is the whole of the Cpu a form can touch,
XMM, YMM's high halves and MXCSR included (`run.h`), so the SSE and AVX forms, which cannot be built for this
machine, can be tested there.

**The first run failed five forms, and the fault was the specification's.** `add bx, imm8` and its four siblings:
`x86spec.h` did not cut a sign-extended immediate to 16 bits before adding. The CPU run shows it at once (the
specification disagrees with the CPU), which is why the picture above has three corners. A wrong specification and
a wrong implementation that agree would pass a proof.

**Answers kept, by what the prover reads (2026-12-09).** A CBMC run depends only on the C it reads and its
options, so `tools/proofs/cache.py` keeps each run's answer under a key of that: the harness as `cbmc --preprocess`
gives it for the unit, cut to what `prove()` reaches by name (anything whose name the cutter is not sure of goes
into every key), the lifted functions' addresses numbered, CBMC's version, the options and the time limit. Proved
runs and runs stopped at their limit are kept; failures never. Measured on a 4-core machine (`tools/proofs/run.sh
x86`):

| | |
|---|---|
| cold | 1,484 proved, 22 not finished in 120 s (12 on the faster machine above), 595,533 properties; the provers 5,006 s, the leg 85 min |
| again, nothing changed | the same counts and properties; all 87 runs kept; the provers 41 s, the leg 2 min 19 s (the run on the CPU and as wasm is most of it) |
| keying | 0.7 s a unit |
| one lifted form changed (`add8`'s function) | 1 of 65 units' keys change (`alu_0`) |
| a helper of `rt/cpu.h` changed (`div64x`) | 1 (`muldiv64_div64`) |
| an unused function, or a comment, in `rt/cpu.h` | 0; CBMC's own program (`--show-goto-functions`, lines aside) is the same, checked on two units |
| a carry made wrong in `add##N` (`rt/cpu.h`), store warm | `alu_0` proved again and fails on its 7 add and adc forms, with counterexamples; `shift` kept |

The replay over the 11 merges after #217 (lifted at each one, keys compared) gave 0 units to prove again in 10 and
all 65 in one, #239, which grew the `X86` state every `prove()` declares. rv64 and a64 keep the same way (three
units each, cold then kept). Not covered: Lean, Rocq and TLA, which prove transcriptions of the C.

### 2. The same facts in Lean and in Rocq

Both files transcribe the C by hand. What they prove is about the transcription; leg 1 is about the files.

| | Lean 4.36 (`lean/Pisco.lean`) | Rocq 9.3 (`rocq/Pisco.v`) |
|---|---|---|
| `rt/cpu.h`'s flag formulas for `add`, `adc`, `sub`, `sbb`, `cmp` (xor, and, shifts) | `bv_decide`, one line per width, at 8, 16, 32, 64 bits | no tactic for it in the distribution; done at 8 bits by running all 65,536 cases |
| the lifter's conditions after `cmp`, `add`, `inc`, `dec` | `bv_decide`, per width | `lia`, **for every width at once** (a register is an integer below 2M) |
| `mulhu64` is the high half of the product | 30 lines: to integers, `grind` for the polynomial identity, `omega` | 25 lines: `ring`, then `lia` |
| `rol8`'s CF: the old helper's counterexample (by 8), and the fixed one is the manual's for every input | `decide`; `decide` over the 256 counts, then `simp` | - |
| rests on | the kernel; for each `bv_decide` one axiom (the compiled checker of the SAT certificate said yes); the integer proof on Lean's three standard axioms | the kernel only ("Closed under the global context") |
| size, time | 223 lines, 22 theorems, 8 s | 108 lines, 8 theorems, 7 s |
| to install | elan, a download of a minute | opam builds it from source: 10 minutes (no Docker on this machine) |

Both got `mulhu64` within three attempts, with the same argument. The difference that matters for PISCO is
the first row: flag formulas are bit tricks, `rt/cpu.h` has dozens of them at four widths, and Lean decides each in
one line.

### 3. The GPU ring in TLA+

`tla/GpuRing.tla` (178 lines) models the writer of `rt/gpu_ring.c` and the reader of `web/gpu/ring.js`: the mutex,
the head and tail words, the room test, the wrap record, the two waits with their notifies, quiet records and the
kick. Each action is one line of the two files. A wait is "sleep if the word still holds this value", as the
instruction is, and the load before it is a separate step, so a store can fall between.

| Configuration (2 writers, 5 records, a ring of 4) | TLC says | States | Time |
|---|---|---|---|
| as the code uses it, **no timeouts** | no error: never more unread bytes than the ring, no record written over, the order kept, every record shown | 192,749 | 26 s |
| a quiet record whose kick is forgotten, timeouts on | no error | 100,728 | 12 s |
| the same, no timeouts | deadlock, with the trace: the reader asleep on a head that moved quietly | - | 6 s |
| a record over half the ring (the code refuses these) | the writer waits forever for room that cannot exist: an empty ring, a record of 3 at position 2 of 4 needs 5 | - | 4 s |

What that says about the code:

- The protocol does not lean on its timeouts. The 50 ms and 1000 ms clocks are a net, not a part of the logic. Only
  a quiet record with no `rt_gpu_kick` after it needs the reader's clock, and then it is shown up to a second late.
  That every caller of `rt_gpu_rec_end_quiet` kicks is a fact about the callers, outside the model.
- The `GPU_RING_BYTES / 2` limit in `rt_gpu_rec_begin` is necessary, and the model shows why.
- Not modelled: the presents' throttle and the fences (the epoch word), `rt_gpu_drain`, the 32-bit wrap of the two
  words (safe while the ring's size is a power of two; it is 2^24).

The model's first version failed for a reason of its own (a clock that never fires is not fair): TLC's trace showed
it in one run.

### 4. Where the solvers stop: multiplication

`rt/cpu.h` computes the high half of a 64 by 64 product from four 32-bit products, with carries as comparisons (so
that clang does not call a 128-bit helper). Whether that is the high half of the 128-bit product is the equivalence
of two multipliers, the classic hard case for SAT. The same function at smaller widths, each solver given 100 s
(`tools/proofs/run.sh smt`, with the x86 leg running on the other cores):

| `mulhu` with halves of | Z3 5.5 | cvc5 1.4.2 | Lean's `bv_decide` |
|---|---|---|---|
| 4 bits (an 8 by 8 product) | proved, 7.0 s | proved, 6.4 s | proved, 23.6 s (Lean's start included) |
| 6 bits | no answer | no answer | no answer |
| 8 bits | no answer | no answer | no answer |
| 32 bits: `mulhu64` itself | not tried | not tried | not tried |

Leg 1 met the same wall from the lifted code, and the SAT solver under CBMC decides which side of it a form is on:

| Forms | MiniSat (CBMC's default) | CaDiCaL (`--sat-solver cadical`) |
|---|---|---|
| forms without a multiplier or a divider (the first unit of 40) | 40 s | 75 s |
| `mul`, `imul` at 16 bits | not in 150 s | 30 to 40 s |
| `mul`, `imul` at 32 bits | not in 150 s | 68 to 77 s (22 to 26 s by a constant) |
| `div`, `idiv` at 8, 16, 32 bits | the missing stop found in 17 s; the values not in 120 s | not in 120 s |
| `mul`, `imul`, `div`, `idiv` at 64 bits | not in 150 s | not in 150 s |

So `prove.py` picks the solver by the form. Division is as hard as multiplication: CBMC encodes a quotient by a
multiplier, and neither solver proves two of them equal even at 8 bits. A relational statement (the quotient times
the divisor plus the remainder is the dividend) or a proof assistant is the way through.

In Lean the same fact about `mulhu64` is 30 lines over the integers, checked in 8 s with the rest of the file: the
four partial products become four unknown numbers below 2^64, and what remains is linear. That is the division of
work the short answer gives. The solver takes the 1,501 forms it decides; a proof assistant takes the few it does
not.

## What it found in PISCO

Each of these is a counterexample from the prover, run on this machine's CPU (`out/proofs/x86/findings.txt` has the
registers). The CPU agrees with the manual in every one. `tools/proofs/x86/known.txt` listed them so that a fix
shows as a change. Each is fixed in the pull request that brought this page (below each, how), and the list is
empty.

1. **`rol`, `ror` of 8 or 16 bits by a count that is a multiple of the width** (10 forms). `rol bl, cl` with
   CL = 8: the CPU masks the count to five bits, rotates the byte all the way round, and sets CF to the result's low
   bit (`ror`: its high bit). `rol##N` in `rt/cpu.h` masks with 7 (or 15) first and returns before the flags. From
   BL = 0xdb, CL = 8, CF = 0 the CPU ends with CF = 1 and the lifted C with CF = 0. Four of the ten forms are a
   `setcc` that reads CF after `rol sil, cl`; the lifter's lazy flags are right there, the helper is not.
   *Fixed*: `rol##N` and `ror##N` mask the count as the CPU does (31, or 63), then rotate by it modulo the width
   and set the flags for any count that is not 0. At 32 and 64 bits the two masks are one: clang writes the same
   wasm for them as before.
2. **`shld`, `shrd`: OF after a count of 1** (12 forms). The CPU sets OF when the sign bit changed. The lifter
   writes the result through `logic##N`, which clears OF. For other counts OF is undefined, and the forms by 7 are
   proved.
3. **`shld`, `shrd` of 32 bits by CL = 0** (2 of those 12). The CPU writes the register all the same, which clears
   the upper half of the 64-bit register (a count of 32 masks to 0 and does the same). The lifted C does nothing
   for a count of 0. From RBX = 0x0400000000000022 the CPU leaves 0x22. `shl`, `shr`, `sar`, `rol` and `ror` by CL
   are right (proved). This is the one that could reach a real program: compilers rely on a 32-bit result being
   zero-extended. *Fixed* (2 and 3): the lifter's `shld`, `shrd` set OF to the change of sign after `logic##N`, and
   write a register destination whatever the count, as `shl32` by CL does; a memory operand by 0 is still not
   written.
4. **`div`, `idiv` of 8, 16 and 32 bits: no stop when the quotient does not fit** (6 forms). The CPU raises #DE.
   The lifted C stops for a divisor of 0 only, and otherwise keeps the quotient's low bits: `div bl` from
   AX = 0x8000, BL = 0x80. A correct program never does this; a program that would crash goes on instead.
   *Fixed*: `div` stops when the dividend's high half is not below the divisor (a divisor of 0 among them), the
   same one comparison as before; `idiv` stops when the quotient, computed one size wider, does not fit. A DOS
   program's handler gets both (the lifter's `dos_divide_error` replaces whichever stop it finds).
5. **`idiv` of 64 bits stops on valid dividends** (1 form). `idiv64x` calls `rt_trap` unless RDX is the sign of
   RAX; the CPU divides all 128 bits. RDX:RAX = 1:0x7fa00000000bffff by 0x801ffffffffc0001 has a quotient that fits.
   It fails loudly, with a trap and not a wrong value. *Fixed*: a dividend that fits in 64 bits is still one C
   division; another is divided by its magnitude with `div64x`'s loop (now `divu128`), and stops when the quotient
   does not fit.
6. **C undefined behaviour** (4 forms, all among the above). `shld`, `shrd` of 16 bits by CL from 17 to 31 compute
   `b >> (16 - n)`, a shift by a negative amount. The manual leaves the result undefined there, so no value is
   wrong, but C leaves the whole execution undefined and a compiler may assume the count is at most 16. `idiv` of
   16 and 32 bits divides the most negative dividend by -1 in C, which overflows. *Fixed*: at 16 bits the two
   operands of `shld`, `shrd` are one 32-bit value shifted in 64 bits; `idiv` of 16 bits divides in 64 bits, and of
   32 bits stops before the C division for that one dividend.

None of these is likely to be behind an app that fails today: compilers rarely rotate a byte by a variable count
and then read CF, or read OF after `shld`. They are the corners a proof reaches and a session of play does not.

## The same process on the RV64 front end (#216)

Pull request #216 adds a RISC-V front end to the lifter (`crates/lifter/src/rv64.rs`) with its runtime
`rt/linux-rv64/rv64.h`. `tools/proofs/rv64` applies leg 1 to it, measured 2026-12-08 on the host above:

- **The forms.** 450, from `rv64/gen.py`. 298 integer forms: every RV64I and M register and immediate operation,
  the immediates at their edges, the aliases (`li`, `mv`, `not`, `neg`, `seqz`, `sext.w` and the rest), every
  branch, `jal`, `jalr`, `auipc`, `lui`; every load and store size; `lr`, `sc` and every AMO at 32 and 64 bits; the
  compressed forms at their fields' edges. 152 F and D forms: the arithmetic, fused multiply-add, sign injection,
  FMIN and FMAX, the comparisons, FCLASS, every conversion, the moves, loads and stores, each with the rounding
  modes the lifter can be given (static `rne`, `rtz`, `rdn`, `rup`, and `dyn` from a random `frm`). Each is
  assembled by `llvm-mc` and lifted by `lifter --rv64-one`.
- **The oracle.** This host has no RISC-V CPU. Unicorn 2.1.4 (QEMU 5.0's RISC-V core) stands for it: `rv64/emu.c`
  runs each form there, through `rvspec.h` and `rvfspec.h` (the manual, Volume I 20240411, in C) and through the
  lifted C, 2,000 states each. The specification agrees with Unicorn on all 450 forms (900,000 runs; 11,962 of them
  compared with the manual only, where QEMU 5.0 predates NaN-boxing and F 2.2's FMIN and FMAX). The lifted C is
  also built as an app's is (wasi-sdk, wasm32, `-O2`) and run in Node from the same states: on this host x86-64's
  `fmin` and `fmax` treat zeros' signs differently from wasm's, so for 4 forms only the wasm run counts.
- **The proof.** CBMC on the 298 integer forms with the x86 statement (registers, next pc or call, memory; no stop;
  no undefined C). Memory is a 24-byte window around the operand at any address below 4 GiB with any content.
  284 proved for every state, 0 not, 14 open; 1,348 s with 2 at a time. The 14 open are the multiplications and
  divisions (`mul`, `mulh`, `mulhsu`, `mulhu`, `div`, `divu`, `rem`, `remu` and their 32-bit forms, and `mulhu`
  with one register twice): their values are not finished in 120 s, and all 14 are proved not to stop and to have
  no undefined C. Their values are checked only in Unicorn. `div` with one register twice is on the edge: alone it
  is proved in 67 s and 72 s, but beside two other provers it took 122 s once and was not finished in 180 s
  another time (2026-12-08, the whole leg with `PROOFS_HARD=180`: 283 proved, 15 open, 1,953 s). A longer limit
  does not settle it; a run of that unit alone does.

What it found, all in floating point, all confirmed in Unicorn and in the wasm build:

1. **Single precision ignores NaN-boxing** (55 forms). A single-precision value lives in the low half of a 64-bit
   register whose high half is all ones; the manual reads any other register as the canonical NaN. `FS` reads the
   low 32 bits whatever the high half holds, so `fadd.s` of a register last written by `fld` (a double) computes
   with half of that double. A compiler does not do this; hand-written code that moves bits through `fmv.d` might.
2. **NaN results are not canonical** (32 forms). The manual's arithmetic returns 0x7fc00000 (or 0x7ff8000000000000)
   for any NaN result. `PS` and `PD` store whatever NaN the host made. In wasm that is not even deterministic: the
   same `.wasm` on the same input gave `fnmadd.d` 0x7ff8000000000000 in one run and 0xfffc000000000000 in another
   (wasm leaves a NaN result's sign and payload to the engine). A program that compares NaN bits (or hashes doubles)
   sees different answers from run to run.
3. **The rounding mode is not used for arithmetic** (32 forms). `fadd.s rtz`, `fcvt.s.l rup`, and the `dyn` forms
   under a `frm` other than round-to-nearest round to nearest. Conversions to integers do use it (`CVT_*`, `RND`).
   Wasm has only round-to-nearest, so this needs software rounding, or a correction step from the exact error.
4. **FCLASS says quiet for a signalling NaN** (2 forms), as `rv64.h`'s own comment says.

No integer form differs: the specification, Unicorn, the lifted C on this host and as wasm agree, and CBMC finds
no state where the lifted C leaves what the manual does not.

**Fixed** (1 and 2, in `rt/linux-rv64/rv64.h` and `tools/multiisa/rv2c/rv2c-rt.h` alike): `FS` and `UNBOX` read a
register whose upper half is not all ones as the canonical NaN; `PS` and `PD` write the canonical NaN for any NaN.
One comparison more per single-precision operand and per result. After the fixes, in Unicorn and as wasm, 34
forms differ (32 rounding, 2 FCLASS), and 38 on this host (4 more: x86-64's `fmin` and `fmax`); `rv64/known.txt`
lists them. The integer forms, and so the proof, do not change.

**Fixed** (3, 4, and x86-64's `fmin`, the same two files and both front ends, `rv64.rs` and `rv2c.py`, which still
write the same C: byte-identical for an ELF of all 450 forms). An operation that rounds (the arithmetic, `fsqrt`,
the fused forms, the conversions to floating point that can be inexact) takes the instruction's `rm` and reads
`frm` for `dyn`. In round-to-nearest, the only mode wasm has and the one programs use, it is the host's operation
and one test of `frm`: on 50 million dependent multiply, add, divide and subtract in Node, no measurable
difference. In the other four (toward zero, down, up, to nearest with ties away) the result rounded to nearest
moves one step when the exact result says so. What says so is the sign of the exact result less the rounded one,
and whether that is a tie, computed exactly from a few doubles: a single's operation is exact in double; a
double's sum by TwoSum, its products by `fma` on the operands' mantissas (`frexp`), so that nothing underflows; a
quotient by the sign of `a - r*b`, a root by that of `a - r*r`; their sum's sign by Shewchuk's grow-expansion.
Plus IEEE 754's rule for an exact zero sum rounding down (-0). `FCLASS` reads the register's bits, not a value
converted to double (which quietens a signalling NaN). `FMIN` and `FMAX` are written out, not libm's.

The forms in Unicorn do not reach the corners (and `rvfspec.h`, on fenv, has no ties-away arithmetic), so
`rv64/rounding.c` tests the slow path alone against this machine's own directed rounding, with RMM from a wider
format (a tie is exact there), on inputs at the edges: subnormal, near overflow, few bits, exponents far apart,
sums that cancel. 112 million operations (each of add, mul, div, sqrt, fma and four conversions, single and double,
four modes) and none differs; five faults planted in it one at a time (no ties, no -0 for a zero `fma`, either
end of `fma`'s exponent gap, TwoSum's error dropped) are each found in 200,000 inputs a mode. After the fixes 0 of
450 forms differ, on this host and as wasm (900,000 runs each); `rv64/known.txt` is empty, and `check.sh` now also
fails when it lists a form that no longer differs.

Not covered for RV64: a proof of the floating-point forms (CBMC's floating point is exact but slow, and the
specification's NaN rules are the part to trust; they are checked in Unicorn only); `fflags`, the exception flags,
which neither the lifter nor the comparison keeps; the CSRs but `frm`; the vector extension; a misaligned atomic
(the manual faults, the lifted code does not); addresses of 4 GiB and over; `ecall` and `fence.i`; and
sequences of instructions. Unicorn's FP is QEMU 5.0's: the runs where it is older than the manual are compared
with `rvfspec.h` alone, so there that file is trusted, not checked.

## The same process on the AArch64 front end (#216)

Pull request #216 adds an AArch64 front end to the lifter (`crates/lifter/src/a64.rs`, a2c ported to Rust, on
Capstone) with its runtime `rt/linux-a64/a64.h`. `tools/proofs/a64` applies leg 1 to it, measured 2026-12-08 on the
host above:

- **The forms.** 1,155, from `a64/gen.py`: add, sub and their flag-setting forms on shifted registers, every
  extension with shifts 0, 2 and 4 and SP, and immediates; adc, sbc, ngc, neg; the eight logical operations on
  shifted registers (LSL, LSR, ASR, ROR) and bitmask immediates; movz, movn, movk at each half-word; every alias of
  SBFM, BFM and UBFM, and the raw encodings on a grid of immr and imms; extr, ror, the shifts by register; clz,
  cls, rbit, rev; every multiply and divide; csel and its aliases, ccmp and ccmn on all 16 conditions; b.cond,
  cbz, cbnz, tbz, tbnz, adr, adrp; 81 loads and stores (each size and sign, unscaled, pre- and post-index, register
  offsets with each extension, pairs, SP as the base, XZR as the data, ldar, ldxr, stlr). Each is one instruction,
  assembled by `llvm-mc`, its word lifted by `lifter --a64-one`.
- **The oracle.** This host has no AArch64 CPU. Unicorn 2.1.4 (QEMU's AArch64 core) stands for it: `a64/emu.c` runs
  each word there, through `a64spec.h` (the manual's pseudocode in C) and through the lifted C, 2,000 states each.
  The specification agrees with Unicorn on all 1,155 forms (2,294,008 runs, 46 s). The lifted C agrees with
  Unicorn on every form it lifts; 8 forms it does not lift (it traps).
- **The proof.** CBMC with the same statement as x86 (registers, flags, next pc, memory; no trap; no undefined C).
  Memory is a 64-byte window at any address below 4 GiB with any content; a byte the lifted code reads or writes
  outside what the manual touches fails the proof. 1,102 proved for every state, 36 not, 17 open; 1,759 s with 2
  at a time. The 17 open are the multiplies and divides other than `mul`: their values are not finished in 120 s,
  and all 17 are proved not to trap and to have no undefined C. Their values are checked only in Unicorn.

What it found, all confirmed in Unicorn (which agrees with the manual each time):

1. **Undefined C in `sbfiz`** (28 forms: `sbfiz` and the `sbfm` encodings Capstone prints as it, at 32 and 64
   bits). The lifter writes `(((i64)(v<<k))>>k)<<lsb`: the field is sign-extended and then shifted left as a signed
   value, which C leaves undefined when it is negative (`sbfm w3, w4, #16, #0` from x4 = 1). clang gives the right
   value today, so the 2,000 runs in Unicorn find nothing; the prover does.
2. **Eight forms not lifted**: `ngcs`, `bfc` (ARMv8.2), `cls`, `smnegl`, `umnegl`, at each width. Capstone decodes
   them and the lifter writes a trap, so a program that uses one stops with "not translated" instead of going
   wrong.

**Fixed** (in `crates/lifter/src/a64.rs` and `tools/multiisa/a2c/a2c.py` alike, so that the two still write the
same C: 1,121 of the forms compared, the branches and `adrp` aside): `sbfiz` shifts the sign-extended field as an
unsigned value; `ngcs`, `bfc`, `cls`, `smnegl` and `umnegl` are lifted (`cls` as `clz` of `x ^ x >> 1` with its top
bit cleared, less one). After the fixes, on #216 merged with main: in Unicorn 0 forms differ and 0 are not lifted
(2,310,000 runs); CBMC proves 1,136 forms, finds none wrong, and does not finish the values of 19 (every multiply
and divide but `mul`), all 19 proved free of traps and undefined C; 1,654 s with 2 at a time. `a64/known.txt` is
empty.

### AArch64 floating point and SIMD

`tools/proofs/a64/fpgen.py` lists 674 more forms, run the same way in Unicorn (`a64/fpemu.c`), measured 2026-12-08:

- **The forms.** 126 scalar floating-point forms, single and double: the arithmetic, `fsqrt`, the seven `frint`,
  the four fused forms, `fcmp` and `fcmpe` (also against `#0.0`), `fcsel` on six conditions, `fmov` of immediates
  and between registers, `fcvtzs` and `fcvtzu` to W, X and the same size, `scvtf` and `ucvtf` from them, with and
  without fraction bits, `fcvt` between single and double. 2 reads of FPCR and FPSR. 514 vector forms on every
  arrangement: integer arithmetic, compares (also against `#0`), shifts, reductions across lanes, `dup`, `ext`,
  `movi`, `mvni`, `orr` and `bic` with immediates, the widening and narrowing forms, `fneg`, `fabs` and `fmov` on
  lanes, the scalar forms on D registers, the moves between lanes and general registers, `tbl`. 32 loads and stores
  of the SIMD&FP registers, with the memory compared.
- **The oracle.** Unicorn with FPCR 0 (round to nearest, no flush to zero, NaNs propagated), as Linux starts a
  process. The 126 scalar forms and `mrs fpcr` also have their statement in `a64fspec.h`, the manual's pseudocode (FPProcessNaNs,
  FPDefaultNaN, FPMulAdd, FPToFixed, FPConvertNaN, FPCompare) in C. It agrees with Unicorn on all of them. The vector
  forms have no statement: Unicorn is the only oracle. Not proved: CBMC's floating point is exact but slow, and the
  spec of the lanes would be the work.
- **The wasm build.** The lifted C is also built as an app's is (wasi-sdk, wasm32, `-O2`, `a64/fpwasm.c`) and run in
  Node from the same states.

What it found, against the lifter on `main` (#216 and the fixes above), in 300 runs a form:

1. **NaN results are the host's** (14 forms: `fadd`, `fmul`, `fdiv`, `fsqrt` and the four fused forms in single
   precision, `fmul`, `fsqrt` and the fused forms in double). Arm takes the first signalling NaN operand quietened,
   else the first quiet one, and makes a positive default NaN; x86-64 makes a negative one and picks its own operand.
   Wasm does not fix a NaN result's bits at all.
2. **`fnmadd` negates the result** (2 of the 14) (`-fma(n, m, a)`), where the manual negates the operands
   (`fma(-n, m, -a)`). The two differ in the sign of a zero and of a NaN.
3. **Not lifted** (35 forms): `fcmp` and `fcmpe` in single precision; `fcvtzu` to W and `fcvtzs`/`fcvtzu` to X
   from single precision; `fcvtzs` and `fcvtzu` to a SIMD&FP register; vector `cls` and `clz`; `cmle` and `cmlt`
   against `#0`; `movi` with `msl`.

**Fixed** (in `rt/linux-a64/a64.h` and `tools/multiisa/a2c/a2c-rt.h`, `a64.rs` and `a2c.py` alike: the same C on all
674 forms). A floating-point result is the host's when it is a number; when it is a NaN, `NANS` and `NAND` make Arm's
from the operands' bits (`FOPS`, `FOPD`, `FOP1S`, `FOP1D`; `FMAS` and `FMAD` for FPMulAdd, with its default NaN for a
quiet NaN addend and infinity times zero). `frint` takes the same path, and `fcvt` keeps the top of a NaN's
payload by hand, because wasm does not. The fused forms negate operands, not the result. The 35 forms are lifted.
After the fixes, on this host (1,348,000 runs, 2,000 per form) and as wasm (202,200 runs), 0 forms differ and 0 are
not lifted; `a64/known.txt` is still empty. `check.sh test` (and so `tests/run.sh a64insn`) runs both, about 2
minutes with the integer forms.

Faults planted one at a time: the host's NaN for `fsqrt` and `frint` is found (on wasm also in `frinta`, which on
this host keeps the NaN); a negative default NaN in the lifted C, or in the statement, is found in 3 forms. Two are
not found: `FMAS` without its quiet-NaN condition (it needs a signalling NaN addend with infinity times zero, which
random states do not reach), and `fcvt` by plain conversion (x86-64 and V8 both keep the payload, which wasm does
not promise).

Not lifted, outside the list: scalar `fmin`, `fmax`, `fminnm`, `fmaxnm`, `fnmul`, `fabd`, `fccmp` and the
conversions that round (`fcvtas`, `fcvtms`, `fcvtns`, `fcvtps` and their unsigned forms); vector floating-point
arithmetic, `fmla`, the `fcm` compares and the conversions; `sqadd` and the other saturating, halving and rounding
forms, `trn1` and `trn2`, `sli` and `sri`, the widening adds and subtracts, `tbx`, `ld1` and `st1` of several
registers, `ld2` and `st2`. A program that runs one stops with "not translated".

Not covered for AArch64: FPCR (`msr fpcr` is ignored and `mrs fpcr` reads 0, so a program that sets another
rounding mode, flush to zero or the default-NaN mode runs with FPCR 0) and FPSR's exception flags; `stxr`
(Unicorn's exclusive monitor fails a store with no load before it, as the manual says; the lifter's always succeeds,
which is right for one thread after its `ldxr`); an `ldar`, `ldxr` or `stlr` not aligned to its size (the manual
faults, the lifted code does not; such states are outside the statement); addresses of 4 GiB and over (the lifted
code's memory is 32 bits); system registers, `svc`, calls and returns; and sequences of instructions.

## 32-bit code and DOS programs (insn32)

The lifter's 32-bit path (`insn32` in `crates/lifter/src/main.rs`) lifts Windows programs (PE32) and DOS programs
(Watcom's LE behind a DOS extender, `crates/lifter/src/dos.rs`). A DOS program here is 32-bit protected-mode code,
not real mode: no 16-bit lifter exists, and its 16-bit operations are 32-bit code's with an operand-size prefix.
#217 changed templates of both (the division's stop, `idiv` without undefined C, the rotates' CF, `shld` and `shrd`,
the DOS rewrite of the stop into `{dos_divide_error(...);}else{...}`) with no test of either. `tools/proofs/x86`
now tests them (`gen32.py`, `x86spec32.h`, `native32.c`, `call32.s`, `native32.sh`; `tests/run.sh insn32`, a
default step), measured 2026-12-08 on an Intel Xeon @ 2.90 GHz, Linux 6.18.56:

- **The forms.** 1,419 of 8, 16 and 32 bits: gen.py's groups, without 64-bit operands, plus `rcl` and `rcr` by CL,
  by 1 and by counts past the width (then lifted in 32-bit code only; in 64-bit code since 2026-12-25), `shld` and `shrd` by 0, `bts`, `btr`, `btc`,
  `xadd`, `cmpxchg`, the one-byte `inc` and `dec`, `lea` that wraps at 4 GiB, divisions after `xor edx, edx`, `cdq`,
  `cwd` and `cbw`, `push` and `pop`, `pushfd` and `popfd`, `loop`, `loope`, `loopne` and `jecxz`. The flags go in
  by `cmp ebp, 0x80000000; sahf` and come out by `mov ebp, eax; lahf; seto al` (32-bit code has no R8 to R11).
- **The programs.** The forms are assembled once (clang for `i686-pc-windows-msvc`), linked by lld-link as a PE32 at
  0x20000000, and the same bytes are written into an LE (`gen32.py le`, as `tests/dos.sh` makes one) whose object
  the lifter places at the same address. An entry calls every form, so each is a function of its own in both. The
  lifter lifts both as it lifts any program; both lifts leave no instruction unlifted.
- **The oracle.** This machine's CPU, in 32-bit mode. A 64-bit Linux process can run 32-bit code: Linux gives every
  process a 32-bit code segment (selector 0x23) beside its 64-bit one, and a far return switches between them
  (`call32.s`). A #DE in 32-bit mode comes back as SIGFPE. No Unicorn is needed.
- **The runs.** `native32.c` runs each form from 2,000 register states on the CPU, through `x86spec.h` (its
  operations, unchanged: `x_rotate` had RCL and RCR from the manual already) and through the lifted C of each
  program with the real `rt/cpu.h`. The DOS program's divide error is run twice: once as a stop, once resuming
  after the instruction as Daggerfall's handler does, when the registers and flags must be those from before the
  division. 2,838,000 runs per program, 6,931 of them a #DE; 30 s for the step with the lifting and compiling.

Found: nothing. The specification agrees with the CPU on all 1,419 forms, and the lifted C of both programs agrees
with the CPU on all of them, including the 12 division forms on the DOS handler's way on: #217's changes hold in
32-bit code and in a DOS program. 20,000 states per form with two other seeds found nothing either. Planted faults
show the step can fail: `rcl##N` setting OF to the result's top bit alone fails 11 forms in both programs (`rcl` and
a condition read after one); the 32-bit
`div`'s stop put back to `if(!d)` (as before #217) fails `div32` in both; a DOS handler that changes EDX on its way
back fails the 12 division forms of the DOS program. `known32.txt` is empty.

### Memory, and the 32-bit forms as wasm (2026-12-09)

The step above ran registers only, and only the lifted C built for this machine. Now:

- **A memory window.** 4 KiB at 0x100000 (`run32.h`), the same address on all sides. On the CPU and in the native
  build a guest address is a host pointer: `native32.c` maps the window there with `MAP_FIXED_NOREPLACE`. As wasm a
  guest address is an offset in linear memory (`rt/cpu.h` `GM`, `rt_gm_base` 0): `wasm32.c` is linked with
  `--no-stack-first --global-base=2 MiB`, so the window is memory nothing else uses, and it checks that at start.
  The first KiB is the stack (ESP starts at 0x100300, where the return address is), the rest data: random bytes, a
  run of zeros and one of 0x5a for the string compares. Every run starts from the same bytes (the test function's
  address below ESP, as `call32.s` leaves it); after it the window is compared and put back. The stack is compared
  as any other byte, so the four stack forms of the first step (`push_pop32`, `pushfd`, ...) now say what they push.
- **Registers by kind.** A form names what some registers hold (gen32.py `SET`): an address in the data (any byte,
  or aligned to 4), one plus 2 GiB, 1 GiB plus a small index (so that the address wraps at 4 GiB), a count (0 one
  time in eight), a bit offset of up to 600 either way, EDI a few bytes from ESI (an overlapping copy), what a scan
  looks for, and EAX equal to the operand half the time (so that `cmpxchg` exchanges).
- **406 forms more**, 1,825 in all: addressing modes (base, disp8 and disp32 both ways, index times 1, 2, 4 and 8,
  index without a base, an address alone, EBP and ESP as the base, and two that wrap at 4 GiB), loads and stores of 8,
  16 and 32 bits, the `moffs` forms on EAX, `movzx`, `movsx` and `xlatb` from memory (52); the ALU group on memory
  both ways and with immediates, `inc`, `dec`, `neg`, `not` (94); shifts and rotates of memory by CL, 1 and 3, `shld`
  and `shrd` into memory (71); `mul`, `imul`, `div`, `idiv` of memory (18); `bt`, `bts`, `btr`, `btc` with a register
  offset that reaches past the operand and with an immediate, `bsf`, `bsr`, `popcnt`, `cmovcc` and `setcc` with memory
  (30); `xchg`, `xadd`, `cmpxchg` with memory, plain and with `lock`, and the `lock` forms of the ALU group and of
  `bts`, `btr`, `btc`, on aligned operands, and six on any byte (43); `push` and `pop` of memory and of immediates,
  `push esp`, `pop` to an address on ESP, `pushad`, `popad`, `pushfd` to memory, `leave`, `enter` at levels 0, 1, 2
  and 3, a call to a label of the function and its `ret` and `ret 8` (20); `movs`, `stos`, `lods`, `cmps`, `scas` at
  bytes, words and dwords, alone and with `rep`, `repe` and `repne`, DF clear and set, and `rep movs` onto itself
  both ways (78). Both lifts still leave no instruction unlifted.
- **The specification** gained memory (`x86spec32.h`: `x_ld`, `x_st`, `x_push`, `x_pop`, PUSHAD and POPAD, ENTER and
  LEAVE, BT and the rest on memory, and the manual's loop of the string instructions); an access outside the window
  is a mistake of the form and fails the step.
- **As wasm.** Each program's lifted C is built as `crates/pisco/src/build.rs` builds a 32-bit program's (wasm32 with
  threads and atomics, `-O2`, `-fno-strict-aliasing`, `GUEST_BITS=32`, and `GUEST_DOS` with
  `-fno-delete-null-pointer-checks` for the LE), in a translation unit of its own as an app's is (its memory goes
  through `rt_gm_base`), and run in Node from the same states (`native32 runs | node wasm32.mjs | native32 random`).
  `wasm32.c` is a reactor: a trap of wasm's own ends that run only (`wasm32.mjs` puts the stack pointer back), and
  shows as a stop. A DOS program's `ret` reads the byte at its return address, so the DOS build's memory reaches the
  code's addresses (520 MiB, reserved, not used: 63 MB resident).

Measured 2026-12-09 on the same Xeon, shared with other work: 3,650,000 runs per program and build, 12,434 of them
a #DE (run twice in the DOS program); the specification agrees with the CPU on every form. The step took 3.5 minutes
there, 137 s of CPU (30 s before): the two wasm builds at `-O2` take about 25 s each, and the wasm runs as long
again.

Found: one kind, listed in `known32.txt`. **An atomic access that is not aligned traps in wasm.** The lifter writes
`xchg` with memory, `xadd`, `cmpxchg` and the `lock` forms as C11 atomics, and wasm's atomics must be aligned to their
size; the CPU does them at any address. `xchg32_mu`, `xchg16_mu`, `xadd32_mu`, `cmpxchg32_mu`, `lock_add32_mu` and
`lock_bts32_mu` stop the Windows program's build as wasm ("operation does not support unaligned accesses") where the
CPU and the native build go on. The DOS program's build runs them: `rt/cpu.h` makes a DOS program's atomics plain
accesses (one thread). The same forms on an aligned operand agree. Fixed since: an operand that is not aligned goes
to `rt/cpu.h` `lock_mis` ([Triage](#triage-2026-12-09)). Five forms more (2026-12-12), `lock_sub32_mu`,
`lock_and32_mu`, `lock_xor32_mu`, `lock_xadd16_mu` and `cmpxchg16_mu`, reach its other arms: with the six alone, a
fault planted in the sub, and and xor arms passed; with them it fails the three forms as wasm. Everything else agrees with the CPU, on both
programs and both builds: the addressing modes and their wrap at 4 GiB, the bit offsets past the operand, the string
instructions in both directions, with a count of 0 and onto themselves, `enter` at level 3, the DOS handler's resume
after a division of memory.

Planted faults show the window is compared: `rep_movs` copying downwards when DF is clear (a scratch `rt/cpu.h`)
fails the 12 `rep movs` forms in both programs, native and as wasm; the same copy one byte short fails 6 of them as
`memory` alone; `+0x7f` changed to `+0x7e` in the lifted C of `store32_disp8` fails it as `memory`; PUSHAD's
specification pushing ESP as it goes fails `pushad` as a specification difference.

Not covered for 32-bit code: MMX and SSE (the x87: below); `cmpxchg8b`, which the lifter does not lift in 32-bit
code; string instructions with 16-bit addresses or an FS or GS source, and `ins` and `outs` (not lifted); calls and
jumps through registers or memory (the harness has no dispatcher: `rt_call` stops a run); `pop esp`; self-modifying
stores to code; two threads (the `lock` forms run in one); the BCD instructions (`aaa`, `daa` and the rest), `salc`,
`into` and `bound`, which the lifter does not lift (function discovery takes them for data); `tzcnt` and `lzcnt`,
lifted as `bsf` and `bsr` on purpose (an old CPU runs them so); `jcxz` and `loop` on CX, not lifted; FS-relative
addresses. No proof: the forms run against the CPU only (CBMC on them would need a harness of 8 registers, the window
and the DOS calls; not done).

### x87 (2026-12-09)

Narbacular Drop and Tag compute with the x87 only, under Direct3D 9's control word (0x07F: 24-bit precision), and
convert with `_ftol`. The lifted C keeps the x87's registers as doubles (`rt/cpu.h`: `fpx`, `fprec` for PC=00 as a
cast to float, `fround` for RC in `fist` and `frndint`, `f80_load` and `f80_store` at the 80-bit format's edges).
`insn32` now runs the x87 too:

- **The state.** A run's record (`run32.h`) carries the control word, the status word, TOP, the eight registers as
  80-bit images and a 16-byte `SLOT` in the window for the memory operand. `call32.s` loads them into the CPU by
  `fxrstor` before the test function and saves them by `fxsave` after; the host's x87 is saved first and put back.
  The lifted C gets the same state through `f80_load` (so as doubles) and gives it back through `f80_store`. Each
  form's states start from its control word; TOP is random, ST(0) to ST(3) hold values, ST(4) to ST(7) are empty,
  C0, C2 and C3 are random and C1 is 0.
- **The values.** By kind, per form: doubles of exponent -40 to 40 (most forms), NaNs with payloads, the default
  NaN, doubles of the whole range, integer limits and halves (`fist`, `_ftol`), and each transcendental's domain
  (around multiples of pi/2 and up to 2^63 for the trig, |x| < 1 for `f2xm1`, the operands of `fyl2x`, `fyl2xp1`,
  `fpatan`, `fprem`, `fscale`). `SLOT` holds a float, a double, an 80-bit value, an integer of 16, 32 or 64 bits or
  a control word.
- **The forms**, 267 of them, one `x87(...)` line each in `gen32.py`: under each of 0x27F (a Windows thread's: 53
  bits, to nearest), 0x07F (24 bits) and 0xE7F (toward zero), the six arithmetic operations in seven forms each
  (ST(0), ST(i); ST(i), ST(0); the popping form; m32; m64; m16int; m32int), `fsqrt`, `frndint`, `fst` and `fstp` m32
  and m64, `fist` m16 and m32, `fistp` m16, m32 and m64, and the five constants (pi, log2(10), log2(e), log10(2),
  ln(2): rounded by RC); at 0x27F only, `fisttp`, `fstp` m80, the loads (`fld` of ST(i), m32, m64, m80, `fild` m16,
  m32, m64, `fld1`, `fldz`, and round trips through m64, m64int and m80), `fxch`, `fchs`, `fabs`, `fincstp`,
  `fdecstp`, `ffree`, `ffreep`, `fnop`, `fxtract`, `fprem`, `fprem1`, `fscale`, the eight `fcmovcc`, `fcom`,
  `fcomp`, `fcompp`, `fucom`, `fucomp`, `fucompp`, `ficom`, `ficomp`, `ftst` each followed by `fnstsw ax` and `sahf`,
  `fcomi`, `fcomip`, `fucomi`, `fucomip`, `fxam`, the eight transcendentals, `fnstcw`, `fldcw`, `fnstsw`, `fninit`,
  `fnclex`, `fnstenv` with `fldenv`, `fnsave` with `frstor`, `fxsave` with `fxrstor`; 17 edge forms (the four
  operations, `fsqrt` and `fchs` on NaNs with payloads, the operations over a double's whole range at 53 and 24
  bits, `fcom` of a NaN, `fst` m32 and `fistp` m32 out of range); and `_ftol` as Visual C++ 6 writes it at 0x27F and
  0x07F.
- **The specification.** `x87spec.h`, from the manual: a soft float on 80-bit values with one rounding to 24, 53 or
  64 bits by PC and RC and a 15-bit exponent at every precision, the NaN rules of volume 1's Table 4-7 (of two
  NaNs the larger significand, the positive one when equal, as the CPU does), the condition codes of each
  instruction, `fprem` and `fprem1` partial when the exponents differ by 64 or more. The transcendentals are this
  machine's `long double` library after an exact reduction by the 66-bit pi/2 the manual describes (8.3.10), and
  agree with the CPU within 2^-58 relative: both are within about an ulp of 64 bits of the same reduced function.
- **The comparison.** The specification against the CPU: every bit of the registers, the status word but its
  exception flags, the control word. The lifted C against the CPU: as doubles, the CPU's registers rounded to 53
  bits with their exponent kept (so a value past a double's range differs), C1 and the exception flags masked (the
  lifted C keeps neither), the tag word not compared (empty registers are not compared); the transcendentals within
  2^-50, a few ulps of a double, since the C library and the CPU each round once. A difference in the x87 alone is
  kind `x87`, in the window kind `memory`. Where a register differs, `native32.c` runs the specification again with
  each arithmetic result rounded as `rt/cpu.h`'s design rounds it, from the exact result to a double, then at PC=00
  to a float, and names two kinds by the value (since 2026-12-12, below): `x87dr` when the register is that value
  with the x87's exponent (the double rounding at 24 bits alone), `x87range` when it is that value with a double's
  exponent range (a float's after it at PC=00) and the x87's exponent gives another.

Measured 2026-12-09 on the same Xeon, shared: 2,092 forms, 4,184,000 runs per program and build; the step takes 3 to
4.5 minutes, 175 s of CPU. The specification agrees with the CPU on all 267 x87 forms. Both lifts leave no instruction
unlifted. The lifted C differs from the CPU in 71 x87 forms in both programs, native and as wasm (75, and one more as
wasm, before `fisttp` and `fprem` were fixed: [Triage](#triage-2026-12-09)). They are listed in `known32.txt` by
class, each with a line that shows one; 59 forms by name, and two classes for any form, told by the value
([below](#classes-by-the-value-2026-12-12)):

| Class | Forms | Example (`out/insn32/native32-win case ...`) |
|---|---|---|
| RC ignored: arithmetic and `fst` m32 round to nearest whatever RC says (`fist`, `fistp`, `frndint` honour it) | 45 at 0xE7F | `fadd_st2_st0_rz @2` |
| Double rounding at 24 bits: a double, then a float (kind `x87dr`) | any arithmetic form at 0x07F: 5 in the default 2,000 states, 16 in 20,000 | `fiadd_m32i_p24 @253`: 2.8e-12 + 16777217, the CPU 16777218, the lifted C 16777216 |
| The exponent's range: a double's (a float's at 24 bits) where the x87 keeps 15 bits (kind `x87range`) | any form: the 8 edge forms, 7 of them in 2,000 states | `fadd_range @281`: DBL_MAX + 3.9e304, the CPU 1.798e308, the lifted C inf; `fdiv_range_p24 @0`: the CPU -1.2e-211, the lifted C -0 |
| 80 bits through a double: `fld` m80, `fstp` m80 | 1 | `fld_fstp_m80 @3` |
| `fild` m64 above 2^53: `fild`, `fistp` m64 (a compiler's 8-byte copy) changes the value | 1 | `fild_fistp_m64 @7`: the low byte, the CPU fb, the lifted C 00 |
| NaN payloads: a NaN in is the default NaN, which of two NaNs comes out is C's, an SNaN copied through m64 is not quieted | 7 | `fmul_nan @0`; `fld_fstp_m64 @1` |
| `fscale` out of range: `ldexp` of `(int)` of an infinite or NaN ST(1), and a result past a double's range | 1 | `fscale @4`: -38050 * 2^1023, the CPU -3.4e312, the lifted C -inf |
| The transcendentals: the C library reduces exactly, the CPU by a 66-bit pi, so near a multiple of pi/2 the results differ past 2^-50; `fptan` of an infinity pushes 1, not the NaN | 4 | `fcos @3`: 3*pi/2 as a double, the CPU -1.836909e-16, the lifted C -1.836970e-16 |

Everything else agrees: all forms on values of a program's size at 0x27F, `_ftol` at 0x27F and 0x07F, `fist` and
`fistp` under all three control words, the compares and their flags through `fnstsw ax` and `sahf`, `fcomi`,
`fxam`, `fcmovcc`, `fxtract`, `fpatan`, `f2xm1`, `fyl2x`, `fyl2xp1`, the constants, the environment and the save
forms. glibc's and musl's transcendentals agree within the bound: native and wasm give the same results.

What the games can reach. At 0x07F the double rounding is rare (1 to 12 of 2,000 states, with operands of few
bits) and changes the last bit of a float; the float's exponent range is met only by results past 3.4e38 or below
1.2e-38. Either can change a game's float in its last bit or turn a tiny value into 0. The transcendentals differ
only near multiples of pi/2, in the last digits. `_ftol` agrees: `fistp` honours RC, and arithmetic under RC
toward zero happens only in code that computes while `_ftol`'s control word is set, which `_ftol` does not. NaN
payloads, integers past 2^53 and `fscale` by infinities are
unlikely in these games.

Planted faults show the step can fail: `fist` rounding to nearest whatever RC says (a scratch `rt/cpu.h`) fails
`fist` and `fistp` at 0xE7F and both `_ftol` forms; `fcom` setting the flags of greater-than wrong fails 14 compare
forms.

#### Classes by the value (2026-12-12)

The nightly runs `insn32` from 20,000 states a form. On 2026-12-10 and 2026-12-11 it failed (issue #267): 11 more
forms at 0x07F met the double rounding (`fadd_m32_p24`, `fsub_m32_p24`, `fsubr_m32_p24`, `fimul_m32i_p24`, the six
`fdiv` and `fdivr` forms on registers, `fdivr_m64_p24`) and `fsub_range` the exponent's range, in both programs and
both builds. The list named forms: the 2,000 states of the default run had met only 5 and 7 of them. Listing every
form that can meet them would not do: the list must name only forms that differ (else the default run fails, the
"gone" check), and a line for a form also lets any other difference of that kind in it pass.

So `native32.c` now tells these two by the value. Where a register differs, it runs the specification again with
`x87spec.h`'s rounding replaced (`xf_reg_as`): each arithmetic result goes from the exact value to 53 bits, then at
PC=00 to 24, as `rt/cpu.h` rounds (`fpx` is a double, `fprec` a cast to float), once with the x87's exponent range
and once with a double's (a float's for the second rounding). `x87dr` is a register equal to the first where a
result was rounded at PC=00 (the control word as it stood at that instruction), `x87range` one equal to the second
where the two differ; anything else stays `x87`. `known32.txt` allows each in every form with one class line
(`* * * x87dr`, `* * * x87range`), which the "gone" check does not ask, as `known.txt`'s `either`. The model takes
the CPU's inputs and the CPU's RC, so the forms under RC toward zero, NaN payloads, 80-bit and 64-bit integer
operands, `fscale` and the transcendentals stay listed by name.

Measured (this 4-core Xeon, shared): the default run (2,000 states) 2 min 47 s, 71 forms differ in each program
natively, as before; 12 of them now `x87dr` (5) or `x87range` (7), the other 59 listed by name. From 20,000 states,
10 minutes: 83 forms differ natively, 16 `x87dr` and 8 `x87range`, the nightly's 12 among them, and the step passes
in all four (each program, native and as wasm). The nightly now gives `insn` and `insn32` a seed of the date
(`PROOFS_SEED`), as it gave `insnseq`: from the seeds 20261212 and 20261213, 20,000 states, `insn32` passes (17 and
16 forms `x87dr`, 8 `x87range` each), and `insn` passes once its specification's FTZ was put right ([SSE and AVX
forms](#sse-and-avx-forms): the first new seed met a case the fixed one never had). Planted in a scratch `rt/cpu.h`, faults in `fprec` that are not the
double rounding fail the step in all four, as `x87` in the forms at 0x07F (the 42 arithmetic forms, `fsqrt` and
the four `*_range_p24`): no float rounding at PC=00 (53 bits) and the float rounded toward zero fail 47 forms, one
ulp up in a float of 256 (its low byte 0x5a) 46.

Not covered for the x87: `fbld` and `fbstp` (packed BCD, not lifted); unmasked exceptions and the exception flags
(the lifted C keeps none); stack overflow and underflow (the lifted C keeps no tags: an empty register is a value);
the tag word, the instruction and operand pointers and the opcode in `fnstenv`, `fnsave` and `fxsave` (written
over by the test function); denormal inputs to the transcendentals beyond what the domains give; the x87 mixed
with MMX.

## SSE and AVX forms

The lifter's SSE and AVX semantics (`crates/lifter/src/main.rs`, `avx.rs`, `rt/cpu.h`, `rt/avx.h`) are wasm SIMD
underneath, so they are tested as wasm: `tests/run.sh insn` runs them on the CPU and in Node from the same states.
The forms are `gen.py`'s, with `vec=True`; they are not proved (CBMC reads no `x86sse.h`).

- **The state.** A run carries the sixteen registers, YMM0-15 and MXCSR in and out (`run.h`). `call.s` loads XMM and
  the YMM upper halves (`vinsertf128`) and MXCSR before the test function and stores them after, so the step needs a
  CPU with AVX2. A form may name the MXCSR its states start from (`mxcsr=`; else 0x1f80).
- **The values.** Each vector register is random bytes, floats or doubles (zeros of both signs, infinities, quiet
  and signalling NaNs with payloads, denormals, the largest normals, the integer limits a conversion meets, halves,
  small numbers, numbers near 1), integer lanes of one width at their edges (0x80, 0x7f, 0x8000, ...), small numbers
  (shift counts, shuffle indices), or a few values so that lanes are equal; XMM2 is now and then XMM1, whole or lane
  for lane. Each form's states come from a sequence of its own, and `native show <form> <vector>` makes one again.
- **The specification.** `x86sse.h`, from the manual: a legacy SSE instruction leaves bits 128 and up, a VEX.128 one
  clears them. MXCSR's six exception flags are not compared: the lifted code keeps none and the specification does
  not compute them. FTZ flushes a result that is tiny after rounding (the manual's rule, volume 1 4.9.1.5: "the
  result of rounding with unbounded exponent ... is non-zero and tiny"; this CPU's too, measured): rounded as though
  the exponent had no lower bound, below the smallest normal. Until 2026-12-12 it flushed only a denormal result,
  against the manual, and missed the one case where the two rules differ: a result held by the format's 24 or 53
  bits just below the smallest normal, which the denormals' coarser spacing rounds up to it. `mulps` of 0x00ffffff
  by 0.5 with FTZ is (1 - 2^-24) 2^-126: the CPU gives 0, the old specification 0x00800000. The first nightly from
  another seed met it once in 58 million runs; `mulss`, `divss`, `vfmadd231ss`, `cvtsd2ss` and their double forms
  all flush it.
- **The comparison.** Every byte of every vector register and MXCSR, besides the registers. A difference in which
  each lane that differs is a NaN on both sides is reported as kind `nan` (the NaN's sign or payload), apart from
  `result` and `stop`; `known.txt` lists a form with its kind, `wasm` for the wasm build alone, and `either` where
  it differs as the compiler chooses. The lifted C built for this machine runs a vector helper that is wasm SIMD as
  a stop (the stub `wasm_simd128.h`): such a form is compared as wasm only, and the summary line counts them.

Measured 2026-12-08 (Intel Xeon @ 2.90 GHz):

| Group | Forms | Found |
|---|---|---|
| moves (`movaps` ... `movdqu`, `movd` and `movq` both ways, `movss`, `movsd`, `movhlps`, `movlhps`) | 16 | nothing |
| bitwise (`pand`, `pandn`, `por`, `pxor` and the `ps`, `pd` forms; `pxor xmm1, xmm1`) | 14 | nothing |
| arithmetic: `add`, `sub`, `mul`, `div`, `min`, `max`, `sqrt` of `ps`, `pd`, `ss`, `sd`; `addps xmm1, xmm1` | 30 | 1: two NaNs (listed) |
| comparisons: `cmpps` ... `cmpsd` with the 8 predicates, `ucomiss`, `comiss`, `ucomisd`, `comisd` | 36 | nothing |
| conversions: `cvtsi2ss` ... `cvttsd2si` at 32 and 64 bits, `cvtss2sd`, `cvtsd2ss`, `cvtps2pd`, `cvtpd2ps`, `cvtdq2ps`, `cvtdq2pd`, `cvt(t)ps2dq`, `cvt(t)pd2dq`; `rcpps`, `rcpss`, `rsqrtps`, `rsqrtss`; `roundps` ... `roundsd` with imm 0-4 and 9 | 50 | 2: RC ignored (fixed); RCP at the edges (listed) |
| the same with MXCSR rounding down, up or toward zero, or FTZ, or DAZ | 60 | 3: RC, FTZ, DAZ in arithmetic (listed) |
| integer arithmetic: `padd`, `psub` (wrapping, signed and unsigned saturation), `pavg`, `pcmpeq`, `pcmpgt`, `pmullw`, `pmulhw`, `pmulhuw`, `pmuludq`, `pmaddwd`, `psadbw`, `pminub`, `pmaxub`, `pminsw`, `pmaxsw`; `packsswb`, `packssdw`, `packuswb`, `punpckl`/`h` at four widths, `unpcklps` ... `unpckhpd` | 50 | nothing |
| shifts: `psll`, `psrl`, `psra` of words, dwords, quadwords by 0, 1, half, width - 1, width and 200, and by XMM2; `pslldq`, `psrldq` by 0 to 200 | 68 | nothing |
| shuffles: `pshufd`, `pshuflw`, `pshufhw`, `shufps`, `shufpd` with several immediates, `pmovmskb`, `movmskps`, `movmskpd`, `pextrw`, `pinsrw` | 35 | nothing |
| SSE3: `addsubps`, `addsubpd`, `haddps` ... `hsubpd`, `movddup`, `movshdup`, `movsldup` | 9 | 7: two NaNs as wasm (listed) |
| SSSE3: `pabs`, `psign`, `phadd`, `phsub` (and saturating), `pmaddubsw`, `pmulhrsw`, `pshufb`, `palignr` by 0 to 0xc8 | 26 | nothing |
| SSE4.1: `pmin`/`pmax` at the new widths, `pmulld`, `pmuldq`, `pcmpeqq`, `pcmpgtq` (SSE4.2), `packusdw`, `pmovsx`, `pmovzx`, `blendps` ... `pblendvb`, `insertps`, `extractps`, `pextrb` ... `pinsrq`, `ptest`, `phminposuw`, `dpps`, `dppd`, `pclmulqdq` | 89 | 5: `dpps`, `dppd` (fixed) |
| SSE4.2: `crc32` at four widths; `pcmpestri`, `pcmpistri`, `pcmpestrm`, `pcmpistrm` with each element format, aggregation and polarity, both index ends and mask shapes, and with REX.W | 52 | 6: `pcmpestri` with REX.W not lifted (fixed) |
| AVX moves: `vmovaps` ... `vmovdqu` at 128 and 256 bits, `vmovss`, `vmovsd`, `vmovd`, `vmovq`, `vmovhlps`, `vmovlhps`, `vmovddup`, `vmovshdup`, `vmovsldup`, `vzeroupper`, `vzeroall`; a VEX.256 result then a legacy SSE write | 30 | 8: `vmovddup` ymm (fixed) |
| AVX bitwise at 128 and 256 bits | 24 | nothing |
| AVX arithmetic: `vadd` ... `vsqrt` of `ps`, `pd` at both widths and `ss`, `sd`; `vhaddps` ... `vhsubpd`, `vaddsubps`, `vaddsubpd` | 54 | 10: `vaddsubpd`, `vhsubpd` not lifted (fixed) |
| AVX compares: `vcmpps` with all 32 predicates, ten of them for `vcmppd`, the 256-bit and the scalar forms; `vucomiss` ... `vcomisd` | 86 | nothing |
| AVX conversions: `vcvt*` at both widths and the scalars, `vround*`, `vrcpps`, `vrsqrtps` and scalars | 64 | RCP at the edges (listed, as 3) |
| the same, and `vaddps` and `vfmadd213ps`, under MXCSR's other modes | 29 | RC, FTZ, DAZ in arithmetic (listed, as 4) |
| AVX2 integer: every SSE2 to SSE4.1 operation above as VEX.128 and VEX.256 | 160 | nothing |
| AVX2 with an immediate: the byte shifts, `vpshufd` ... `vshufpd`, `vpalignr`, the blends, `vpclmulqdq` (128 bits) | 122 | 10: `vpclmulqdq` not lifted (fixed) |
| AVX2 shifts: by an immediate, by XMM3, and `vpsllv`, `vpsrlv`, `vpsravd` by each lane's own count | 90 | nothing |
| permutes and the rest: `vpermilps`, `vpermilpd` (immediate and variable), `vperm2f128`, `vperm2i128`, `vpermd`, `vpermps`, `vpermq`, `vpermpd`, broadcasts from a register, `vinsertf128` ... `vextracti128`, `vpblendd`, `vptest`, `vtestps`, `vtestpd`, `vpmovmskb`, `vmovmskps`, `vmovmskpd`, `vpmovsx`, `vpmovzx` at 256 bits, `vdpps`, `vpinsr`, `vpextr`, `vinsertps`, `vphminposuw` | 141 | 9: `vmovmskpd` xmm (fixed); 10: `vpermilpd` by a register not lifted (fixed) |
| FMA3: `vfmadd`, `vfmsub`, `vfnmadd` in the 132, 213 and 231 orders, `vfnmsub`, `vfmaddsub`, `vfmsubadd` (213), of `ps`, `pd` at both widths and `ss`, `sd` | 68 | 11: not fused (listed) |

The specification agrees with the CPU in all 1,403 forms, the approximations within the manual's bound (and RCP's
flush where the manual says it is sure). The lifted C agrees with the CPU but for these, the same as wasm and built
for this machine:

1. **Two NaN sources** (`addps`, `addpd`, `mulps`, `mulpd`; kind `nan`). The CPU returns the first source's NaN made
   quiet; the lifted C, `X[d].ps + s.ps`, returns the second's: clang swaps the operands of a commutative operation,
   which C allows (`a + b` has no order for NaNs). From XMM1 = 0xffffffff and XMM2 = 0x7f800001 in a lane, the CPU
   leaves 0xffffffff, the lifted C 0x7fc00001. Not wasm's freedom: V8 runs `f32x4.add` as `addps` in the order it is
   given. Listed, not fixed: a fix is a test per operation, and a program that tells two NaNs apart by payload is
   rare. The scalar forms, `min`, `max` (`a < b ? a : b`) and the conversions return the CPU's NaN everywhere.
2. **The rounding mode in conversions** (`cvtss2si`, `cvtsd2si`, `cvtps2dq`, `cvtpd2dq`, `cvtps2pi`, and `roundps`
   ... `roundsd` with imm bit 2). The CPU rounds as MXCSR.RC says; the lifted C rounded to nearest (`rint`), though
   the AVX forms read RC already. With RC = down and 1.5 the CPU gives 1, the lifted C gave 2. *Fixed*: `sse_rint`,
   `cvtps2dq`, `cvtpd2dq` in `rt/cpu.h` test RC and take an out-of-line path when it is not 0; `sse_round` reads
   MXCSR only for imm bit 2, known when lifting. Cost, measured as wasm in Node (min of 12 runs of 10^8): a scalar
   conversion 0.67 to 0.89 ns, `cvtps2dq` 0.65 to 0.77 ns; the fast path is 6 wasm instructions more (a load of
   MXCSR, a test, a branch) and `cvtps2dq` stays `f32x4.nearest` and `i32x4.trunc_sat_f32x4_s`. A first try that
   switched on RC per lane made clang scalarise `cvtps2dq` (64 instructions to 238): the test is per instruction.
3. **RCP and RSQRT at the edges** (`rcpps`, `rcpss`, `rsqrtps`, `rsqrtss`). The lifted C is `1/x` and `1/sqrt(x)`,
   within the bound everywhere, but a denormal source is no zero to it and a tiny result is not flushed: `rcpss` of
   0x00400000 gives 0x7f000000 (the CPU: infinity), `rcpps` of 0xff00ff80 gives the denormal 0x803f813d (the CPU:
   -0), `rsqrtss` of -0x10 (a negative denormal) gives the default NaN (the CPU: -infinity). Listed: a fix is two
   operations per lane, and the CPU's own bits differ between Intel and AMD.
4. **MXCSR's other modes in arithmetic** (36 of the 60 forms). The lifted C rounds to nearest and keeps denormals:
   wasm has no other rounding and no flush, and each would be a slow path per operation. `addps` with FTZ from two
   denormals 0x42 gives 0x84 (the CPU: 0); `ucomiss` with DAZ of a denormal against 0 says less (the CPU: equal);
   `cvtsi2ss`, `cvtsd2ss`, `cvtdq2ps` round to nearest whatever RC says. Listed. The truncating conversions and
   `roundps` with an immediate mode are right under any RC.

A fault planted in `cvt_f2i32` (2^31 taken as in range) fails 21 conversion forms as wasm and none built for this
machine, where the C conversion of 2^31 happens to give the CPU's indefinite: the run as wasm is the one that counts.
The SSE2 integer forms agree everywhere, as wasm and (for the 128 whose helpers are no wasm SIMD) built for this
machine. Faults planted in `psrad` (a count past 31 taken as 30) and in `packuswb` (signed saturation) fail
`psrad` by 32, by 200 and by XMM2, and `packuswb`.

In the SSE3 to SSE4.2 forms:

5. **`dpps` and `dppd`** summed the picked products in a running sum from +0.0. The manual adds them in pairs,
   (p0 + p1) + (p2 + p3), and a running sum rounds otherwise and turns a sum of -0.0s into +0.0: `dppd` 0x33 with
   two products of -0 gave +0 (the CPU: -0), `dpps` 0xf1 gave 0x027e33dd (the CPU: 0x027e33de). *Fixed* in
   `rt/cpu.h`, the same number of operations. Which NaN the CPU returns from `dpps` differs from lane to lane and is not the manual's
   order: the specification calls a NaN result's sign and payload undefined.
6. **`pcmpestri` and `pcmpestrm` with REX.W** (lengths from RAX and RDX) were not lifted: iced-x86 names them
   `Pcmpestri64` and `Pcmpestrm64`, and the lifter matched only the 32-bit names. *Fixed*. The string compares
   otherwise agree with the CPU; the states give them lengths from -13 to 18 and a zero element now and then.
7. **Two NaN sources in `haddps`, `haddpd` and `addsubpd`** (kind `nan`), as finding 1, but whether clang swaps
   the operands depends on its version and target. Here the wasm build of `haddpd` and `addsubpd` differs and the
   native build agrees; on CI's machine and clang the native build of `haddps` and `haddpd` differs too. From
   0xfff0000123456789 and 0x7ff8000000000000, `addsubpd` gives 0xfff8000123456789 on the CPU and 0x7ff8000000000000
   as wasm. Listed: `addsubpd` with `wasm`, the two `hadd` forms with `either` (allowed, and not asked to differ).

Faults planted in the specification's equal-ordered override and in the lifted C's ranges (`<` for `<=`) fail 11
and 10 string-compare forms.

In the AVX, AVX2 and FMA forms (`crates/lifter/src/avx.rs`, `rt/avx.h`):

8. **`vmovddup` on ymm** wrote the low half's result and cleared the high half; the CPU duplicates each half's low
   quadword. With 0xce9ab7b9c1300000 the low quadword of YMM3's high half, the CPU writes it twice to YMM1's high
   half; the lifted C wrote 0. *Fixed*: the 256-bit form runs on both halves.
9. **`vmovmskpd xmm`** (VEX.128) read the high half too: its two sign bits went to bits 2 and 3 (EBX 4 where the
   CPU leaves 0). Only the wasm build runs it (the helper is wasm SIMD). *Fixed*: the 128-bit form reads XMM alone.
   `vmovmskps` and `vpmovmskb` take another path and were right.
10. **Not lifted**: `vaddsubpd`, `vhsubpd`, `vpermilpd` by a register, and `vpclmulqdq` (VEX.128). An app with them
    stopped at a trap. *Fixed*, each with the SSE helper (`v_permilpd` is new in `rt/avx.h`).
11. **FMA is not fused** (72 forms with the MXCSR ones). `v_fma` multiplies, rounds, then adds: wasm has no fused
    multiply-add. A result can be one unit in the last place off: `vfmadd231ps` from 0xc1e38984 * 0xc1e00000 +
    0xc1e38984 gives 0x443ffc08, the CPU 0x443ffc07. Listed. `PISCO_FMA_EXACT=1` (product in double) makes the
    float forms exact but for rare double rounding; the default build is the one tested. The specification fuses
    through this machine's `fma` and leaves which NaN comes out of three sources undefined.

`vhaddps` and `vhaddpd` are as finding 7: on CI's clang their native build returns the second NaN, here neither
build does (listed with `either`).

The VEX.128 forms clear bits 128 and up everywhere, the legacy forms leave them, and `vzeroupper` and `vzeroall` do
what the manual says. The AVX conversions already read MXCSR.RC and agree under every mode. Faults planted in
`v_permilps` (index & 1) and in the specification's FMA (c never negated) fail 2 and 32 forms. `native.c` now hides
rt's empty `asm` statements from the whole native build (`rt/avx.h` has one too).

## Sequences

Each form above is one instruction, or two for a condition. What none of them shows: a flag written by one
instruction and read several later, past other flag writers and labels (the lifter's lazy flags, `Lazy`, end at a
label or at the next instruction that writes a flag); the lifter's passes over a whole function
(`LIFTER_LOCAL_REGS`'s local array of registers, the loops that count their rounds and enter their function again,
AGAIN); partial register writes in a row; the vector unit mixed with the general registers. `tests/run.sh insnseq`
(`tools/proofs/x86/seq.py`, `seq.c`, `seq.sh`, a default step) tests these against the CPU.

- **The functions.** `seq.py` writes random functions from a fixed seed: 5 to 30 units at the top, a unit a form of
  `gen.py` with its registers renamed (any of 13 general registers; AH to DH only with the four legacy ones; XMM1
  to XMM15), a flag reader (`setcc`, `cmovcc` of 16, 32 or 64 bits, `adc`, `sbb`, `cmc`, `lahf`), a move of a count
  (0, 1, 8, 16, 31, 32, 63, 64, ...), an if/else diamond, or a loop, nested two deep. A loop is counted by a register
  nothing else in it writes, in five shapes: `dec`/`jnz`, `sub 1`/`jne`, `inc`/`cmp`/`jb` (or `jne`, `jl`),
  `lea -1`/`test`/`jnz`, and a test at the top with a `jmp` back; between the counter's update and the jump, now and
  then an instruction that writes no flag. One loop in five at the top runs 257 to 700 rounds, past AGAIN's 256.
  Three functions in ten use the vector forms too. Divisions get a divisor and dividend that cannot fault, `bsf` and
  `bsr` a source with a bit set (`bts`), `shld` and `shrd` of 16 bits by CL a count below 16, so that no result is
  undefined.
- **The flags.** Each instruction defines some flags, leaves some undefined and keeps the rest, as Intel's manual
  says (a table in `seq.py`). A shift or rotate by CL may count 0: it keeps defined the flags it would define, and
  leaves undefined OF and AF (and CF of 8 and 16 bits) that it might. A flow analysis over the function's
  instructions (the union of undefined flags over the ways into each, to a fixed point) checks that no reader reads
  a flag undefined on some path to it (the generator only writes such readers), and gives the flags undefined at the
  end. The function ends `seto r10b; mov r11, rax; lahf; ret`, and the comparison leaves out of AH and R10B the bits
  of those flags. Sound for every path and count; what it loses is a flag defined on every path that the analysis
  calls undefined (a shift by CL after an undefined flag).
- **The runs.** `seq.c` runs each function from 100 random states (registers, YMM0-15; MXCSR 0x1f80) on the CPU
  (`call.s`) and as the lifted C, compared on every register, XMM0-15 and YMM's upper halves byte for byte, and
  MXCSR but its exception flags. The program is lifted five ways: the defaults, `LIFTER_AGAIN=0`,
  `LIFTER_LOCAL_REGS=1` with `LIFTER_AGAIN=0` (with AGAIN on, a loop that counts has no local registers, and a
  function without a loop has none at 1: the same C as the defaults), `LIFTER_LOCAL_REGS=all` and `all` with
  `LIFTER_AGAIN=0`. Each lift is built for this machine (a function that reaches a wasm SIMD helper runs as wasm
  only) and as wasm (`wasm.c`, as an app's), run in Node from the same states. A lifted run that has not ended in a
  second is a stop (a loop on a wrong condition). 203 functions (200 random and the fixed cases, 11,151
  instructions), 20,300 runs per build, 36 s on 4 cores.
- **Minimizing.** `seq.sh min <out> <function> <config> [wasm]` takes lines out of a function while the rest still
  differs from the same states (delta debugging, each try lifted and built alone), and prints what is left.

Measured 2026-12-08 on the same Xeon: the default seed, and seeds 2 to 30 with 500 functions each (14,577
functions, 1,457,700 runs in each of the five lifts, each natively and as wasm). Found:

12. **A rotate by CL taken as a write of the flags** (5 functions in seeds 2 to 13; seed 3's minimized). `again_at` writes AGAIN_F, which saves the flags when
    the loop enters its function again, only where `flags_live_at` finds a flag read before it is written, and it
    counted `ror r12, cl` as a write of CF. With CL 0 the rotate keeps every flag, and the `sbb` after it reads the
    carry of the round before. Minimized:

    ```
    and ecx, 0x41; test rax, r8; mov ebx, 0
    top: ror r12, cl; sbb r14b, al; inc ebx; cmp ebx, 648; jl top
    ```

    At round 256 the function was entered again with the flags zeroed: R14 differed whenever CL & 63 was 0 and the
    carry was 1. *Fixed*: `flags_killed` in `crates/lifter/src/main.rs` counts no flag written by a shift, rotate,
    `shld` or `shrd` whose count is CL or an immediate that masks to 0, in `flags_live_at` and in `flags_in` (the
    flags a jump into another function passes). A cost at lift time only; such a loop now saves its 7 bytes of
    flags in the rare call that enters the function again. The lifted C of `fixtures/avx`, `eh.exe`, the dll
    fixture's `title.exe` and the store test's `hello.exe` is the same byte for byte; the five functions now agree.
13. **Two NaN sources, again** (seeds 2 to 18, before the generator left these out). The float arithmetic of two
    sources returns the other NaN, as finding 1, in `vaddps`, `vsubpd`, `vmulps`, `vaddsubps`, `vdivpd` and the
    rest; and clang folds `x - 0.0` to `x`, so `vsubpd ymm8, ymm15, ymm14` after `vpsrad xmm14, ...` (which clears
    YMM14's upper half, known to clang as zero) leaves the signalling NaN 0xfff0000123456789 where the CPU quiets it
    to 0xfff8000123456789. In a single form two NaNs seldom meet; in a sequence a compare's all-ones mask is a NaN,
    and the NaN's bits then reach an integer operation: `vaddps ymm2, ymm13, ymm15; ...; pslld xmm2, 1` and
    `vcmpps xmm6, xmm2, xmm4, 15; vdivpd ymm7, ymm5, ymm6; pcmpistrm xmm10, xmm7, 58` differ in plain bits. Not
    fixed, as finding 1: the generator leaves out the float arithmetic of two sources, and `seq.c` still reports a
    difference in NaNs' bits only apart (`NAN`), not as a failure. Seeds 19 on, with them out: no such difference.

Nothing else differed: every lazy condition read far from its flags, past diamonds and loops, under every
configuration, as wasm and natively; the local registers around the 64-bit multiply and divide helpers, which take
`c`; AH to DH and the 8, 16 and 32-bit writes in a row; `movd`, `movq`, `pmovmskb`, the conversions and `ucomiss`
before a `jcc`. Faults planted in the lifter: the lazy flags kept across a label (`self.lazy = None` at a label taken
out) fail 19 to 23 functions in each lift (some loop for ever and are stopped by the second's limit); the local
registers not read back after a helper that takes `c` (`local_regs_fn`'s `IN` after a call taken out) fail 51, 15
and 66 functions in the three lifts with local registers, and none in the two without.

Not covered by the sequences: memory, calls (a function is a leaf), the stack, `pushf` and `popf` (`rcl` and `rcr`,
not lifted in 64-bit code then, are in them since 2026-12-25), MXCSR's other modes (no `ldmxcsr`), x87 and MMX; the float arithmetic of two sources,
DPPS and DPPD, FMA, RCP and RSQRT; `LIFTER_PART_BYTES` (not for a Linux program's functions) and soft entries;
32-bit code (now [below](#32-bit-sequences-2026-12-12), with memory, the stack, `pushfd`, `rcl`, the x87 and
`LIFTER_PART_BYTES`). No CBMC proof of a sequence was made.

## 32-bit sequences (2026-12-12)

`insn32` runs each 32-bit form alone, and `insnseq` runs sequences of 64-bit code. Neither shows the x87's state
carried from one instruction to the next: a compare's condition codes read several instructions later through
`fnstsw ax` and `sahf` or `test ah`; the stack's depth and TOP across branches and loops; the control word changed
around a loop. Nor do they show AGAIN and the parts of a long body in 32-bit code, where every loop that counts keeps
its flags (`AGAIN_F`), or memory operands among x87 code. `tests/run.sh insnseq32` (`tools/proofs/x86/seq32.py`,
`seq32.c`, `seq32w.c`, `seq32.h`, `seq32.sh`, a default step) tests these against the CPU, in a PE32 and in a DOS
program's LE.

- **The functions.** `seq32.py` writes random functions from a fixed seed, as `seq.py` does: 5 to 30 units at the
  top, if/else diamonds, and loops in `seq.py`'s five shapes, nested two deep. One loop in five at the top runs 257
  to 700 rounds. A unit is one of these:
  - one of gen32.py's integer forms, with its registers renamed and its address registers put into the data by
    guards (run32.h's kinds). Left out: what `known32.txt` lists, and the two forms whose result is undefined;
  - a flag reader;
  - x87 code shaped like the games' hot functions (`docs/speed.md`, `fixtures/perf32`).

  The x87 code:
  - loads from tables that `seq32.c` fills for each state: floats, doubles of 24 and of 53 bits, and 16- and 32-bit
    integers;
  - dot products of two to four terms (`fld`, `fmul`, `faddp` or `fsubrp`, `fxch`);
  - arithmetic from memory and between registers; `fchs`, `fabs`, `fsqrt`, `frndint`;
  - stores to scratch memory (`fst`, `fstp`, `fist`, `fistp`, `fisttp`), read back by integer code;
  - compares (`fcom`, `fucom`, `ficom`, `ftst`, `fxam`, popping 0 to 2), read through `fnstsw ax` and then
    `test ah, imm`, `sahf`, or `and ah`/`cmp ah`/`movzx`, or through `fnstsw m16`. Now and then integer code sits
    between the compare and its `fnstsw`;
  - `fcomi` and `fcmovcc`;
  - `_ftol2` (the C runtime's, as `perf32` has it) and Visual C++ 6's `_ftol`, called, and `_ftol` inline;
  - the control word set to truncate around a loop of `fistp` and put back (the filter's), or to another precision
    or rounding;
  - `ffree` of each register in place of pops (the matrix's).

  A function starts at 0x27F or 0x07F (Direct3D 9's), with 0 to 3 registers holding values. Half of the loops start
  with a reader of the flags the last round left (`setcc`, `cmovcc`, `adc`, `sbb`, `lahf`, `pushfd`), summed into
  memory each round; a `cmp` before the loop defines those flags for the first round. Four fixed cases run every
  time. Three are the games' idioms by hand: `perf32`'s cull test, the matrix product's column, and `_ftol2`, `_ftol`
  and the filter's truncation. The fourth, `rounding`, rounds down and up at 53 and at 24 bits (`fist`, `fistp`,
  `frndint` of the tables' floats) and reads `fxam`'s C1 of the tables' zeros, -0 among them. The random functions
  reach those modes only now and then: seed 1's 150 never round down and round up in 8; seed 2's 500 round down in
  17.
- **What keeps the comparison exact.** One analysis reads every function and follows each path to a fixed point.
  The generator keeps a unit only when the analysis takes it. The minimizer keeps a cut only when the function still
  passes. The analysis tracks four things.
  - **EFLAGS.** `seq.py`'s table, with the 32-bit forms and the x87 (`fcomi` writes ZF, PF and CF, `fcmovcc` reads
    them, `sahf` writes five). No reader reads a flag that is undefined on some path. The flags undefined at the end
    are masked. A call leaves every flag undefined. That is the lifter's rule for a Windows program (`flags_live_at`:
    no compiler reads the flags a call leaves). The first difference the step found was this rule, not a fault: an
    `sbb` after `call s32_ftol`.
  - **C0 to C3.** A compare defines C0, C2 and C3, `fcomi` keeps them, and anything else leaves them undefined. C1 is
    defined only after `fxam`; the lifted C keeps no other C1. AX after `fnstsw` is read only for its defined bits,
    and then cleaned.
  - **The stack.** A register is read only when it holds a value. A value is pushed only when there is room
    (`_ftol2` needs one more slot, for its `fld st(0)`). The depth is the same on every way into a label.
  - **The values.** For each register and scratch slot: bounds of the magnitude, whether it may be zero, its sign,
    and its number of significant bits. Every value stays a double in range. No NaN, infinity or denormal; no
    division by what may be zero; no square root of what may be negative. Results stay within 2^-125 to 2^126 at
    24 bits and within 2^-1000 to 2^1000 at 53. `fst` m32 runs only within a float's normals, and `fist` only on
    values that fit.
- **24-bit precision and the rounding control.** At 0x07F the lifted C computes a double and rounds it to a float
  (`fprec`), where the CPU rounds once, to 24 bits. That is `known32.txt`'s double rounding. Here an operation whose
  result is rounded must meet one of two conditions:
  - its operands have at most 24 significant bits. Figueroa ("When is double rounding innocuous?", 1995) shows that
    +, -, *, / and the square root of p-bit operands, rounded to q >= 2p + 2 bits and then to p bits, give the
    correctly rounded result; here q = 53 >= 50;
  - or its exact result fits in 53 bits. Then the double is exact, and the cast to float is the only rounding.

  Either way the lifted C's float is the CPU's. So that class cannot occur, and every bit is compared, with no
  tolerance and no accepted difference.

  The lifted C's arithmetic rounds to nearest whatever RC says (`known32.txt`'s class). So with RC other than to
  nearest, only exact operations run. `fist`, `fistp` and `frndint` honour RC and are compared under every mode: in
  the `rounding` case on every run of the step, and in random functions at the nightly's size.
  When rounding down, no sum or difference that may be zero is allowed: an exact zero sum is -0 in that mode alone
  (finding 15).
- **The runs.** `seq32.c` runs each function from 60 random states on the CPU in 32-bit mode (`call32.s`) and as
  the lifted C. It compares:
  - EAX to EDI;
  - the flags the end leaves in AH and AL, except those undefined there;
  - the 8 KiB window, byte for byte: the stack, the integer forms' data, the x87's tables and scratch;
  - the control word, and the status word's defined bits (TOP and the defined condition codes);
  - each register that holds a value, all 80 bits.

  A CPU run that leaves the analysis's model is reported apart as `MODEL`: the generator's fault. Leaving the model
  means an exception flag other than PE, a register that is not a double in range, or another depth.

  The program is lifted as a PE32 three ways: the defaults, `LIFTER_AGAIN=0`, and `LIFTER_PART_BYTES=256` (every
  body cut into parts). Its LE is lifted with the defaults; `LIFTER_AGAIN=0` writes the same C there, because a DOS
  program's loops do not count. Each lift is built for this machine and as wasm (`seq32w.c`, in Node).
  `known32seq.txt` lists what was found and not fixed, each minimized to a case. The step runs each case and fails
  when one agrees with the CPU. `seq32.sh min` minimizes, as `seq.sh`'s does.

Measured 2026-12-12 on the same Xeon (4 cores, shared).

- **The default step.** 155 functions (150 random and the 5 cases, 16,545 instructions), 9,300 runs per build, four lifts,
  each built natively and as wasm. It takes 50 s (154 functions and 46 s before `xadd_same`).
- **AGAIN and the parts.** In the PE's default lift, 254 loops count their rounds, in 111 functions, all with
  `AGAIN_F`. The parts lift cuts 156 functions into 1,253 parts.
- **The hunt.** Seeds 2 to 9, with 500 functions each and the generator as merged: 4,024 functions (the cases in
  each seed), 483,866 instructions, and 241,440 runs per build in each of the four lifts, natively and as wasm.
  About 3 minutes a seed. No difference, and no `MODEL`.
- **The nightly's size.** 2,000 functions from the date's seed, 20261212: 2,003 functions, 242,575 instructions,
  and 120,180 runs per build. No difference. It took 685 s with two builds at a time. The largest process, a clang
  (the parts lift is 20 MB of C), reached 2.7 GiB.
- **Earlier versions of the generator** ran seeds 2 to 11, with 400 functions each. They found findings 14 and 15,
  and the two faults of the generator below.

Found:

14. **`xadd` of a register with itself** (new). It was found in seeds 2 and 3, with 400 functions each, where
    renaming gave a form's two registers the same one. Minimized to `xadd ecx, ecx`, and confirmed on the CPU:
    - The CPU computes TEMP = SRC + DEST, then SRC = DEST, then DEST = TEMP. The register ends with the sum: ECX
      0xfffffffe becomes 0xfffffffc.
    - The lifted C writes the destination, then the source (`extra` in `crates/lifter/src/main.rs`). The register
      ends with its old value.
    - The flags agree. `xadd dl, dl` (DX 0x1234: the CPU 0x1268, the lifted C 0x1234) and `xadd cx, cx` differ too.
    - The emitter is the one 64-bit code's `xadd` goes through. 64-bit code was not run here.

    No compiler is known to write it. **Fixed 2026-12-12**: the lifter writes the source before the destination.
    The fixed case `xadd_same` (`xadd ecx, ecx`, `dx, dx`, `bl, bl`, `ah, ah`) runs in the default step, and fails
    in all four lifts with the old order; the generator gives a form's two registers one name in `xadd` again. Cost:
    none. All 5,001 forms of the cost table give the same wasm (the forms' `xadd` has two registers, and the two
    stores compile the same in either order). Narbacular Drop has no `xadd`; Tag.exe and its `d3dx9_35.dll` have
    83, each with a memory operand, which another emitter writes. So the C of both games is the same.
15. **-0 when rounding down** (seed 4, 400 functions, before the analysis left it out). At 0x67F (RC down, 53 bits),
    `fld1; fld st(0); fsub st(1), st(0)` gives ST(1) = -0 on the CPU and +0 in the lifted C. IEEE 754 gives an exact
    zero sum the sign - when rounding toward minus infinity, and + in every other mode; the lifted C rounds to
    nearest. This is `known32.txt`'s class "RC ignored", in an instance the analysis had missed: it took an exact
    operation to be safe under any RC. The analysis now forbids, when rounding down, a sum or difference that may be
    zero. Only a program that computes with RC down and then tests a zero's sign (`fxam`, `1/x`, a store's sign bit)
    can see it. The games set RC only to truncate around `fistp`.

The model check (`MODEL`) also caught the generator's own faults while it was written. Each is now a rule of the
analysis:
- `fistp` of a value past its integer's range (the invalid-operation flag);
- `_ftol2` called with eight registers in use, so that its `fld st(0)` overflows (a stack fault; seed 7, before the
  rule).

Nothing else differed. That covers:
- the condition codes read through `fnstsw` and `sahf` or `test ah`, far from the compare, with integer code
  between;
- `fcomi` and `fcmovcc`;
- TOP in the status word after branches and loops;
- `_ftol` and `_ftol2` at both control words;
- the control word loaded from scratch around a loop, at 24 bits as at 53;
- the x87 registers across AGAIN's new entry and across the parts;
- the integer forms with their memory operands among x87 code;
- the LE's lift.

Faults planted in the lifter, one at a time, on the default seed (each lifter built in its own target directory;
the source put back after):
- **TOP moved by `fxch`.** `fxch st(i)` with i >= 2, `c->ftop` moved by one after the exchange: 15 functions in each
  of the four lifts, natively and as wasm.
- **`fxch` exchanging the wrong register.** `fxch st(i)` with i >= 2, exchanging with ST(i-1): 10 functions in each.
- **The lazy flags kept across `fnstsw` and `sahf`.** The line that drops `Lazy` when an instruction writes a flag,
  skipped for those two: 6 functions in each lift. It caught none before the generator put integer code between a
  compare and its `fnstsw`. Kept across `sahf` alone, the lifted C is the same byte for byte: `fcom` and `fnstsw`
  already drop `Lazy` (iced-x86 counts the condition codes among the flags they write).
- **`AGAIN` in place of `AGAIN_F`.** A loop's flags are zeroed where it enters its function again: 4 functions in
  the PE's default lift, natively and as wasm, and none in the other lifts, which have no AGAIN. It caught none
  before the loops summed their readers into memory: a reader's register was overwritten before the end.

Faults planted in `rt/cpu.h`, one at a time, built for this machine, in all four lifts:
- **`fround` truncating where RC says down.** On the default seed only the `rounding` case fails: none of the
  random functions rounds down. Seed 2 with 500 functions: 9 random functions fail.
- **`fround` truncating where RC says up.** The `rounding` case and 5 random functions fail on the default seed; 3
  random functions at seed 2.
- **`fxam`'s C1 from `v < 0` in place of the sign bit** (wrong for -0). On the default seed only the `rounding`
  case fails; 4 random functions at seed 2.

Not covered by the 32-bit sequences:
- Calls other than the two helpers. The flags across a call are taken as the lifter's rule; a DOS program passes
  them, and that is not tested.
- What `known32.txt` lists for the x87. By construction it cannot occur here, so it is not tested: RC in rounded
  arithmetic, double rounding at 24 bits, values outside a double's range, NaNs, infinities and denormals.
- `fist` out of range, unmasked exceptions, stack overflow and underflow, the tag word, and C1 except after `fxam`.
- The transcendentals, `fprem`, `fscale`, `fxtract`, packed BCD, and the environment and save forms in a sequence.
  MMX and SSE in 32-bit code.
- Memory outside the 8 KiB window. Atomics that are not aligned (listed). Threads.
- A DOS program's code that it writes over, and its divide-error handler. Both are in `insn32`'s forms.
- No proof of a sequence.

The December 12 work added tests only (rule 9).

### Backward `rep movsd` with overlapping operands (2026-12-31)

The nightly's seed `20261231`, function `s_662`, differs from the CPU as wasm at `-O2` with `LIFTER_AGAIN=0`.
It copies two dwords backward with EDI five bytes below ESI. The first store changes three bytes of the next
source dword. LLVM's loop vectorizer in wasi-sdk 34 combines the two loads before either store, so two bytes
in the final window differ in the first state. The reorder is already in LLVM IR before instruction selection,
where the signed SIMD bitmask bug was found. `rep_movs` disables the loop vectorizer for backward wasm copies.
The same build then loads and stores each dword in order.
[Nightly issue](https://github.com/Yhozen/pisco/issues/706) · [LLVM bitmask fix](https://github.com/llvm/llvm-project/pull/257260)

## Triage (2026-12-09)

Each difference `known32.txt` and `known.txt` list went through rule 9 of [plan.md](../plan.md): fixed as a default
only where the common path costs the same (the cost table's lines for the games' forms unchanged, `tests/run.sh
perf` within its limits on both games and `perf32`); else left listed with the reason; a recipe option only for an
app that needs it (none does). Speed: `tools/perf/ab.sh origin/main`, seven rounds, CPU time for the games, this
4-core Xeon; "noise" is the base-against-base figure of the same run.

| Class | Decision | Cost |
|---|---|---|
| `fisttp` out of range: undefined C (a C conversion; as wasm it saturates) | fixed: `fint` stores the integer indefinite, as `fist` does (they share it) | cost table: `fisttp_m16`, `_m32`, `_m64` 53 to 65, 65 and 64 instructions; no other line. Speed (noise): `perf32` +0.3, +0.3, -0.3, -0.9, +0.5, 0.0 % (0.0 to 2.1); Narbacular Drop's level 0.0 % (1.8), Tag's level 2 +0.6 % (7.0); both traces as recorded |
| `fprem`, `fprem1`: always complete (no partial remainder, C2 0) where the exponents differ by 64 or more; and, found with it, the quotient bits from a rounded division (wrong past 2^53) | fixed: the CPU's partial remainder (N = 32 + D mod 32, as Bochs), C2 set; the quotient's low bits from ST(0) mod 8 * ST(1) with exact differences | cost table: `fprem` 98 to 41, `fprem1` 99 to 41 (the helper called, not inlined); no other line. Speed (noise): `perf32` +2.4, +0.3, +0.8, +0.3, -1.9, -0.6 % (0.5 to 1.4; `filter` has no `fprem`: its code is the same); Narbacular Drop's level -2.6 % (1.8), Tag's level 2 -5.9 % (3.6); both traces as recorded |
| `fscale` by an infinite or NaN ST(1): undefined C (`(int)` of it) | listed; the fix (the CPU's infinity, zero or indefinite; a count held at 100,000) is not merged: it changed Tag's recorded trace | cost table: `fscale` 61 to 126. The trace: every checkpoint at the same frame, a few Direct3D calls more or fewer (607,768 by `menu-start` against 607,766). A Tag build that logged each `fscale` (local, not committed: its 4 sites, 0x5070f9, 0x507500, 0x507632, 0x50765b, in the C runtime's `pow` code, after `fyl2x`) found none run in the session, and that build, which returns today's result, moved the counts too (607,764). So the trace moved with the build, not with `fscale`'s values (below) |
| An atomic not aligned (`xchg`, `xadd`, `cmpxchg`, `lock`) traps in wasm | fixed 2026-12-12 (held until then: Tag's trace moved with it, and the cause was where Tag's heap began, not the atomics; #294 and the *Found* paragraph below). Two reviews before the merge: a C test of every size (1, 2, 4, 8 bytes), offset (0 to 39) and operation against plain memory, 384,000 cases, natively, with `GUEST_DOS` and as wasm with shared memory, all agree. Faults planted in `rt/cpu.h`, each a run of `insn32`: the six forms catch five (`LK_AL` always true, a wrong shift in the word, the old value stored across 8 bytes, a failed compare-exchange reported as success, a result not masked), the five new ones the wrong sub, and and xor arms; `LK_AL` always false passes, as it should. Not covered: the word's compare-exchange retrying under another thread (insn32 has one), and an operand across 8 bytes is not atomic against another thread (two threads adding 20,000,000 times each lost updates), as the comment says | the fix: an aligned operand is the atomic after one test; one that is not goes out of line, to a compare-exchange of its aligned 8-byte word (atomic, as on the CPU), or a plain read and write when it crosses 8 bytes (wasm has nothing atomic that covers it: another thread's update between the two is lost, where the CPU takes a split lock). Cost table: the 32 16- and 32-bit atomic forms, +17 to +44 instructions (the slow path's call inline; on the aligned path an `and` and a branch); 8-bit forms the same. Speed (noise): `perf32` -0.7 to +0.2 % (1.0 to 3.5); Narbacular Drop's level -1.7 % (4.9), trace as recorded; Tag's level 2 -0.6 % (2.3), its counts moved by 2 to 4 calls a checkpoint. The games' hot code has no atomics |
| NaN payloads: an SNaN copied by `fld` m64, `fstp` m64 is not made quiet; which NaN of two comes out of arithmetic; a NaN loaded from m80 is the default NaN | accepted | quieting in `fld` m64 (measured, not merged: a test of the loaded double and a cold path setting bit 51) costs `fld_m64` 51 to 68 instructions at -O1 (64 at -O2), on every double load; Narbacular Drop's level +2.7 % (noise 1.9), Tag's trace moved again; `perf32` has no `fld` m64 (within 1.8 %). The CPU's rule for two NaNs (the larger significand) is a test in every add, sub, mul and div |
| RC ignored in arithmetic and `fst` m32 | accepted | wasm rounds to nearest only. Another mode is an error-free transformation (TwoSum, TwoProduct: 6 to 17 operations) and a test of the control word in every x87 add, sub, mul, div and sqrt, which are 10 to 12 % of the games' hot lifted code. `fist`, `fistp` and `frndint` honour RC already, so `_ftol` agrees |
| Double rounding at 24 bits | accepted | rounding once to 24 bits needs the exact result (round to odd from the error term, as above) in every operation at PC = 24, Direct3D 9's control word: all of both games' x87 arithmetic. 1 to 12 states in 2,000, the last bit of a float. Listed as a class since 2026-12-12 (kind `x87dr`, any form: [above](#classes-by-the-value-2026-12-12)) |
| The exponent's range; 80 bits through a double; `fild` m64 above 2^53 | accepted | the registers are doubles by design (`fpx`); the x87's 15-bit exponent and 64-bit significand are a software float in every operation, or an integer shadow of each register. The exponent's range is a class since 2026-12-12 (kind `x87range`) |
| The transcendentals near multiples of pi/2; `fptan` of an infinity | accepted | the x87's 66-bit pi would be its own argument reduction in each `fsin`, `fcos`, `fsincos`, `fptan`; the results differ past 2^-50 only near multiples of pi/2. (`fptan` of an infinity pushing the NaN is a test in `fptan` alone; not done, no program known to do it) |
| 64-bit vector forms (`known.txt`): FMA not fused; RC, FTZ and DAZ in arithmetic; the NaN of two operands; `rcp`, `rsqrt` at the edges | accepted | wasm has no fused multiply-add (`PISCO_FMA_EXACT=1` makes the float forms exact at a cost); no rounding mode and no flush to zero (a slow path per operation); the NaN order is a test per operation; `rcp` and `rsqrt` would cost two operations a lane, and Intel's and AMD's bits differ anyway. No app is known to need them: no recipe option |

**Tag's trace moves with the build.** Three builds whose lifted code computes the same as `main`'s for every value Tag
gives it (the `fscale` build that only logged, the aligned atomics, and `fld` m64 on non-NaN values) and the
`fscale` fix each moved Tag's counts by 2 to 16 calls a checkpoint, every checkpoint at the same frame, the same on
all seven runs of a build; `fisttp` and `fprem` (helpers Tag does not reach, or a call in place of inline code) did
not. Narbacular Drop's trace never moved. So a moved Tag trace says the lifted code changed somewhere Tag runs, not
that a value changed; why its counts depend on it is not known (a thread's timing on the virtual clock, or a value
the program reads that it did not write, are the guesses). Until that is found, a fix that moves it waits.

**Found (2026-12-12): the heap's addresses.** The same image moved the trace when only the environment changed: the
session's path given whole instead of from the repository (607,764 calls by `menu-start`), one more variable of 8
to 4,096 bytes, a block of 16 bytes taken from `malloc` before `main`'s work. A 32-bit app's heap is the runtime's
`malloc`, which started right after the runtime's data and the environment's strings, so a build whose data is 16
bytes longer moved it too (the `fscale` logging build's `__heap_base` was 64 bytes past `main`'s; one with 4,000
bytes of padding in the runtime moved the trace the same way). Filling `HeapAlloc`'s blocks with 0xCD did not stop
it: it is not a value read before it was written. With `SW_D3D9_FRAMES=1` the first frame that differs has one
texture `AddRef` and `Release` more; logging them with the guest's return addresses put every difference in one
place: D3DX's effect sets a sampler's texture (0x82f07c: `AddRef` the new one, `Release` the old, only when they
differ), called from Tag's `Paint` technique (0x480090, `BaseTex`, `PaintTex`), called once per entry of a
`std::map` that Tag fills during the frame and empties after drawing it (0x480bb0: the map at `+0x240`, its key a
pointer compared unsigned, 0x480ec0). In frame 707 two objects swapped places (0x55033e0 below 0x5a6e3f0 in one
run, 0x5f620b0 above 0x5521d80 in the other), their paint went in the other order, and the texture left in the
sampler at the end of the frame differed, so the next frame's first pass made one pair of calls more or fewer.
Draws, `SetTexture` and frames are the same. #294 starts the heap at a 1 MiB boundary
([memory.md](../memory.md#32-bit-apps-an-image-that-must-load-low)); with it, Tag gave the recorded lines with the
session's path whole, an extra 64-byte variable, and 4,000 bytes more runtime data. A start fixed at 16 MiB past
`__global_base`, tried here before #294, did the same, and with it the `fscale` fix and the atomics fix gave the
lines of the build without them: they change the length of the runtime's data, not what Tag does.

**Not only Tag's: the runtime's `HeapSize` table** (a second check, 2026-12-12). A knob that only added bytes to
#294's pad (same image, same environment) moved the trace for shifts of 16, 48 and 4,096 bytes, and also for 64 KiB
and 1 MiB. A shift that large keeps every block's order and alignment, so it cannot swap entries of a map keyed by
pointer. The cause is ours: `rt/kernel32.c` keeps the size each `HeapAlloc` asked for in an open-addressed table
hashed on the block's absolute address (`asked_slot`). A put that lands on a tombstone does not count toward the
table's growth, so when it grows depends on the addresses, and each growth `calloc`s and `malloc`s the new arrays and
frees the old ones on the heap the guest's blocks come from. Two controls showed it: with the hash taken relative to
the shift, the 64 KiB and 1 MiB shifts gave the recorded lines; with the table made large enough never to grow, the
1 MiB shift gave the lines of no shift, and 16, 48 and 4,096 bytes still differed (the alignment gaps above). So two
things move Tag's trace: Tag's map below 64 KiB, the runtime's table at any shift. #294 holds while what comes
before the heap stays under the next boundary (Tag: 767,216 bytes of room, the pad from 0xe44ad0 to 0xf00000); past
it the heap moves by 1 MiB and the trace moves. Seven `SW_` variables of 120,000 bytes on `main`'s own image put the
heap at 0x1000000 and gave `menu` 10,808,858 and `menu-start` 607,768 calls, the lines of the knob's 1 MiB shift.
Taking the table's arrays from memory the guest's blocks do not come from would make the 1 MiB crossing harmless; it
also moves Tag's trace once, so it waits for the owner.

## What is trusted, and what is not covered

Trusted in leg 1: `x86spec.h` (tested against one CPU, an Intel Xeon; AMD's undefined bits may differ, and are
masked as undefined anyway), `harness.c`'s statement, CBMC and its two SAT solvers, GNU as (the bytes are what the
mnemonics say), and that the forms are the instructions real programs contain.

Not covered:

- Memory operands, `push` and `pop`, string instructions, calls in 64-bit code: its forms use registers only (32-bit
  code has them, against the CPU: [above](#memory-and-the-32-bit-forms-as-wasm-2026-12-09)).
- Proofs of 32-bit code and DOS programs: their forms run against the CPU only
  ([above](#32-bit-code-and-dos-programs-insn32)). The 6502.
- MXCSR's exception flags and unmasked exceptions (every state masks them); RC, FTZ and DAZ in arithmetic (listed
  above).
- Proofs of SSE and AVX: the [forms above](#sse-and-avx-forms) run against the CPU only. Not among them: memory
  operands (`vbroadcastf128`, `vmaskmov`, the gathers, `movntdqa`), the VEX string compares, F16C, `vpclmulqdq` on
  ymm, AVX-512, the MMX forms, `ldmxcsr` with exceptions unmasked. Integer SIMD is within a solver's reach; floating point needs CBMC's float support or a real model. x87's
  80-bit arithmetic is its own project.
- Proofs of sequences. Each proved form is one instruction, or two for the conditions; the lazy flags are proved for
  the pairs listed. Random functions of the forms, with branches and loops, run against the CPU only
  ([above](#sequences)): 64-bit ones without memory or calls, 32-bit ones with memory, the x87 and two helpers
  called ([above](#32-bit-sequences-2026-12-12)).
- Control-flow recovery, the loader, the system calls.
- clang and the wasm engine: the proof is about the C. clang could still miscompile it, more so where the C has
  undefined behaviour, which is why those findings are listed.

## What next

In order of value for the effort:

1. **Decide on the findings**: done, all fixed in `rt/cpu.h` and the lifter; `known.txt` is empty.
2. **A test of single instructions against the CPU in the default steps**: done, `tests/run.sh insn`
   (`tools/proofs/x86/native.sh`). It needs an assembler and clang, no prover; 4 seconds on the CPU, 18 s with
   the assembling, lifting and compiling. It found every form the proof found.
3. **Keep leg 1 as a check** (`tests/run.sh proofs`) and grow the list: memory operands (a small array as the
   guest's memory), integer SSE. 32-bit code and DOS programs: done against the CPU (`tests/run.sh insn32`), not
   proved. One line of `gen.py` per form. Run every night: done, `.github/workflows/proofs.yml`
   ([tools/proofs/README.md](../../tools/proofs/README.md#the-nightly)); a failure opens the issue "nightly proofs".
4. **Replace the hand-written specification** by sail-x86 through Isla's SMT output, or by libLISA's export, and keep
   the run on the CPU. The hand-written file then becomes the second opinion.
5. **A TLA+ model per shared-memory protocol**, written with the code: the wait lists of `rt/`, the snapshot's cut,
   fork. Then tie model and code with traces, as CCF does: log head and tail in a Node run and let TLC check that
   the log is a behaviour of the model.
6. **Lean for what the solver leaves**: the 64-bit multiply and divide helpers and the divisions, then a function as
   a composition of the per-instruction results (Dasgupta's second stage).
7. **Not now**: the end-to-end theorem, a verified lifter, anything about clang. Revisit when a model of wasm with
   threads and a tested x86-64 model meet in one prover; today they are in two.
