// SPDX-License-Identifier: GPL-2.0-or-later
// Snapshots of the machine: everything it is, its RAM, its CPU's registers, its devices, the runtime's own state, is
// in the module's memory, but for what the host's wasm stacks hold (each kernel task's, run.c). A snapshot is taken
// where those hold nothing the guest's own stacks do not: at a poll at a function's start or at a halt, when no task
// waits in a level that a host stack started afresh could not go back to (run.c machine_resumable). The host keeps
// the memory (host_snapshot); a host that goes on from it puts the memory back into a new instance of the same
// module and calls rt_restore, which starts the CPU again where the snapshot was taken, every other task on a new
// host stack when it is switched to, as a task never run starts (docs/linux.md, snapshots). A snapshot after the
// first need not copy what did not change: the RAM's pages written since the last one are marked (mmu.c), and the
// host asks which chunks of the memory to copy (rt_snapshot_plan) while the machine waits in host_snapshot.
#include "machine.h"
#include <wasm_simd128.h>
#include <wasi/libc-environ.h>

HOST("snapshot") s32 host_snapshot(u64 pc);              // the machine's memory, as it is now, kept (the chunks rt_snapshot_plan says); it goes on at pc; 1 when taken
HOST("console_open") void host_console_open(u32 ring);

// the host asks for a snapshot here (any value but 0), and wakes a halted machine as a key typed does
static volatile u32 wanted;
__attribute__((export_name("rt_snapshot_word"))) u32 rt_snapshot_word(void) { return (u32)(uptr)&wanted; }
int machine_snapshot_wanted(void) { return __atomic_load_n(&wanted, __ATOMIC_ACQUIRE) != 0; }

// the C library's thread pointer (a wasm global, not memory): what it was is put back on restore
__asm__(
  ".globaltype __tls_base, i32\n"
  ".globl rt_tls_get\n.type rt_tls_get,@function\nrt_tls_get:\n.functype rt_tls_get () -> (i32)\nglobal.get __tls_base\nend_function\n"
  ".globl rt_tls_set\n.type rt_tls_set,@function\nrt_tls_set:\n.functype rt_tls_set (i32) -> ()\nlocal.get 0\nglobal.set __tls_base\nend_function\n");
u32 rt_tls_get(void); void rt_tls_set(u32);
static u32 tls;

// which chunks of the module's memory (chunk bytes each, a power of two from 4 KiB to 64 KiB) a snapshot copies: a
// byte for each, 0 when it is as it was at the last snapshot (all RAM, no page of it written since; never with all),
// 1 when it is zeros, 2 when it is to be copied. The rest of the memory (the runtime's own) is always looked at
static u8 *plan; static u32 plan_n;
static int zeros(const u8 *p, u32 n) {
  v128_t a = wasm_i64x2_splat(0);
  for (u32 k = 0; k < n; k += 64) a = wasm_v128_or(a, wasm_v128_or(wasm_v128_or(wasm_v128_load(p + k), wasm_v128_load(p + k + 16)), wasm_v128_or(wasm_v128_load(p + k + 32), wasm_v128_load(p + k + 48))));
  return !wasm_v128_any_true(a);
}
__attribute__((export_name("rt_snapshot_plan"))) u32 rt_snapshot_plan(u32 chunk, u32 all) {
  u32 n = (u32)(__builtin_wasm_memory_size(0) * 65536ull / chunk);
  if (n > plan_n) { free(plan); plan = malloc(n + 65536); plan_n = n + 65536; if (!plan) rt_fatal("machine: no memory for a snapshot's plan"); }
  n = (u32)(__builtin_wasm_memory_size(0) * 65536ull / chunk);   // (the memory may have grown for the plan)
  u64 r0 = (uptr)ram, r1 = r0 + ram_size;
  for (u32 i = 0; i < n; i++) {
    u64 a = (u64)i * chunk; const u8 *p = (const u8 *)(uptr)a;
    if (!all && a >= r0 && a + chunk <= r1 && !memchr(ram_dirty + ((a - r0) >> 12), 1, chunk >> 12)) { plan[i] = 0; continue; }
    plan[i] = zeros(p, chunk) ? 1 : 2;
  }
  return (u32)(uptr)plan;
}
// where the RAM is in the module's memory (what a host says of a snapshot: how much of it is the guest's RAM)
// (two u32s: its address and its size in 4 KiB pages)
static u32 ram_at[2];
__attribute__((export_name("rt_snapshot_ram"))) u32 rt_snapshot_ram(void) { ram_at[0] = (u32)(uptr)ram; ram_at[1] = (u32)(ram_size >> 12); return (u32)(uptr)ram_at; }
// from now on, what is written is marked: every TLB entry that lets a page be written goes
static void dirty_clear(void) { memset(ram_dirty, 0, ram_size >> 12); mmu_flush(); }

void machine_snapshot(Cpu *c, u64 pc) {
  (void)c;
  if (net_present()) { __atomic_store_n(&wanted, 0, __ATOMIC_RELEASE); rt_log("machine: no snapshot of a machine with a network (its peers' connections are not in it)"); return; }
  if (!machine_resumable()) return;   // (a task waits in a fault's handler: at the next poll)
  uart_flush();
  tls = rt_tls_get();
  __atomic_store_n(&wanted, 0, __ATOMIC_RELEASE);   // (cleared first: the snapshot does not ask for itself again)
  if (host_snapshot(pc)) dirty_clear();
}

// a snapshot's memory is in place (the host put it there, in a new instance of this module, its programs' modules
// loaded as they were): the CPU goes on at pc
__attribute__((export_name("rt_restore"))) void rt_restore(u64 pc) {
  rt_tls_set(tls);
  dirty_clear();   // (what changes is marked from the snapshot this goes on from)
  // how the clock goes is this host's, not the one's that took the snapshot: its environment (SW_CONSOLE), and its
  // input open (a pipe that ended there would leave an idle machine jumping from timer to timer, its clock far ahead)
  __wasilibc_deinitialize_environ(); __wasilibc_initialize_environ();
  mc_paced = machine_paced();
  if (console) console->eof = 0;
  apic_clock_restored();
  if (console) host_console_open((u32)(uptr)console);
  p9_restored();
  if (mc_trace) rt_log("machine: a snapshot goes on at 0x%llx, the clock at %llu ns", pc, mc.now);
  machine_restart(pc);
}
