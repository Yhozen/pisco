// SPDX-License-Identifier: GPL-2.0-or-later
// The lifted C of gen32.py's forms built as PISCO builds a 32-bit program's lifted C (crates/pisco/src/build.rs
// cflags: wasi-sdk's clang for wasm32 with threads and atomics, -fno-strict-aliasing, GUEST_BITS=32, GUEST_DOS for the
// LE, setjmp as wasm exceptions; the lifted C a translation unit of its own, as an app's is, so that its memory goes
// through rt_gm_base), with the real rt/cpu.h; run by wasm.mjs in Node. Linked with --global-base above run32.h's
// window: the window's addresses are linear memory nothing else uses. `native32 random <n> <seed> <results>`
// compares this build's runs with the CPU's.
//
// A reactor: wasm32.mjs puts each Run32 record (run32.h), a form and the registers going in, at w32_init's address,
// calls w32_run, and takes back the registers the lifted C leaves (the x87's too), whether it stopped, and what it left
// in the window.
// A trap (wasm's own stop: an atomic access not aligned, an address past the memory) ends that run only: wasm32.mjs
// calls w32_trapped, and the run reads as stopped 5.
#include <setjmp.h>
#include <string.h>
#include "cpu.h"
#define X87_CPU 1
#define FORM_LIFTED 1   // (glue.h: the lifted C's functions and addresses alone)
#include GLUE
#include "run32.h"
#define COUNT (sizeof lifted_forms / sizeof *lifted_forms)

static jmp_buf stop;
void rt_trap(u64 addr) { (void)addr; longjmp(stop, 2); }
void rt_unimpl(u64 addr) { (void)addr; longjmp(stop, 3); }
void rt_call(Cpu *c, u64 t) { (void)c; (void)t; longjmp(stop, 3); }
void rt_dispatch(Cpu *c, u64 t) { (void)c; (void)t; longjmp(stop, 3); }
#ifdef GUEST_DOS
// (the interrupt flag of pushfd and popfd: native32.c's)
void rt_cli(Cpu *c) { (void)c; }
void rt_sti(Cpu *c) { (void)c; }
int rt_if(Cpu *c) { (void)c; return 1; }
// as native32.c's
static int dos_resume;
void dos_divide_error(Cpu *c, u32 ip, u32 next) { (void)c; (void)ip; (void)next; if (!dos_resume) longjmp(stop, 2); }
void dos_ret_int(Cpu *c, u32 stub) { (void)c; (void)stub; longjmp(stop, 3); }
void dos_note_copy(u32 dst, u32 src, u32 bytes) { (void)dst; (void)src; (void)bytes; }
u32 dos_rt, dos_code_delta, dos_blob_delta;
int dos_budget;
void dos_poll(Cpu *c) { (void)c; }
u16 rt_rseg(Cpu *c, unsigned seg) { return seg > 5 ? 0 : c->sel[seg]; }   // (rt/dos/seg.c's: a run begins with every selector 0)
#endif

static Cpu c;    // (static: what the lifted C wrote before a longjmp or a trap is kept)
static Run32 io;
static uint8_t before[WIN_SIZE], *win;
static uint32_t form = ~0u;
#define EXPORT(name) __attribute__((export_name(name)))
// the lifted C's x87 from the record, and SLOT's bytes in the window (and in what it is compared with)
static void x87_in(void) {
  x87_to_cpu(&c, &io);
  memcpy(before + (SLOT - WIN_AT), io.slot, SLOT_SIZE); memcpy(win + (SLOT - WIN_AT), io.slot, SLOT_SIZE);
}
// where wasm32.mjs puts each record (0: the program's data or stack would be below the window's end)
EXPORT("w32_init") Run32 *w32_init(void) {
  uint8_t *volatile at = (uint8_t *)(uintptr_t)WIN_AT; win = at;   // (an address, not an object the compiler knows)
  if ((uintptr_t)&io < WIN_AT + WIN_SIZE || (uintptr_t)__builtin_frame_address(0) < WIN_AT + WIN_SIZE) return 0;
  win_fill(before);
  return &io;
}
// the window after a run: what differs, then put back
static void left(void) {
  io.nd = win_same(win, before) ? 0 : win_diff(win, before, io.diff, 16); io.hash = 0;
  if (io.nd) { io.hash = win_hash(win); memcpy(win, before, WIN_SIZE); }
}
// io's form from io's registers; what it leaves, in io. 1: no such form
EXPORT("w32_run") int w32_run(void) {
  if (io.form >= COUNT) return 1;
  if (io.form != form) { form = io.form; win_at(before, lifted_at[form]); memcpy(win, before, WIN_SIZE); }
  memset(&c, 0, sizeof c);
  for (int i = 0; i < 8; i++) c.r[i] = io.r[i];
  c.r[4] = ESP_IN;
  x87_in();
#ifdef GUEST_DOS
  dos_resume = (int)io.resume;
#endif
  int s = setjmp(stop);
  if (!s) lifted_forms[io.form](&c);
  for (int i = 0; i < 8; i++) io.r[i] = (uint32_t)c.r[i];
  io.stopped = (uint32_t)s;
  x87_from_cpu(&c, &io);
  left();
  return 0;
}
// the run trapped (wasm32.mjs caught it): it stopped there, 5
EXPORT("w32_trapped") void w32_trapped(void) {
  for (int i = 0; i < 8; i++) io.r[i] = (uint32_t)c.r[i];
  io.stopped = 5;
  x87_from_cpu(&c, &io);
  left();
}
