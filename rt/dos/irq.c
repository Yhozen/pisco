// SPDX-License-Identifier: GPL-2.0-or-later
// Interrupts and the hardware behind them: the protected-mode vectors and their default handlers, the PIC (masks,
// end of interrupt), the PIT (channel 0's rate: the timer interrupt), the keyboard controller (port 60h: the page's
// keys as scan codes, set 1) and the port I/O of everything else (vga.c, sb.c).
// Lifted code cannot be interrupted; it polls instead: each jump back counts down dos_budget (rt/cpu.h DOS_POLL),
// and at zero dos_poll takes what is due: timer ticks on the app's clock, keys, a frame for the page. A handler runs
// as a nested call on the program's stack (EFLAGS, CS, EIP pushed; its iretd pops them), with interrupts off; none is
// taken while one runs. Under a virtual clock (SW_CLOCK) each poll moves the clock on by a fixed step, so a run is
// the same every time.
#include <math.h>
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "dos.h"
#include "input.h"

FarPtr dos_pm_vec[256];
u32 dos_real_vec[256];
int dos_if = 1;
int dos_budget = 1;
u64 dos_ticks;
static int in_irq;

int dos_is_stub(u32 off) { return off >= STUB_BASE && off < STUB_BASE + 256 * 16; }
void dos_irq_init(void) { for (int i = 0; i < 256; i++) { dos_pm_vec[i].sel = SEL_CODE; dos_pm_vec[i].off = STUB_BASE + 16u * i; dos_real_vec[i] = M32(4 * i); } }

extern volatile u32 rt_last_pc;
static u32 cli_pc, mask_pc;   // (--trace-pc: where interrupts were last turned off, and the PIC's mask last set: dos_irq_state)
void rt_cli(Cpu *c) { (void)c; dos_if = 0; cli_pc = rt_last_pc; }
// (an interrupt waiting is taken right after `sti`: a driver that opens a window of a few instructions for its
// card's interrupt, `sti ... cli` inside a loop whose jump back, where the poll is, has them off: Miles' SBDIG.ADV)
static int sb_irq_now(void);
void rt_sti(Cpu *c) { int was = dos_if; dos_if = 1; if (!was && sb_irq_now()) dos_call_vector(c, 0x0D); }
int rt_if_get(void) { return dos_if; }
void rt_if_set(Cpu *c, int on) { if (on) rt_sti(c); else dos_if = 0; }

// ---- the keyboard controller ----
static u8 kq[256]; static u32 kq_head, kq_tail; static u8 port60;
void dos_key_scan(u8 code) { if (kq_tail - kq_head < sizeof kq) kq[kq_tail++ % sizeof kq] = code; }
u8 dos_key_port60(void) { return port60; }
static u8 key_shift;   // BIOS shift flags (0x417)
// the BIOS's own keyboard handler: a scan code into its buffer (ASCII, scan) for int 16h
static const char lower[] = "\0\0331234567890-=\b\tqwertyuiop[]\r\0asdfghjkl;'`\0\\zxcvbnm,./\0*\0 ";
static const char upper[] = "\0\033!@#$%^&*()_+\b\tQWERTYUIOP{}\r\0ASDFGHJKL:\"~\0|ZXCVBNM<>?\0*\0 ";
static void bios_key(u8 code) {
  static int e0; if (code == 0xE0) { e0 = 1; return; }
  int up = code & 0x80; u8 s = code & 0x7F;
  u8 bit = s == 0x2A ? 2 : s == 0x36 ? 1 : s == 0x1D ? 4 : s == 0x38 ? 8 : 0;
  if (bit) { if (up) key_shift &= ~bit; else key_shift |= bit; M8(BDA(0x17)) = key_shift; e0 = 0; return; }
  if (up) { e0 = 0; return; }
  u8 ascii = 0;
  if (!e0 && s < sizeof lower - 1) ascii = (u8)((key_shift & 3) ? upper[s] : lower[s]);
  if (key_shift & 4 && ascii >= 'a' && ascii <= 'z') ascii -= 0x60;
  if (e0 && s == 0x1C) ascii = 13;
  e0 = 0;
  u16 head = M16(BDA(0x1A)), tail = M16(BDA(0x1C)), next = tail + 2 >= 0x3E ? 0x1E : tail + 2;
  if (next == head) return;
  M16(0x400 + tail) = (u16)(s << 8 | ascii); M16(BDA(0x1C)) = next;
}

