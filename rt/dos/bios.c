// SPDX-License-Identifier: GPL-2.0-or-later
// The BIOS's services a DOS game asks for (video, int 10h; the keyboard's buffer, int 16h; the clock, int 1Ah), the
// mouse driver's (int 33h: the page's mouse, relative motion under Pointer Lock, as a position in the driver's
// range) and the multiplex interrupt's (int 2Fh: no Windows, no XMS; a CD-ROM drive D: as MSCDEX says, since the
// game's folder is its CD's too; a real-mode game that asks whether the drive it runs from is one hears yes of C: too). `pm`: called by the program's own `int` (pointers are selector:offset), else
// through DPMI 0300h (real-mode segment:offset).
#include <time.h>
#include "dos.h"
#include "input.h"

#define LO16(r, v) ((r) = ((r) & ~0xFFFFu) | (u16)(v))
#define LO8(r, v) ((r) = ((r) & ~0xFFu) | (u8)(v))
#define AH(r) ((u8)((r)->eax >> 8))
#define AL(r) ((u8)(r)->eax)
static u32 ptr(Cpu *c, RealRegs *r, int pm, u16 seg, u32 off) { return pm ? (u32)(dos_sel_base(seg) + off) : ((u32)seg << 4) + (u16)off; }

void dos_int10(Cpu *c, RealRegs *r, int pm) {
  switch (AH(r)) {
  case 0x00: dos_vbe_off(); dos_vga_set_mode(AL(r)); LO8(r->eax, 0x20); return;
  case 0x0F: LO16(r->eax, (u16)(M16(BDA(0x4A)) << 8 | dos_vga_mode())); r->ebx &= 0xFF; return;
  case 0x01: case 0x02: case 0x05: case 0x06: case 0x07: case 0x0B: return;
  case 0x03: LO16(r->edx, 0); LO16(r->ecx, 0x0607); return;
  case 0x08: LO16(r->eax, 0x0720); return;
  case 0x09: case 0x0A: case 0x0E: { char ch = AL(r); if (ch == '\r') return; host_log(&ch, 1); return; }
  case 0x10:
    switch (AL(r)) {
    case 0x10: { u8 i = (u8)r->ebx; dos_pal[i][0] = (u8)(r->edx >> 8) & 63; dos_pal[i][1] = (u8)(r->ecx >> 8) & 63; dos_pal[i][2] = (u8)r->ecx & 63; return; }
    case 0x12: { u32 a = ptr(c, r, pm, r->es, pm ? r->edx : (u16)r->edx); for (u32 k = 0; k < (u16)r->ecx; k++) for (int j = 0; j < 3; j++) dos_pal[(u8)(r->ebx + k)][j] = M8(a + 3 * k + j) & 63; return; }
    case 0x15: { u8 i = (u8)r->ebx; LO16(r->edx, (u16)(dos_pal[i][0] << 8)); LO16(r->ecx, (u16)(dos_pal[i][1] << 8 | dos_pal[i][2])); return; }
    case 0x17: { u32 a = ptr(c, r, pm, r->es, pm ? r->edx : (u16)r->edx); for (u32 k = 0; k < (u16)r->ecx; k++) for (int j = 0; j < 3; j++) M8(a + 3 * k + j) = dos_pal[(u8)(r->ebx + k)][j]; return; }
    }
    return;
  case 0x11: if (AL(r) == 0x30) { LO16(r->ecx, 16); LO8(r->edx, 24); r->es = 0xC000; LO16(r->ebp, 0); } return;
  case 0x12: if ((u8)r->ebx == 0x10) { LO16(r->ebx, 0x0003); LO16(r->ecx, 0x0009); } return;   // EGA+: colour, 256 KiB
  case 0x1A: if (AL(r) == 0) { LO8(r->eax, 0x1A); LO16(r->ebx, 0x0008); } return;               // a VGA with a colour monitor
  case 0x4F: if (dos_real) LO16(r->eax, 0x014F); else dos_vbe(r, ptr(c, r, pm, r->es, r->edi)); return;   // the VESA BIOS extensions (vbe.c); none in real mode, whose memory ends below their frame buffer
  }
  DOS_LOG("dos: int 10h ax=0x%04x is not answered", r->eax & 0xFFFF);
}

