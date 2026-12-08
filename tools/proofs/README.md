<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
# tools/proofs: a proof of concept in four provers

The proofs behind [docs/research/formal-verification.md](../../docs/research/formal-verification.md). Nothing here is
part of a build. The default `tests/run.sh` runs one part, the forms on the CPU with no prover (`tests/run.sh insn`:
`x86/native.sh`); `tests/run.sh proofs` runs all of it.

```sh
tools/proofs/setup.sh            # CBMC, TLC, Lean, Rocq, Z3 and cvc5 into ~/tools/proofs (Linux x86-64)
tools/proofs/run.sh              # the four legs; a leg without its tool is skipped in one line
tools/proofs/run.sh x86          # one leg (x86 lean rocq tla smt)
```

| Leg | What is proved | About | By |
|---|---|---|---|
| `x86/` | 1,506 instruction forms leave every register and flag as Intel's manual says, from every state | the C `crates/lifter` writes for the instruction's bytes, with the real `rt/cpu.h` | CBMC 6.11 (a SAT solver under a C front end) |
| `lean/Pisco.lean` | `rt/cpu.h`'s flag formulas and the lifter's lazy conditions at 8, 16, 32, 64 bits; `mulhu64` is the high half of the product | a transcription of the C and the Rust | Lean 4.36: `bv_decide`, `omega`, `grind` |
| `rocq/Pisco.v` | the lazy conditions at every width at once; one formula at 8 bits; `mulhu64` | a transcription | Rocq 9.3: `lia`, `ring`, `vm_compute` |
| `tla/GpuRing.tla` | the GPU ring loses no record, keeps their order, and shows every record without a timeout's help | a model of `rt/gpu_ring.c` and `web/gpu/ring.js` | TLC 2.19 |

## x86/

- `gen.py`: the one list of instruction forms. From it come the assembly, each form's statement, and the prover's
  units.
- `x86spec.h`: what Intel's manual says each instruction does, in plain C on wide integers. It is written from the
  manual, not from `rt/cpu.h`, and it is the trusted part: `native.c` runs every form's bytes on this machine's CPU
  against it.
- `harness.c`: the statement. For all sixteen registers: the lifted C and the specification leave the same registers,
  outside the bits the manual leaves undefined, and the lifted C stops only where the CPU faults.
- `native.sh`: assembles and lifts the forms (`lift`), and runs them on the CPU against the lifted C and
  `x86spec.h` (`test`). `run.sh x86` and `tests/run.sh insn` both call it.
- `prove.py`: runs CBMC on the units, then on each failed form alone for its counterexample, and runs that on the
  CPU.
- `known.txt`: the forms that fail today, with the kind of failure: none since the research page's 29 were fixed.
  The leg fails when a run's list differs, and `native.sh test` when the lifted C differs from the CPU in a form it
  does not list.

Adding an instruction is one `form(...)` line in `gen.py` and, if the manual's operation is new, a function in
`x86spec.h`.