// ---- the PIC and the PIT ----
static u8 pic_mask = 0xB8, pic2_mask = 0xFF;   // as a BIOS leaves it: the timer, the keyboard, the cascade, COM and the floppy on
static u32 pit_div = 65536, pit_latch_mode[3], pit_write_lo[3], pit_lo[3], pit_div2 = 65536; static int pit_read_hi[3];
static u64 last_tick_us, start_us;
static double tick_us(void) { return pit_div * 1000000.0 / 1193182.0; }
static u16 pit_count(int ch) {
  u32 div = ch == 0 ? pit_div : pit_div2; u64 now = rt_uptime_us() - start_us;
  return (u16)(div - (u32)(fmod((double)now * 1.193182, (double)div)));
}

// The real-time clock's CMOS (ports 70h/71h): the date and time (BCD, the host's), and its periodic interrupt, IRQ 8
// (int 70h) at 32768 >> (rate - 1) Hz when register B's bit 6 is on (the Miles library's timer: 1024 Hz by default)
static u8 cmos_index, cmos_a = 0x26, cmos_b = 0x02, cmos_c; static u64 rtc_last_us;
static double rtc_period_us(void) { u32 r = cmos_a & 15; if (r < 3) r = 6; return 1000000.0 / (32768 >> (r - 1)); }
static u8 bcd(int v) { return (u8)((v / 10) << 4 | v % 10); }
static u8 cmos_read(void) {
  time_t t = (time_t)(rt_now_us() / 1000000); struct tm tm; gmtime_r(&t, &tm);
  switch (cmos_index) {
  case 0x00: return bcd(tm.tm_sec); case 0x02: return bcd(tm.tm_min); case 0x04: return bcd(tm.tm_hour);
  case 0x06: return bcd(tm.tm_wday + 1); case 0x07: return bcd(tm.tm_mday); case 0x08: return bcd(tm.tm_mon + 1); case 0x09: return bcd(tm.tm_year % 100);
  case 0x0A: return cmos_a & 0x7F; case 0x0B: return cmos_b;
  case 0x0C: { u8 v = cmos_c; cmos_c = 0; return v; }   // the flags: read, they are off
  case 0x0D: return 0x80;   // the battery: good
  case 0x32: return bcd(19 + (tm.tm_year >= 100)) ; default: return 0;
  }
}
static void cmos_write(u8 v) {
  if (cmos_index == 0x0A) cmos_a = v;
  else if (cmos_index == 0x0B) { if ((v & 0x40) && !(cmos_b & 0x40)) { rtc_last_us = rt_uptime_us(); DOS_LOG("dos: the clock's periodic interrupt at %.0f Hz", 1000000.0 / rtc_period_us()); } cmos_b = v; }
}