void dos_int16(Cpu *c, RealRegs *r) {
  u8 ah = AH(r);
  switch (ah) {
  case 0x00: case 0x10: {
    int was = dos_if; dos_if = 1;   // (a BIOS turns interrupts on, or the key would never come)
    while (M16(BDA(0x1A)) == M16(BDA(0x1C))) dos_poll(c);   // waits for a key, taking interrupts
    dos_if = was;
  }
    /* fallthrough */
  case 0x01: case 0x11: {
    u16 head = M16(BDA(0x1A)), tail = M16(BDA(0x1C));
    if (head == tail) { r->flags |= 0x40; dos_budget = 0; return; }   // none: ZF (and the next jump back polls)
    r->flags &= ~0x40; LO16(r->eax, M16(0x400 + head));
    if (ah == 0x00 || ah == 0x10) M16(BDA(0x1A)) = head + 2 >= 0x3E ? 0x1E : head + 2;
    return;
  }
  case 0x02: case 0x12: LO8(r->eax, M8(BDA(0x17))); return;
  case 0x03: case 0x05: return;
  }
}

static u8 bcd(u32 v) { return (u8)((v / 10) << 4 | v % 10); }
void dos_int1a(Cpu *c, RealRegs *r) {
  (void)c;
  time_t t = (time_t)(rt_now_us() / 1000000); struct tm tm; gmtime_r(&t, &tm);
  switch (AH(r)) {
  case 0x00: { u32 ticks = M32(BDA(0x6C)); LO16(r->ecx, ticks >> 16); LO16(r->edx, ticks); LO8(r->eax, M8(BDA(0x70))); M8(BDA(0x70)) = 0; return; }
  case 0x02: LO16(r->ecx, (u16)(bcd((u32)tm.tm_hour) << 8 | bcd((u32)tm.tm_min))); LO16(r->edx, (u16)(bcd((u32)tm.tm_sec) << 8)); r->flags &= ~1; return;
  case 0x04: LO16(r->ecx, (u16)(bcd((u32)(tm.tm_year + 1900) / 100) << 8 | bcd((u32)(tm.tm_year % 100)))); LO16(r->edx, (u16)(bcd((u32)tm.tm_mon + 1) << 8 | bcd((u32)tm.tm_mday))); r->flags &= ~1; return;
  }
}

