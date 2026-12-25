// SPDX-License-Identifier: GPL-2.0-or-later
// The lifted C of seq32.py's functions built as PISCO builds a 32-bit program's (wasm32.c's flags, the lifted C a
// translation unit of its own), run by wasm32.mjs in Node: a reactor that takes seq32.h's Seq32 records in place of
// run32.h's (w32_size says how long one is). `seq32 random <n> <seed> <results>` compares its runs with the CPU's.
#include <setjmp.h>
#include <stdint.h>
#include <string.h>
#include "cpu.h"
#define FORM_LIFTED 1   // (glue.h: the lifted C's functions and addresses alone)
#include GLUE
#include "seq32.h"
#define COUNT (sizeof lifted_fns / sizeof *lifted_fns)

static jmp_buf stop;
void rt_trap(u64 addr) { (void)addr; longjmp(stop, 2); }
void rt_unimpl(u64 addr) { (void)addr; longjmp(stop, 3); }
void rt_call(Cpu *c, u64 t) { (void)c; (void)t; longjmp(stop, 3); }
void rt_dispatch(Cpu *c, u64 t) { (void)c; (void)t; longjmp(stop, 3); }
void rt_again(Cpu *c, void (*fn)(Cpu *)) { fn(c); }   // (rt/core.c's)
#ifdef GUEST_DOS
// (pushfd and popfd of a DOS program carry the interrupt flag, which is the runtime's: set, as in a user's program here)
void rt_cli(Cpu *c) { (void)c; }
void rt_sti(Cpu *c) { (void)c; }
int rt_if(Cpu *c) { (void)c; return 1; }
void dos_divide_error(Cpu *c, u32 ip, u32 next) { (void)c; (void)ip; (void)next; longjmp(stop, 2); }
void dos_ret_int(Cpu *c, u32 stub) { (void)c; (void)stub; longjmp(stop, 3); }
void dos_note_copy(u32 dst, u32 src, u32 bytes) { (void)dst; (void)src; (void)bytes; }
u32 dos_rt, dos_code_delta, dos_blob_delta;
int dos_budget;
void dos_poll(Cpu *c) { (void)c; }
#endif

static Cpu c;
static Seq32 io;
static uint8_t before[WIN_SIZE], *win;
static uint32_t fn = ~0u;
#define EXPORT(name) __attribute__((export_name(name)))
EXPORT("w32_size") int w32_size(void) { return (int)sizeof(Seq32); }
EXPORT("w32_init") Seq32 *w32_init(void) {
  uint8_t *volatile at = (uint8_t *)(uintptr_t)WIN_AT; win = at;
  if ((uintptr_t)&io < WIN_AT + WIN_SIZE || (uintptr_t)__builtin_frame_address(0) < WIN_AT + WIN_SIZE) return 0;
  win_fill(before);
  return &io;
}
static void left(void) {
  io.nd = win_same(win, before) ? 0 : win_diff(win, before, io.diff, 16); io.hash = 0;
  if (io.nd) { io.hash = win_hash(win); memcpy(win, before, WIN_SIZE); }
}
EXPORT("w32_run") int w32_run(void) {
  if (io.fn >= COUNT) return 1;
  if (io.fn != fn) { fn = io.fn; win_at(before, lifted_at[fn]); memcpy(win, before, WIN_SIZE); }
  memcpy(before + (XD - WIN_AT), io.xd, XD_SIZE); memcpy(win + (XD - WIN_AT), io.xd, XD_SIZE);
  memset(&c, 0, sizeof c);
  for (int i = 0; i < 8; i++) c.r[i] = io.r[i];
  c.r[4] = ESP_IN;
  x87_to_cpu(&c, &io);
  int s = setjmp(stop);
  if (!s) lifted_fns[io.fn](&c);
  for (int i = 0; i < 8; i++) io.r[i] = (uint32_t)c.r[i];
  io.stopped = (uint32_t)s;
  x87_from_cpu(&c, &io);
  left();
  return 0;
}
EXPORT("w32_trapped") void w32_trapped(void) {
  for (int i = 0; i < 8; i++) io.r[i] = (uint32_t)c.r[i];
  io.stopped = 5;
  x87_from_cpu(&c, &io);
  left();
}