// ---- handlers ----
// A handler ends with its iretd, which may be deep in the functions it called (Daggerfall's timer handler chains to
// the vector it replaced from a function of its dispatcher: it puts its stack back, then `retf`s to the old handler,
// whose iretd ends the interrupt): when ESP is back where the interrupt's frame was, the handler is done, whatever
// C frames of lifted functions are still open (dos_iret jumps out of them).
typedef struct VecFrame { jmp_buf jb; u32 sp; struct VecFrame *prev; } VecFrame;
static VecFrame *vframe;
void dos_iret(Cpu *c) { if (vframe && (u32)R[RSP] == vframe->sp) longjmp(vframe->jb, 1); }
// SW_WATCH32=<hex address>: a guest dword checked at each poll, software interrupt and hardware interrupt's entry and
// end (any build, no --trace-pc); a change is logged with where it was seen, the registers, segments and the stack
// (its return addresses name the callers); SW_WATCH_MAX=<n> changes (40)
void dos_watch(Cpu *c, const char *where, u32 n) {
  static s64 at = -2; static u32 was; static int said, max = 40;
  if (at == -2) { const char *e = getenv("SW_WATCH32"); at = e && *e ? (s64)strtoull(e, 0, 16) : -1; e = getenv("SW_WATCH_MAX"); if (e) max = atoi(e); if (at >= 0) was = M32((u64)at); }
  if (at < 0 || said >= max) return;
  u32 now = M32((u64)at); if (now == was) return;
  said++; char b[260]; int k = 0; u32 ss = (u32)c->sb[2];
  for (int i = 0; i < 12; i++) k += snprintf(b + k, sizeof b - k, " %04x", M16(ss + (u16)(R[RSP] + 2 * i)));
  rt_log("watch32 0x%llx: %08x -> %08x at %s %x (ticks %u): ax %04x bx %04x cx %04x dx %04x si %04x di %04x bp %04x sp %04x es %x cs %x ss %x ds %x; stack%s",
    (unsigned long long)at, was, now, where, n, (u32)dos_ticks, (u16)R[RAX], (u16)R[RBX], (u16)R[RCX], (u16)R[RDX], (u16)R[RSI], (u16)R[RDI], (u16)R[RBP], (u16)R[RSP],
    (u32)(c->sb[0] >> 4), (u32)(c->sb[1] >> 4), ss >> 4, (u32)(c->sb[3] >> 4), b);
  was = now;
  // SW_WATCH32_DUMP=<hex address>,<bytes>: memory there too, at each change
  const char *d = getenv("SW_WATCH32_DUMP");
  if (d) { u32 a = (u32)strtoul(d, 0, 16), nb = 16; const char *cm = strchr(d, ','); if (cm) nb = (u32)atoi(cm + 1); if (nb > 64) nb = 64;
    k = 0; for (u32 i = 0; i < nb; i++) k += snprintf(b + k, sizeof b - k, " %02x", M8(a + i)); rt_log("  at 0x%x:%s", a, b); }
}
void dos_call_vector(Cpu *c, u32 v) {
  dos_watch(c, "interrupt", v);
  FarPtr p = dos_pm_vec[v & 0xFF];
  // (a real-mode program that set the vector in the interrupt table itself, not with int 21h 25h: the Miles
  // library's int 70h; the table holds F000:FF53, the BIOS's iret, until then: start.c)
  if (dos_real) { u32 e = M32(4 * (v & 0xFF)); if (e != 0xF000FF53u && (e >> 16 != p.sel || (e & 0xFFFF) != (u16)p.off)) { p.sel = (u16)(e >> 16); p.off = e & 0xFFFF; } }
  int was_if = dos_if; dos_if = 0; in_irq++;
  u32 sp = (u32)R[RSP];
  VecFrame vf; vf.sp = sp; vf.prev = vframe;
  Landing *landing = c->landing;
  // (CS as the interrupt found it: an iret pops it, also when the handler's iret was reached through a longjmp)
  u64 cs_base = c->sb[1]; u16 cs_sel = c->sel[1];
  // (and the return the interrupted code was making: an interrupt taken in an iret's or popf's own sti, rt_if_set,
  // comes after that iret set dos_rt; the handler's iret would leave its own there: SBDIG's speech IRQ)
  u32 rt_was = dos_rt, rt_cs_was = dos_rt_cs;
  if (!setjmp(vf.jb)) {
    vframe = &vf;
    if (dos_real) {   // a real-mode handler: FLAGS, CS and IP, 16 bits each, and CS its segment's base
      RPUSH16(c->eflags | (was_if ? 0x200 : 0)); RPUSH16(c->sb[1] >> 4); RPUSH16(0);
      if (dos_is_stub(p.off)) dos_stub(c, p.off); else { u32 cs = c->sb[1]; c->sb[1] = (u32)p.sel << 4; c->sel[1] = p.sel; rt_call(c, ((u32)p.sel << 4) + (u16)p.off); c->sb[1] = cs; }
    } else {
    PUSH32(c->eflags | (was_if ? 0x200 : 0)); PUSH32(SEL_CODE); PUSH32(0);
    if (dos_is_stub(p.off)) dos_stub(c, p.off); else dos_call_far(c, p.sel, p.off);
    }
  }
  vframe = vf.prev; c->landing = landing; c->sb[1] = cs_base; c->sel[1] = cs_sel; dos_rt = rt_was; dos_rt_cs = rt_cs_was;
  if ((u32)R[RSP] != sp) { rt_log("dos: the handler of interrupt 0x%x left the stack 0x%x off", v, (u32)R[RSP] - sp); R[RSP] = sp; }
  in_irq--; dos_if = was_if; dos_watch(c, "interrupt end", v);
}
// a vector nobody set: what the BIOS (and DOS) would do; entered with EFLAGS, CS and EIP on the stack
void dos_stub(Cpu *c, u32 off) {
  u32 v = (off - STUB_BASE) / 16;
  switch (v) {
  case 0x08: {   // the BIOS's timer: the tick count, then the user's hook (int 1Ch)
    u32 t = M32(BDA(0x6C)) + 1; if (t >= 0x1800B0) { t = 0; M8(BDA(0x70)) = 1; } M32(BDA(0x6C)) = t;
    if (!dos_is_stub(dos_pm_vec[0x1C].off)) dos_call_vector(c, 0x1C);
    break;
  }
  case 0x09: bios_key(port60); break;
  case 0x1C: case 0x0A: case 0x0B: case 0x0C: case 0x0D: case 0x0E: case 0x0F: case 0x70: case 0x23: case 0x24: break;
  default: DOS_LOG("dos: the default handler of interrupt 0x%x", v); break;
  }
  if (dos_real) RSP16(6); else R[RSP] = (u32)(R[RSP] + 12);   // as iret (real mode) or iretd
  dos_iret(c);
}

