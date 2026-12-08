// SPDX-License-Identifier: GPL-2.0-or-later
// The Atari 800XL runtime (rt/atari-800xl/) and the code the lifter makes of a cartridge (crates/lifter/src/atari2600.rs,
// --platform atari-800xl) share this header: the 6502's registers, its cycle count, the bus, the 6502's arithmetic
// (as the 2600's header has them, under the 800XL's names), and the cycle of the next event, before which lifted code
// returns to the dispatcher (a line of the picture ends, an interrupt is due).
//
// The machine's 64 KB: RAM, but for the cartridge's 16 KB at 0x8000-0xBFFF (read only) and the chips at 0xD000-0xD7FF
// (GTIA 0xD0xx, POKEY 0xD2xx, PIA 0xD3xx, ANTIC 0xD4xx). There is no OS ROM: what the OS does for a cartridge (its
// reset, its interrupt handlers and the vertical blank's work) the runtime does (os.c), at the OS's entry points.
#pragma once
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32; typedef unsigned long long u64;

typedef struct {
  u8 a, x, y, s;
  u8 n, v, d, i, z, c;   // the status flags, one byte each (0 or 1)
  u16 pc;                // where a transfer the lifted code cannot follow goes on (the dispatcher reads it)
  u16 hi;                // (the 2600's; unused here)
  u64 cyc;               // CPU cycles since power-on (1.79 MHz); 114 a line of the picture
  u8 map[4];             // (the 2600's; unused here)
} A8Cpu;
extern A8Cpu a8;
extern u8 a8_ram[65536];
extern u64 a8_event;                      // the cycle of the next event: lifted code stops before an instruction then

extern void (*const a8_fn[][4])(void);    // the lifted functions, by 1 KB unit of the cartridge
extern const unsigned a8_units, a8_scheme;

u8 a8_read(u16 a);                        // the bus, for anything but RAM below 0x8000 (start.c)
void a8_write(u16 a, u8 v);
__attribute__((noreturn)) void a8_trap(const char *why);
#define PEEK(a) a8_read(a)

static inline u8 RD(u16 a) { return a < 0x8000 ? a8_ram[a] : a8_read(a); }
static inline void WR(u16 a, u8 v) { if (a < 0x8000) a8_ram[a] = v; else a8_write(a, v); }
static inline void PUSH(u8 v) { a8_ram[0x100 | a8.s] = v; a8.s--; }
static inline u8 PULL(void) { a8.s++; return a8_ram[0x100 | a8.s]; }

static inline void NZ(u8 v) { a8.n = v >> 7; a8.z = v == 0; }
static inline u8 P_GET(int brk) { return (u8)(a8.n << 7 | a8.v << 6 | 0x20 | (brk ? 0x10 : 0) | a8.d << 3 | a8.i << 2 | a8.z << 1 | a8.c); }
static inline void P_SET(u8 p) { a8.n = p >> 7; a8.v = (p >> 6) & 1; a8.d = (p >> 3) & 1; a8.i = (p >> 2) & 1; a8.z = (p >> 1) & 1; a8.c = p & 1; }
static inline void CMP(u8 r, u8 v) { a8.c = r >= v; NZ((u8)(r - v)); }
static inline u8 ASL(u8 v) { a8.c = v >> 7; v = (u8)(v << 1); NZ(v); return v; }
static inline u8 LSR(u8 v) { a8.c = v & 1; v >>= 1; NZ(v); return v; }
static inline u8 ROL(u8 v) { u8 c = a8.c; a8.c = v >> 7; v = (u8)(v << 1 | c); NZ(v); return v; }
static inline u8 ROR(u8 v) { u8 c = a8.c; a8.c = v & 1; v = (u8)(v >> 1 | c << 7); NZ(v); return v; }
static inline void ADC(u8 v) {
  unsigned a = a8.a, c = a8.c, bin = a + v + c;
  if (!a8.d) { a8.v = ((~(a ^ v) & (a ^ bin)) >> 7) & 1; a8.c = bin > 0xFF; a8.a = (u8)bin; NZ(a8.a); return; }
  unsigned lo = (a & 0xF) + (v & 0xF) + c, hi = (a >> 4) + (v >> 4);
  if (lo > 9) { lo += 6; hi++; }
  a8.z = (u8)bin == 0; a8.n = (hi >> 3) & 1; a8.v = ((~(a ^ v) & (a ^ (hi << 4))) >> 7) & 1;
  if (hi > 9) hi += 6;
  a8.c = hi > 15; a8.a = (u8)(hi << 4 | (lo & 0xF));
}
static inline void SBC(u8 v) {
  unsigned a = a8.a, b = 1 - a8.c; int bin = (int)a - v - (int)b;
  a8.c = bin >= 0; a8.v = (((a ^ v) & (a ^ (unsigned)bin)) >> 7) & 1; NZ((u8)bin);
  if (!a8.d) { a8.a = (u8)bin; return; }
  int lo = (int)(a & 0xF) - (v & 0xF) - (int)b, hi = (int)(a >> 4) - (v >> 4);
  if (lo < 0) { lo -= 6; hi--; }
  if (hi < 0) hi -= 6;
  a8.a = (u8)(hi << 4 | (lo & 0xF));
}
static inline void ARR(u8 v) {
  a8.a = (u8)((a8.a & v) >> 1 | a8.c << 7); NZ(a8.a);
  a8.c = (a8.a >> 6) & 1; a8.v = ((a8.a >> 6) ^ (a8.a >> 5)) & 1;
}

// ---- the runtime's parts (not used by lifted code) ----
extern u8 a8_cart_bytes[16384];
void a8_antic_reset(void);
void a8_antic_sync(void);                 // the lines up to the current cycle: drawn, their interrupts raised
u8 a8_antic_read(u16 a);
void a8_antic_write(u16 a, u8 v);
u8 a8_gtia_read(u16 a);
void a8_gtia_write(u16 a, u8 v);
void a8_gtia_line(u32 line, u8 *out);     // a line's pixels (palette entries, 384 hi-res pixels): the playfield ANTIC gave, with the players and missiles
extern u8 a8_pf[384];                     // ANTIC's playfield for the line being drawn: 0 background, 1-4 PF0-PF3 (per hi-res pixel); 0x80|lum for mode 2/F's
u8 a8_pokey_read(u16 a);
void a8_pokey_write(u16 a, u8 v);
void a8_pokey_start(void);
u8 a8_pia_read(u16 a);
void a8_pia_write(u16 a, u8 v);
void a8_input(u8 stick, int trigger, u8 consol);
extern int a8_nmi;                        // an NMI to take before the next instruction (os.c takes it)
void a8_os_reset(void);
int a8_os_call(void);                     // a26.pc at one of the OS's entry points: done here (1), or not one (0)
void a8_os_nmi(void);
void a8_frame(void);                      // the vertical blank: the frame to the page, the keys read
