// SPDX-License-Identifier: GPL-2.0-or-later
// The Atari 800XL at power-on, with a cartridge: the cartridge read from the app's folder, the OS's reset done here
// (os.c), and the dispatcher that runs the lifted code. A lifted function runs until control leaves its 1 KB unit or
// an event is due (a26_event: a line of the picture ends); the dispatcher then lets ANTIC catch up, takes an NMI if one
// is pending, runs an OS entry point if the program counter is at one, or calls the unit's function.
#include "rt.h"
#include "gpu_ring.h"
#include "atari-800xl/a8.h"

int rt_trace;
A8Cpu a8;
u8 a8_ram[65536];
u64 a8_event;
u8 a8_cart_bytes[16384];

u8 a8_read(u16 a) {
  if (a >= 0x8000 && a < 0xC000) return a8_cart_bytes[a - 0x8000];
  if (a >= 0xD000 && a < 0xD800) switch (a & 0xFF00) {
    case 0xD000: return a8_gtia_read(a);
    case 0xD200: return a8_pokey_read(a);
    case 0xD300: return a8_pia_read(a);
    case 0xD400: return a8_antic_read(a);
    default: return 0xFF;
  }
  return a8_ram[a];
}
void a8_write(u16 a, u8 v) {
  if (a >= 0x8000 && a < 0xC000) return;   // the cartridge
  if (a >= 0xD000 && a < 0xD800) { switch (a & 0xFF00) {
    case 0xD000: a8_gtia_write(a, v); return;
    case 0xD200: a8_pokey_write(a, v); return;
    case 0xD300: a8_pia_write(a, v); return;
    case 0xD400: a8_antic_write(a, v); return;
    default: return;
  } }
  a8_ram[a] = v;
}

void a8_trap(const char *why) {
  rt_log("atari-800xl: %s at 0x%04x (a=%02x x=%02x y=%02x s=%02x, cycle %llu)", why, a8.pc, a8.a, a8.x, a8.y, a8.s, a8.cyc);
  rt_gpu_drain();
  rt_exit_process(3);
  for (;;) {}
}

// rt/core.c's search of lifted x86 functions: a cartridge has none
void rt_call(Cpu *c, u64 t) { (void)c; rt_fatal("atari-800xl: a call to x86 code at 0x%llx", t); }
u64 rt_guest_call(Cpu *c, u64 fn, u64 a0, u64 a1, u64 a2, u64 a3) { (void)a0; (void)a1; (void)a2; (void)a3; rt_call(c, fn); return 0; }

int main(int argc, char **argv) {
  (void)argc; (void)argv;
  const char *e = getenv("SW_TRACE"); rt_trace = e ? atoi(e) : 0;
  const ModuleDef *m = &rt_modules[0];
  if (m->size != sizeof a8_cart_bytes) rt_fatal("atari-800xl: the cartridge is %llu bytes, a standard 16 KB one is read", m->size);
  if (host_read_file(m->name, (u32)strlen(m->name), 0, m->size, (u64)(uptr)a8_cart_bytes) != m->size) rt_fatal("atari-800xl: cannot read %s", m->name);
  a8_antic_reset();
  a8_pokey_start();
  a8_os_reset();
  rt_log("atari-800xl: 16 KB cartridge, started at 0x%04x", a8.pc);
  for (;;) {
    if (a8.cyc >= a8_event) a8_antic_sync();
    if (a8_nmi) { a8_os_nmi(); continue; }
    u16 pc = a8.pc;
    if (pc >= 0x8000 && pc < 0xC000) { a8_fn[(pc - 0x8000) >> 10][0](); continue; }
    if (a8_os_call()) continue;
    a8_trap(pc < 0x8000 ? "code in RAM (not lifted)" : "code where there is no ROM");
  }
}