// ---- the poll ----
static u32 events_seen;
static void input(void) {
  input_poll();
  u32 n = input_event_count();
  for (; events_seen < n; events_seen++) {
    const InputEvent *e = input_event(events_seen); if (!e) continue;
    if (e->kind == INPUT_KEY) {
      u8 code = e->code;
      if (code & 0x80) dos_key_scan(0xE0);   // DirectInput's extended keys (arrows, keypad Enter, right Ctrl): an E0 prefix
      dos_key_scan((u8)((code & 0x7F) | (e->value ? 0 : 0x80)));
    }
  }
  dos_mouse_poll();
}
extern u8 *dos_smc_copy;
static void dos_smc_check(void) {
  static u32 polls; static int said;
  if (!dos_smc_copy || ++polls % 2000 || said > 200000) return;
  const u8 *now = (const u8 *)GP(0x110000);
  for (u32 i = 0; i < 0x160000; i++) if (now[i] != dos_smc_copy[i]) {
    u32 j = i; while (j < 0x160000 && j - i < 4096 && now[j] != dos_smc_copy[j]) j++;
    rt_log("dos: smc 0x%x..0x%x (%u bytes)", 0x110000 + i, 0x110000 + j, j - i);
    memcpy(dos_smc_copy + i, now + i, j - i); i = j; if (++said > 200000) return;
  }
}
static Cpu *poll_cpu;
static int cmp_u32(const void *a, const void *b) { u32 x = *(const u32 *)a, y = *(const u32 *)b; return x < y ? -1 : x > y; }
static u32 pc_samples[65536], pc_sample_n;   // (--trace-pc: the block each poll finds, the last 65536: dos_irq_state)
// (a run stopped by SW_MAX_FRAMES: why the timer may not be reaching the program)
void dos_irq_state(void) { rt_log("dos: interrupts %s (last cli in block %x), in an interrupt %d, PIC masks %02x %02x (set in block %x); %llu timer ticks, int 8 at %08x, a tick %.0f us", dos_if ? "on" : "off", cli_pc, in_irq, pic_mask, pic2_mask, mask_pc, (unsigned long long)dos_ticks, M32(4 * 8), tick_us());
  if (pc_sample_n) {   // where the polls found the program, most often first (its last 65536 polls)
    static u32 v[65536]; u32 n = pc_sample_n < 65536 ? pc_sample_n : 65536; memcpy(v, pc_samples, n * 4);
    qsort(v, n, 4, cmp_u32);
    u32 top[40][2] = {{0}}; for (u32 i = 0; i < n;) { u32 j = i; while (j < n && v[j] == v[i]) j++;
      u32 k = j - i; for (int t = 0; t < 40; t++) if (k > top[t][1]) { memmove(top[t + 1], top[t], (39 - t) * 8); top[t][0] = v[i]; top[t][1] = k; break; } i = j; }
    char b[1200]; int m = 0; for (int t = 0; t < 40 && top[t][1]; t++) m += snprintf(b + m, sizeof b - m, " %x:%u", top[t][0], top[t][1]);
    rt_log("dos: polls found the program at (block:count, of %u):%s", n, b);
  }
  if (poll_cpu) { Cpu *c = poll_cpu; rt_log("dos: segments es %x cs %x ss %x ds %x fs %x; sp %x bp %x; DS:0151 %04x, 3d40:0151 %04x", (u32)(c->sb[0] >> 4), (u32)(c->sb[1] >> 4), (u32)(c->sb[2] >> 4), (u32)(c->sb[3] >> 4), (u32)(c->sb[4] >> 4), (u32)R[RSP] & 0xFFFF, (u32)R[RBP] & 0xFFFF, M16(c->sb[3] + 0x151), M16(0x3d400 + 0x151)); } }
