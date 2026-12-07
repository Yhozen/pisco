# rv2c and a2c as front ends of pisco's lifter: design, and what exists

Status (2026-12-07): **not done**. rv2c (`rv2c/`) and a2c (`a2c/`) are still two separate demo translators
(Python, machine code → C → wasm32-wasi, each with its own small runtime). What exists toward the plan below is
the first step: the lifter's ISA-independent passes over emitted C now sit in their own module,
`crates/lifter/src/backend.rs` (function splitting into parts, registers as locals, a machine's stores as
calls), moved without change: the lifter's output for the demo's CoreMark (`LIFTER_LOCAL_REGS=all`) and Doom
is byte-identical before and after (18 files compared, 2026-12-07 11:5x -03), and its tests pass.

## Why it is more than a port

pisco's lifter is one program from x86 decoding to the output files, and the C it writes assumes an x86 CPU
in three places that a second ISA has to change:

1. **The CPU state** (`rt/cpu.h`, `struct Cpu`): `r[16]`, `x[16]` (xmm), x87, MMX, AVX halves, `fs_base`,
   `eflags`. Every runtime file (`rt/core.c`, `rt/linux-x64/*.c`) reaches registers as `R[RAX]`... and the
   back end's `LIFTER_LOCAL_REGS` copies exactly `c->r` (16 × u64).
2. **The Linux layer** (`rt/linux-x64/`): `syscall.c` takes x86-64 numbers and registers (rax; rdi, rsi, rdx,
   r10, r8, r9), `start.c` builds an x86-64 initial stack and auxv, `jump.c` replaces glibc/musl's x86 longjmp,
   TLS is `fs_base`. AArch64 and RISC-V 64 use the generic syscall table (`openat`, no `open`; different
   numbers), x8 / a7 for the number, `tpidr_el0` / `tp` for TLS.
3. **The front end's own analyses**: function discovery, jump tables, landing pads, PE/ELF imports, the x87 /
   SSE / AVX emitters (`Emit`, `extra`, `avx.rs`) are all iced-x86 `Instruction`s.

What *is* shared already, and what a front end would reuse:

| part | where | ISA-specific? |
|---|---|---|
| ELF / PE image model (`Image`: segments, symbols, data references) | main.rs | no (except `entry`/`machine` checks) |
| function table output (`fn_count`, `fn_addrs`, `fn_ptrs`, `ProgramDef`, resume sites) | main.rs `lift()` | no |
| splitting big bodies into parts, `--split` files (`split_body`, `PIECE`) | backend.rs | no |
| registers as locals (`local_regs_fn`) | backend.rs | only "16 registers in `c->r`" |
| a machine's stores as calls (`machine_stores`) | backend.rs | no |
| dispatch: sorted address table + 4096-slot cache (`rt_dispatch`, `rt_fn_index`) | rt/core.c | no |
| host imports (read_file, stat, log, exit, clock), files, vfs | rt/files.c, rt/vfs.c, kwwasi's pisco host | no |
| ELF segment loading from `SW_EXE` | rt/linux-x64/start.c | partly (stack/auxv layout) |

## The design

**Interface between front end and back end** (Rust, in the lifter crate):

```rust
pub struct Lifted {                 // what a front end hands the back end
    pub isa: Isa,                   // X86_64 | X86 | Aarch64 | Riscv64
    pub image: Image,               // as today
    pub funcs: BTreeMap<u64, Body>, // entry -> body
    pub resume_sites: BTreeMap<u64, usize>,
    pub data_code_refs: BTreeSet<u64>,
}
pub struct Body { pub head: String, pub body: String, pub plain: bool, pub soft_entries: Vec<u64> }
```

The body keeps today's conventions (labels `L_<hex>:;` at line starts, `goto L_<hex>;`, `return;`, `R[n]` for
general registers, the head ending in `PROF_FN(...)`), so `backend.rs` runs unchanged on any ISA's C. The back
end writes the files (`fn_addrs`/`fn_ptrs`, `--split`), and `build-app.sh` picks the runtime by `isa`.

**CPU state**: `rt/cpu.h` gains `GUEST_ISA`; `struct Cpu` keeps `r[]` as the general registers (16 for x86-64,
32 for AArch64 with sp as r[31] and the zero register as a constant, 32 for RV64 with x0 a constant) and
`x[]` as the vector registers (V, 16 bytes: AArch64 v0–v31, RV64 f0–f31 in the low 8 bytes). `local_regs_fn`
takes the register count. NZCV for AArch64 becomes the `Flags` local pisco already passes between parts
(`cf zf sf of` map to C Z N V with C's inverted borrow sense handled by the front end's compare helpers).

**Linux layer**: split `rt/linux-x64/` into `rt/linux/` (the system calls themselves, by name: `sys_openat`,
`sys_read`, `sys_mmap`..., on the host imports) and thin per-ISA entry files: `rt/linux-x64/syscall.c` (x86-64
numbers and registers), `rt/linux-a64/syscall.c` and `rt/linux-rv64/syscall.c` (the generic table; x8/a7 and
x0–x5/a0–a5), each with its `start.c` (initial stack and auxv: AT_HWCAP per ISA) and TLS register. rv2c-rt.c
and a2c-rt.c already implement the generic-table subset these programs use (on WASI), which is what would move.

**Front ends**:

- *RV64*: rv2c's decoder and per-instruction C (rv2c.py, ~640 lines) ported to Rust in `crates/lifter/src/rv64.rs`
  (no dependency: RV64GC decodes in a few hundred lines). Its function grouping (symbols, ~600-instruction C
  functions, registers as locals) maps to `Body` per function, with the back end's split instead of its own.
  Its call scheme (`rv_call` until pc == return address and sp matches) is what pisco's Linux-app functions do
  with `c->resume`.
- *AArch64*: a2c's emitter on a Rust decoder. a2c decodes with Capstone (Python); the Rust options are the
  `capstone` crate (C library, BSD-3-Clause) or `yaxpeax-arm` (0BSD/MIT). a2c's analyses (adrp+add code
  pointers as entries, jump tables, its dispatch cache) move to the front end; the dispatch cache is the
  back end's `rt_dispatch` cache already.

**Order of work** (each step checkable against the demo's CRCs and Doom's last picture, 3ac75f8d):

1. backend.rs out of main.rs, byte-identical output (done).
2. `Lifted`/`Body` as the boundary: the x86 front end returns them, the back end writes the files;
   byte-identical output again.
3. `rt/linux/` split from `rt/linux-x64/` with the x86-64 entry layer; the x86 CoreMark/Doom unchanged.
4. RV64 front end + `rt/linux-rv64/`: CoreMark (crcfinal 0x5275 at 30k), then Doom; compare speed with
   rv2c (1,175–1,227 fps alone, 13–16k CoreMark it/s): it should not be slower, as the C per instruction is
   the same and the back end adds only the part split.
5. AArch64 front end + `rt/linux-a64/`, then busybox through `a2c/difftest.py`'s Unicorn comparison.
6. README: "rv2c and a2c are front ends of pisco's lifter"; delete the Python translators.

Estimate: steps 2–3 a day; 4 and 5 two to three days each with the differential tests. Not attempted in this
round beyond step 1.
