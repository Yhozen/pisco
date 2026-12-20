# rv2c and a2c as front ends of pisco's lifter: design, and what exists

Status (2026-12-07, 16:2x -03): **RV64 and AArch64 are front ends of the lifter**, their runtimes share one
generic-table Linux layer (`rt/linux-generic`); the shared boundary (step 2) and one Linux layer with x86-64 are not done.

- Step 1 (below) is done: the lifter's ISA-independent passes over emitted C sit in `crates/lifter/src/backend.rs`,
  moved without change (CoreMark `LIFTER_LOCAL_REGS=all` and Doom lifts byte-identical, 18 files).
- Step 4 is done in the simpler shape pisco already uses for its 6502 front end (`atari2600.rs`): a module of
  its own with its own runtime, not yet through a shared `Lifted`/`Body` boundary. `crates/lifter/src/rv64.rs`
  is rv2c.py ported to Rust; the lifter takes it for any riscv64 ELF (`e_machine` 243) and writes `app.c`,
  `app_rv64.h`, `app_<n>.c` and `app.env` (`OS=linuxrv64`); `tools/build-app.sh` builds it with
  `base/linux-rv64:1` (`rt/linux-rv64/`, rv2c's runtime moved: the generic-table Linux calls on WASI).
  Checked: its C is byte-identical to rv2c.py's for the CoreMark and Doom builds, the stripped CoreMark, Doom
  and isa binaries and the stripped busybox (366k instructions), also with `RV2C_BUDGET=1`; built by
  build-app.sh, in the guest CoreMark gives crcfinal 0x5275 (30k) and 0xd340 (100k) and Doom's timedemo
  7156 frames, fnv1a 3ac75f8d; speed equal to rv2c's module (interleaved, see JOURNAL.md 12:4x–12:5x).
- Step 5 is done in the same shape: `crates/lifter/src/a64.rs` is a2c.py ported to Rust, decoding with
  Capstone through `capstone-sys` (the C library built into the lifter, the same 5.0 line a2c's Python binding
  uses). The lifter takes it for any aarch64 ELF (`e_machine` 183): `app.c`, `app_a64.h`, `app_<n>.c`,
  `app.env` (`OS=linuxa64`), built with `base/linux-a64:1` (`rt/linux-a64/`, a2c's runtime; `A_MEM_MB`).
  Checked: byte-identical to a2c.py's C for CoreMark, isa, Doom (stripped and with symbols) and Alpine's
  busybox-static (225,774 instructions, 31 files), and for 25 binaries whose code words were half replaced by
  random ones (a2c.py's exception paths: every "not translated" trap the same; a2c.py itself crashed on a 26th,
  in its jump-table scan, which the port gets through). In the guest CoreMark crcfinal 0x5275 / 0xd340 and
  Doom 7156 frames, fnv1a 3ac75f8d, speed equal to a2c's module (JOURNAL.md 13:1x–13:3x). One build fix
  was needed: build-app.sh compiles lifted code `-ffreestanding`, which made a2c's fixed-size `memcpy`s
  calls (CoreMark 10.3k instead of 15k it/s); `rt/linux-a64/a64.h` maps them to `__builtin_memcpy`.
  The x86 path is untouched: x86-64 lifts byte-identical (the same 18 files).
- Step 3, part of it (2026-12-07 16:1x): the two generic-table runtimes share one Linux layer,
  `rt/linux-generic/` (`lg_sys`: the system calls by number; `lg_start`: segments, brk/mmap, the initial
  stack and auxv), moved from `rt/linux-a64/sys.c`; `rt/linux-rv64/sys.c` and `rt/linux-a64/sys.c` keep their
  memory, registers, traps and how a program exits (rv64: `exiting` checked by the lifted code; a64: exit()).
  This fixed the RV64 runtime's errors: its copy returned wasi-libc's errno numbers to the guest (busybox
  `cat /nonexistent` said "No error information", `mkdir /tmp` "Not a directory"; now "No such file or
  directory" / "File exists"), and it lacked dup3 and a closed fd 0-2 taken by the next open. CoreMark
  (crclist 0xe714, crcfinal 0x5275 at 30k) and the Doom timedemo (7156 frames, fnv1a 3ac75f8d) unchanged
  on both, run under Node's WASI.
- Not done: step 2 (`Lifted`/`Body`), the rest of step 3 (one `rt/linux` with x86-64: `rt/linux-x64` is on
  pisco's host imports, the generic layer on WASI), the `GUEST_ISA` `struct Cpu` (rv64
  keeps its own `struct rv_regs` and a64 its `X[]`/`VR[]`, as the 6502 base keeps its own CPU struct).
  `rv2c/rv2c.py` and `a2c/a2c.py` stay as the references the Rust output is compared with.
- The Rust front ends are difftested against Unicorn 2.1.4 instruction by instruction (2026-12-07 15:1x):
  `lifter --a64-one` / `--rv64-one` write a front end's C for single instructions; `A2C_RUST=<lifter>
  a2c/difftest.py ELF N` runs a2c's difftest on the Rust C, and `rv2c/difftest.py ELF <lifter> N` (new) does
  the same for RV64 (x1-x31, f0-f31, next pc, memory). AArch64: CoreMark 413 shapes / 2,407 of 2,410 runs
  agree, Doom 657 / 4,076 of 4,078, Alpine busybox 3,135 shapes / 4,549 runs agree and none differ (the
  rest fault in Unicorn or are the ~110 rare SIMD/atomic shapes the port leaves as traps, as a2c.py). RV64:
  CoreMark, isa, Doom and busybox (64 / 60 / 80 / 95 instruction names, 846 / 770 / 1,040 / 1,370 runs): no
  differences except a NaN's sign (`fmul.d` of inf × 0 gives the host's default NaN 0xfff8…, RISC-V's
  canonical NaN is 0x7ff8…; rv2c.py the same), fflags (not kept) and Unicorn's missing NaN-boxing of
  single results (not compared). Negative controls (one operator flipped in the C) are caught.
  Since Dec 8 (`tools/proofs/rv64`) a NaN result is RISC-V's canonical NaN, so that sign no longer
  differs.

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
| dispatch: the targets found last (`rt_call_found`), then a sorted address table + 4096-slot cache (`rt_dispatch`, `rt_fn_index`) | rt/rt.h, rt/core.c | no |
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

Estimate: steps 2–3 a day. Steps 4 and 5 took the port (byte-identical by construction, an hour or so each)
instead of a rewrite on the shared boundary.