static int sb_irq_now(void) { return !(pic_mask & 0x20) && dos_sb_irq() && !in_irq; }
void dos_poll(Cpu *c) {
  poll_cpu = c; pc_samples[pc_sample_n++ & 0xFFFF] = rt_last_pc;
  dos_watch(c, "poll", 0);
  dos_smc_check();
  dos_budget = 4000;
  if (rt_clock_virtual()) rt_clock_advance(250);
  u64 now = rt_uptime_us();
  if (!last_tick_us) last_tick_us = now;
  input();
  dos_vga_frame_due();
  { static int dbg = -1; static unsigned n; if (dbg < 0) dbg = getenv("SW_SB_LOG") != 0;
    if (dbg && dos_sb_irq() && (!dos_if || in_irq) && n++ < 50) rt_log("dos: IRQ 5 pending, interrupts off: if %d in_irq %d", dos_if, in_irq); }
  if (!dos_if || in_irq) return;
  double per = tick_us();
  if (now - last_tick_us > 200000) last_tick_us = now - (u64)(per * 2);   // far behind (a load, a breakpoint): do not catch up for ever
  if (!(pic_mask & 1) && now >= last_tick_us + (u64)per) {
    last_tick_us += (u64)per; dos_ticks++;
    dos_call_vector(c, 8);
  }
  if (!(pic_mask & 2) && kq_head != kq_tail && dos_if && !in_irq) {
    port60 = kq[kq_head++ % sizeof kq];
    dos_call_vector(c, 9);
  }
  // the clock's periodic interrupt (IRQ 8, on the second PIC)
  if ((cmos_b & 0x40) && !(pic2_mask & 1) && !(pic_mask & 4) && dos_if && !in_irq) {
    double per2 = rtc_period_us();
    if (now - rtc_last_us > 200000) rtc_last_us = now - (u64)(per2 * 2);
    if (now >= rtc_last_us + (u64)per2) { rtc_last_us += (u64)per2; cmos_c |= 0xC0; dos_call_vector(c, 0x70);
      { static u32 n; if (!(n++ & 4095)) { u32 e = M32(4 * 0x70); DOS_LOG("dos: int 70h %u (%04x:%04x, its word 6 %u)", n, e >> 16, e & 0xFFFF, M16(((e >> 16) << 4) + 6)); } } }
  }
  // the Sound Blaster's (sb.c): IRQ 5, until the handler reads 22Eh
  { static int dbg = -1; static unsigned n; if (dbg < 0) dbg = getenv("SW_SB_LOG") != 0;
    if (dbg && dos_sb_irq() && (pic_mask & 0x20 || !dos_if || in_irq) && n++ < 50) rt_log("dos: IRQ 5 pending, held: mask %02x if %d in_irq %d", pic_mask, dos_if, in_irq); }
  if (!(pic_mask & 0x20) && dos_sb_irq() && dos_if && !in_irq) {
    static int dbg = -1; static unsigned n; if (dbg < 0) dbg = getenv("SW_SB_LOG") != 0;
    if (dbg && n++ < 2000) rt_log("dos: IRQ 5 -> %08x", M32(4 * 0x0D));
    dos_call_vector(c, 0x0D);
  }
}
void rt_hlt(Cpu *c) {
  // waits for the next interrupt: the next tick
  if (!rt_clock_virtual()) { u64 next = last_tick_us + (u64)tick_us(), now = rt_uptime_us(); if (next > now && next - now < 100000) { struct timespec t = {0, (long)(next - now) * 1000}; nanosleep(&t, 0); } }
  dos_poll(c);
}