// ---- the mouse ----
static s32 mx = 320, my = 100, xmin = 0, xmax = 639, ymin = 0, ymax = 199, mick_x, mick_y, read_x, read_y, was_read; static s32 last_x, last_y; static int seen, mouse_shown;
static u32 press_count[3], release_count[3]; static u8 last_buttons;
void dos_mouse_poll(void) {
  s32 x, y, w; input_mouse_position(&x, &y, &w);
  if (!seen) { last_x = x; last_y = y; seen = 1; }
  s32 dx = x - last_x, dy = y - last_y; last_x = x; last_y = y;
  mick_x += dx; mick_y += dy;
  mx += dx; my += dy;
  if (mx < xmin) mx = xmin; if (mx > xmax) mx = xmax; if (my < ymin) my = ymin; if (my > ymax) my = ymax;
  const u8 *b = input_mouse_buttons(); u8 now = (b[0] ? 1 : 0) | (b[1] ? 2 : 0) | (b[2] ? 4 : 0);
  for (int i = 0; i < 3; i++) { u8 bit = (u8)(1 << i); if ((now & bit) && !(last_buttons & bit)) press_count[i]++; if (!(now & bit) && (last_buttons & bit)) release_count[i]++; }
  last_buttons = now;
}
void dos_int33(Cpu *c, RealRegs *r, int pm) {
  (void)c; (void)pm;
  { static u32 seen_fn; u32 fn = (u16)r->eax; if (fn < 32 && !(seen_fn & 1u << fn)) { seen_fn |= 1u << fn; DOS_LOG("dos: int 33h function 0x%x (first use)", fn); } }
  switch ((u16)r->eax) {
  case 0x00: case 0x21: LO16(r->eax, 0xFFFF); LO16(r->ebx, 2); mouse_shown = 0; return;
  case 0x01: mouse_shown = 1; return;
  case 0x02: mouse_shown = 0; return;
  case 0x03: LO16(r->ebx, last_buttons); LO16(r->ecx, mx); LO16(r->edx, my); read_x = mx; read_y = my; was_read = 1; return;
  // (Arena sets the place it has just read, its x halved and doubled, after drawing its pointer there: what the mouse
  // moved meanwhile stays, or it would hardly move)
  case 0x04: if (dos_real && was_read && ((s16)r->ecx | 1) == (read_x | 1) && (s16)r->edx == read_y) return;
    was_read = 0; mx = (s16)r->ecx; my = (s16)r->edx; DOS_LOG("dos: the mouse at %d,%d", mx, my); return;
  case 0x05: case 0x06: {
    u32 b = (u16)r->ebx; if (b > 2) b = 0;
    LO16(r->eax, last_buttons); LO16(r->ebx, (u16)r->eax == 5 ? press_count[b] : release_count[b]); LO16(r->ecx, mx); LO16(r->edx, my);
    if ((u16)r->eax == 5) press_count[b] = 0; else release_count[b] = 0;
    LO16(r->eax, last_buttons); return;
  }
  case 0x07: xmin = (s16)r->ecx; xmax = (s16)r->edx; if (xmin > xmax) { s32 t = xmin; xmin = xmax; xmax = t; } DOS_LOG("dos: the mouse's x in %d..%d", xmin, xmax); return;
  case 0x08: ymin = (s16)r->ecx; ymax = (s16)r->edx; if (ymin > ymax) { s32 t = ymin; ymin = ymax; ymax = t; } DOS_LOG("dos: the mouse's y in %d..%d", ymin, ymax); return;
  case 0x0B: LO16(r->ecx, mick_x); LO16(r->edx, mick_y); mick_x = mick_y = 0; return;
  case 0x0C: case 0x14: rt_log("dos: a mouse event handler is not called (int 33h 0x%x)", (u16)r->eax); return;
  case 0x0F: case 0x13: case 0x1A: case 0x1D: case 0x0A: case 0x10: return;
  case 0x1B: LO16(r->ebx, 50); LO16(r->ecx, 50); LO16(r->edx, 50); return;
  case 0x24: LO16(r->ebx, 0x0626); LO16(r->ecx, 0x0400); return;   // driver 6.26, a PS/2 mouse
  }
  DOS_LOG("dos: int 33h ax=0x%04x is not answered", r->eax & 0xFFFF);
}

void dos_int2f(Cpu *c, RealRegs *r) {
  (void)c;
  switch ((u16)r->eax) {
  case 0x1600: LO8(r->eax, 0); return;            // no Windows (enhanced mode)
  case 0x160A: r->flags |= 1; return;
  case 0x1680: LO8(r->eax, 0x80); return;         // idle: not supported
  case 0x1686: LO16(r->eax, 0); return;           // in protected mode
  case 0x1687: LO16(r->eax, 0x1687); return;      // (a DPMI host for real mode: not this one)
  case 0x4300: LO8(r->eax, 0); return;            // no XMS driver
  case 0x1500: LO16(r->ebx, 1); LO16(r->ecx, 3); return;   // MSCDEX: one CD-ROM drive, D:
  case 0x150B: LO16(r->eax, (u16)r->ecx == 3 || (dos_real && (u16)r->ecx == 2) ? 0x5AD8 : 0); LO16(r->ebx, 0xADAD); return;
  case 0x150C: LO16(r->ebx, 0x0215); return;
  case 0x150D: return;
  }
  DOS_LOG("dos: int 2Fh ax=0x%04x is not answered", r->eax & 0xFFFF);
}
