// SPDX-License-Identifier: GPL-2.0-or-later
// The Atari 2600 at power-on: the cartridge read from the app's folder, the 6507 reset (the program counter from the
// vector at 0x1FFC), and the dispatcher that runs the lifted code. A lifted function runs until control leaves its
// window (a jump elsewhere, a return, a bank switched under it); the dispatcher then calls the function of the unit the
// window of a26.pc shows now. The bus is here too: RAM is reached by the lifted code itself (atari.h), the rest comes
// through a26_read and a26_write.
#include "rt.h"
#include "gpu_ring.h"
#include "atari-2600/atari.h"

int rt_trace;
A26Cpu a26;
u8 a26_ram[128];

u8 a26_read(u16 a) {
  if (a & 0x1000) return a26_cart_read(a);
  if (!(a & 0x80)) return a26_tia_read(a);
  if (!(a & 0x200)) return a26_ram[a & 0x7F];
  return a26_riot_read(a);
}
void a26_write(u16 a, u8 v) {
  if (a & 0x1000) { a26_cart_write(a, v); return; }
  if (!(a & 0x80)) { a26_tia_write(a, v); return; }
  if (!(a & 0x200)) { a26_ram[a & 0x7F] = v; return; }
  a26_riot_write(a, v);
}

void a26_trap(const char *why) {
  rt_log("atari-2600: %s at 0x%04x (a=%02x x=%02x y=%02x s=%02x, cycle %llu; windows show units %u %u %u %u)", why, a26.pc,
         a26.a, a26.x, a26.y, a26.s, a26.cyc, a26.map[0], a26.map[1], a26.map[2], a26.map[3]);
  rt_gpu_drain();
  rt_exit_process(3);
  for (;;) {}
}

// rt/core.c's search of lifted x86 functions: a cartridge has none
void rt_call(Cpu *c, u64 t) { (void)c; rt_fatal("atari-2600: a call to x86 code at 0x%llx", t); }
u64 rt_guest_call(Cpu *c, u64 fn, u64 a0, u64 a1, u64 a2, u64 a3) { (void)a0; (void)a1; (void)a2; (void)a3; rt_call(c, fn); return 0; }

int main(int argc, char **argv) {
  (void)argc; (void)argv;
  const char *e = getenv("SW_TRACE"); rt_trace = e ? atoi(e) : 0;
  a26_cart_load();
  // the 6507's reset: the stack pointer three below where it was (0 at power-on), interrupts off
  a26.s = 0xFD; a26.i = 1;
  a26.pc = (u16)(a26_cart_read(0x1FFC) | a26_cart_read(0x1FFD) << 8);
  a26.cyc = 7;
  a26_riot_input(0xFF, 0x0B);
  a26_audio_start();
  rt_log("atari-2600: %u KB cartridge, %u units, reset to 0x%04x", a26_units, a26_units, a26.pc);
  for (;;) {
    u16 pc = a26.pc; a26.hi = pc & 0xE000;
    if (!(pc & 0x1000)) a26_trap("code outside the cartridge (RAM or a chip)");
    unsigned s = (pc >> 10) & 3;
    void (*f)(void) = a26_fn[a26.map[s]][s];
    if (!f) a26_trap("a window showing a unit that was not lifted for it");
    f();
  }
}