// ---- ports ----
static u32 in8(Cpu *c, u16 port) {
  // (a read from the ISA bus takes about a microsecond, 16 of the poll's budget of 4000 per 250: a driver that
  // waits for its card's interrupt by counting reads waits as long as on a PC, the card's time going on meanwhile)
  dos_budget -= 16;
  switch (port) {
  case 0x20: return 0; case 0x21: return pic_mask; case 0xA0: return 0; case 0xA1: return pic2_mask;
  case 0x70: return cmos_index; case 0x71: return cmos_read();
  case 0x40: case 0x41: case 0x42: {
    int ch = port - 0x40; u16 v = pit_count(ch);
    if ((pit_latch_mode[ch] & 3) == 3) { int hi = pit_read_hi[ch]; pit_read_hi[ch] ^= 1; return hi ? v >> 8 : v & 0xFF; }
    return (pit_latch_mode[ch] & 3) == 2 ? v >> 8 : v & 0xFF;
  }
  case 0x60: { u8 v = port60; return v; }
  case 0x61: { static u8 t; t ^= 0x30; return 0x0C | t; }   // refresh and channel 2's output toggling (delay loops wait on them)
  case 0x64: return 0x1C | (kq_head != kq_tail ? 1 : 0);
  case 0x201: return 0xFF;   // no joystick
  }
  if (port >= 0x3B0 && port <= 0x3DF) return dos_vga_in(port);
  if (port == 0x228 || port == 0x229) return dos_opl_in(port + 0x160);   // the Sound Blaster's own FM ports
  if (port >= 0x220 && port <= 0x22F) return dos_sb_in(port);
  if (port >= 0x388 && port <= 0x38B) return dos_opl_in(port);   // the FM chip (opl.c)
  if (port <= 0x0F || (port >= 0x80 && port <= 0x8F) || (port >= 0xC0 && port <= 0xDF)) return dos_dma_in(port);
  static u8 told[0x400]; if (port < 0x400 && !told[port]) { told[port] = 1; rt_log("dos: in from port 0x%x (0xFF)", port); }
  (void)c; return 0xFF;
}
static void out8(Cpu *c, u16 port, u8 v) {
  switch (port) {
  case 0x20: case 0xA0: return;   // end of interrupt (a handler runs to its end before the next one)
  case 0x21: if ((pic_mask ^ v) & 0x20) DOS_LOG("dos: IRQ 5 %s", v & 0x20 ? "masked" : "unmasked"); pic_mask = v; mask_pc = rt_last_pc; return; case 0xA1: pic2_mask = v; return;
  case 0x70: cmos_index = v & 0x7F; return; case 0x71: cmos_write(v); return;
  case 0x43: {
    int ch = v >> 6; if (ch == 3) return;
    if (!(v & 0x30)) return;   // a latch command: the next reads give the count
    pit_latch_mode[ch] = (v >> 4) & 3; pit_write_lo[ch] = 0; pit_read_hi[ch] = 0; return;
  }
  case 0x40: case 0x41: case 0x42: {
    int ch = port - 0x40; u32 mode = pit_latch_mode[ch] & 3, div = 0; int done = 0;
    if (mode == 1) { div = v; done = 1; } else if (mode == 2) { div = (u32)v << 8; done = 1; }
    else if (!pit_write_lo[ch]) { pit_lo[ch] = v; pit_write_lo[ch] = 1; } else { div = pit_lo[ch] | (u32)v << 8; pit_write_lo[ch] = 0; done = 1; }
    if (done) { if (!div) div = 65536; if (ch == 0) { pit_div = div; DOS_LOG("dos: the timer at %.1f Hz", 1193182.0 / div); } else if (ch == 2) pit_div2 = div; }
    return;
  }
  case 0x60: case 0x61: case 0x64: return;
  }
  if (port >= 0x3B0 && port <= 0x3DF) { dos_vga_out(port, v); return; }
  if (port == 0x228 || port == 0x229) { dos_opl_out(port + 0x160, v); return; }   // (the FM chip at 388h too)
  if (port >= 0x220 && port <= 0x22F) { dos_sb_out(port, v); return; }
  if (port >= 0x388 && port <= 0x38B) { dos_opl_out(port, v); return; }
  if (port <= 0x0F || (port >= 0x80 && port <= 0x8F) || (port >= 0xC0 && port <= 0xDF)) { dos_dma_out(port, v); return; }
  static u8 told[0x400]; if (port < 0x400 && !told[port]) { told[port] = 1; rt_log("dos: out to port 0x%x (0x%x)", port, v); }
  (void)c;
}
u32 rt_in(Cpu *c, u16 port, unsigned size) {
  if (size == 1) return in8(c, port);
  if (size == 2) return in8(c, port) | in8(c, port + 1) << 8;
  return in8(c, port) | in8(c, port + 1) << 8 | in8(c, port + 2) << 16 | in8(c, port + 3) << 24;
}
void rt_out(Cpu *c, u16 port, unsigned size, u32 v) {
  if (size == 1) { out8(c, port, (u8)v); return; }
  // a 16-bit write to an index register pair (3C4h, 3CEh, 3D4h): the index, then the data
  out8(c, port, (u8)v); out8(c, port + 1, (u8)(v >> 8));
  if (size == 4) { out8(c, port + 2, (u8)(v >> 16)); out8(c, port + 3, (u8)(v >> 24)); }
}

// ---- `int n` ----
static void to_real(Cpu *c, RealRegs *r) {
  memset(r, 0, sizeof *r);
  r->eax = (u32)R[RAX]; r->ebx = (u32)R[RBX]; r->ecx = (u32)R[RCX]; r->edx = (u32)R[RDX]; r->esi = (u32)R[RSI]; r->edi = (u32)R[RDI]; r->ebp = (u32)R[RBP];
  r->es = c->sel[0]; r->ds = c->sel[3];
}
static void from_real(Cpu *c, const RealRegs *r, Flags *f) {
  R[RAX] = r->eax; R[RBX] = r->ebx; R[RCX] = r->ecx; R[RDX] = r->edx; R[RSI] = r->esi; R[RDI] = r->edi; R[RBP] = r->ebp;
  f->cf = r->flags & 1; f->zf = (r->flags >> 6) & 1;
}
void rt_int(Cpu *c, u32 n, Flags *f) {
  dos_watch(c, "int", n);
  dos_budget -= 50;
  static int ints = -1; if (ints < 0) ints = getenv("SW_DOS_INTS") != 0;   // (debugging: each software interrupt)
  if (ints && n != 0x08 && n != 0x1C) rt_log("dos: int %02x ax %04x bx %04x cx %04x dx %04x ds %04x es %04x", n, (u16)R[RAX], (u16)R[RBX], (u16)R[RCX], (u16)R[RDX], (u16)rt_rseg(c, 3), (u16)rt_rseg(c, 0));
  if (ints && n == 0x21 && dos_real) {   // (and a path's name)
    u8 ah = (u8)(R[RAX] >> 8);
    if (ah == 0x3C || ah == 0x3D || ah == 0x41 || ah == 0x4E || ah == 0x39 || ah == 0x3B || ah == 0x43 || ah == 0x5B || ah == 0x56) rt_log("dos:   \"%.64s\"", (const char *)GP(((u32)rt_rseg(c, 3) << 4) + (u16)R[RDX]));
  }
  if (!dos_is_stub(dos_pm_vec[n].off) && n != 0x21 && n != 0x31) {   // the program's own handler
    c->eflags = (c->eflags & ~0x8D5u) | f->cf | (u32)f->zf << 6 | (u32)f->sf << 7 | (u32)f->of << 11;
    int was = in_irq; in_irq = 0; dos_call_vector(c, n); in_irq = was; return;
  }
  RealRegs r;
  switch (n) {
  case 0x21: dos_int21(c, f); return;
  case 0x31: dos_int31(c, f); return;
  case 0x10: to_real(c, &r); dos_int10(c, &r, 1); from_real(c, &r, f); return;
  case 0x16: to_real(c, &r); dos_int16(c, &r); from_real(c, &r, f); return;
  case 0x1A: to_real(c, &r); dos_int1a(c, &r); from_real(c, &r, f); return;
  case 0x33: to_real(c, &r); dos_int33(c, &r, 1); from_real(c, &r, f); return;
  case 0x2F: to_real(c, &r); dos_int2f(c, &r); from_real(c, &r, f); return;
  case 0x67: if (dos_real) { dos_int67(c); return; } break;   // expanded memory (ems.c)
  case 0x4B: f->cf = 1; return;   // virtual DMA services: none (memory is where it seems)
  case 0x03: return;
  case 0x08: case 0x1C: case 0x09: dos_call_vector(c, n); return;
  }
  rt_log("dos: int 0x%x (eax 0x%x) is not answered", n, (u32)R[RAX]);
  if (dos_strict()) rt_fatal("dos: int 0x%x not answered (SW_STRICT)", n);
  f->cf = 1;
}

// ---- code a program copies and runs where it copied it (rt/cpu.h dos_note_copy) ----
u32 dos_code_delta, dos_rt, dos_rt_cs;
// a real-mode callee's return that was a jump (a pushed address and `retf`, with the caller's return address still
// on the stack: the Miles library calling a driver's function): what it went to runs in its code segment, and its own
// return is the caller's
void dos_rt_jump(Cpu *c) {
  u32 t = dos_rt; u64 cs = c->sb[1];
  c->sb[1] = dos_rt_cs; rt_call(c, t); c->sb[1] = cs;
}
int rt_fn_index(u64 t);
#define COPIES 8192
static struct { u32 dst, src, bytes; } copies[COPIES];
static unsigned copies_noted;
void dos_note_copy(u32 dst, u32 src, u32 bytes) {
  if (dst == src || rt_fn_index(src) < 0) return;
  unsigned h = (dst * 2654435761u) >> 19 & (COPIES - 1);
  for (unsigned k = 0; k < 16; k++) { unsigned s = (h + k) & (COPIES - 1); if (!copies[s].bytes || copies[s].dst == dst) { h = s; break; } }
  if (!copies_noted++) rt_log("dos: code copied and run where it is copied: %u bytes of 0x%x to 0x%x (each copy is noted)", bytes, src, dst);
  copies[h].dst = dst; copies[h].src = src; copies[h].bytes = bytes;
}
int dos_call_copy(Cpu *c, u64 t) {
  unsigned h = ((u32)t * 2654435761u) >> 19 & (COPIES - 1);
  for (unsigned k = 0; k < 16; k++) {
    unsigned s = (h + k) & (COPIES - 1);
    if (!copies[s].bytes) return 0;
    if (copies[s].dst != (u32)t) continue;
    int i = rt_fn_index(copies[s].src); if (i < 0) return 0;
    // (the copy still holds the routine: its first bytes are the original's, which its patched fields come after)
    if (M32((u32)t) != M32(copies[s].src)) return 0;
    u32 saved = dos_code_delta; dos_code_delta = (u32)t - copies[s].src;
    fn_ptrs[i](c);
    dos_code_delta = saved;
    return 1;
  }
  return 0;
}
