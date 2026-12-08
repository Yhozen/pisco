// SPDX-License-Identifier: GPL-2.0-or-later
// The Atari 2600 runtime (rt/atari-2600/) and the code the lifter makes of a cartridge (crates/lifter/src/atari2600.rs)
// share this header: the 6507's registers, its cycle count, the bus, and the 6502's arithmetic. Lifted code includes
// only this; the runtime's files include rt.h too.
//
// The machine's 8 KB of addresses (13 lines): A12 set is the cartridge, seen through four 1 KB windows (a26.map says
// which 1 KB unit of the cartridge each shows); A12 clear and A7 clear is the TIA (video, sound, the fire buttons);
// A7 set and A9 clear is the RIOT's 128 bytes of RAM (also at 0x180, where the stack is); A7 and A9 set are the
// RIOT's ports and timer.
#pragma once
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32; typedef unsigned long long u64;

typedef struct {
  u8 a, x, y, s;
  u8 n, v, d, i, z, c;   // the status flags, one byte each (0 or 1)
  u16 pc;                // where a transfer the lifted code cannot follow goes on (the dispatcher reads it)
  u16 hi;                // the program counter's top three bits (A13-A15, which no pin has): what a JSR pushes keeps them
  u64 cyc;               // CPU cycles since power-on (1.19 MHz); the TIA's colour clock runs three times as fast
  u8 map[4];             // the cartridge's 1 KB unit each window shows
} A26Cpu;
extern A26Cpu a26;
extern u8 a26_ram[128];

// the cartridge's bank-switching schemes (the lifter writes a26_scheme)
enum { A26_2K, A26_4K, A26_F8, A26_E0 };
extern void (*const a26_fn[][4])(void);   // the lifted functions, by unit and window (0: none)
extern const unsigned a26_units, a26_scheme;

u8 a26_cart_peek(u16 a);         // a byte of the cartridge as its window shows it now, switching nothing (cart.c)
#define PEEK(a) a26_cart_peek(a)
u8 a26_read(u16 a);                 // the bus, for anything but RAM (start.c)
void a26_write(u16 a, u8 v);
__attribute__((noreturn)) void a26_trap(const char *why);   // at a26.pc: what the lifted code cannot do

static inline u8 RD(u16 a) { return (a & 0x1280) == 0x80 ? a26_ram[a & 0x7F] : a26_read(a); }
static inline void WR(u16 a, u8 v) { if ((a & 0x1280) == 0x80) a26_ram[a & 0x7F] = v; else a26_write(a, v); }
static inline void PUSH(u8 v) { WR((u16)(0x100 | a26.s), v); a26.s--; }
static inline u8 PULL(void) { a26.s++; return RD((u16)(0x100 | a26.s)); }

static inline void NZ(u8 v) { a26.n = v >> 7; a26.z = v == 0; }
static inline u8 P_GET(int brk) { return (u8)(a26.n << 7 | a26.v << 6 | 0x20 | (brk ? 0x10 : 0) | a26.d << 3 | a26.i << 2 | a26.z << 1 | a26.c); }
static inline void P_SET(u8 p) { a26.n = p >> 7; a26.v = (p >> 6) & 1; a26.d = (p >> 3) & 1; a26.i = (p >> 2) & 1; a26.z = (p >> 1) & 1; a26.c = p & 1; }
static inline void CMP(u8 r, u8 v) { a26.c = r >= v; NZ((u8)(r - v)); }
static inline u8 ASL(u8 v) { a26.c = v >> 7; v = (u8)(v << 1); NZ(v); return v; }
static inline u8 LSR(u8 v) { a26.c = v & 1; v >>= 1; NZ(v); return v; }
static inline u8 ROL(u8 v) { u8 c = a26.c; a26.c = v >> 7; v = (u8)(v << 1 | c); NZ(v); return v; }
static inline u8 ROR(u8 v) { u8 c = a26.c; a26.c = v & 1; v = (u8)(v >> 1 | c << 7); NZ(v); return v; }
// ADC and SBC as the NMOS 6502 does them, decimal mode included (Z from the binary sum; N and V from the sum before
// the high digit is adjusted)
static inline void ADC(u8 v) {
  unsigned a = a26.a, c = a26.c, bin = a + v + c;
  if (!a26.d) { a26.v = ((~(a ^ v) & (a ^ bin)) >> 7) & 1; a26.c = bin > 0xFF; a26.a = (u8)bin; NZ(a26.a); return; }
  unsigned lo = (a & 0xF) + (v & 0xF) + c, hi = (a >> 4) + (v >> 4);
  if (lo > 9) { lo += 6; hi++; }
  a26.z = (u8)bin == 0; a26.n = (hi >> 3) & 1; a26.v = ((~(a ^ v) & (a ^ (hi << 4))) >> 7) & 1;
  if (hi > 9) hi += 6;
  a26.c = hi > 15; a26.a = (u8)(hi << 4 | (lo & 0xF));
}
static inline void SBC(u8 v) {
  unsigned a = a26.a, b = 1 - a26.c; int bin = (int)a - v - (int)b;
  a26.c = bin >= 0; a26.v = (((a ^ v) & (a ^ (unsigned)bin)) >> 7) & 1; NZ((u8)bin);
  if (!a26.d) { a26.a = (u8)bin; return; }
  int lo = (int)(a & 0xF) - (v & 0xF) - (int)b, hi = (int)(a >> 4) - (v >> 4);
  if (lo < 0) { lo -= 6; hi--; }
  if (hi < 0) hi -= 6;
  a26.a = (u8)(hi << 4 | (lo & 0xF));
}
static inline void ARR(u8 v) {   // AND, then ROR, with C and V from bits 6 and 5 (binary mode)
  a26.a = (u8)((a26.a & v) >> 1 | a26.c << 7); NZ(a26.a);
  a26.c = (a26.a >> 6) & 1; a26.v = ((a26.a >> 6) ^ (a26.a >> 5)) & 1;
}

// ---- the runtime's parts (not used by lifted code) ----
void a26_cart_load(void);
u8 a26_cart_read(u16 a);
void a26_cart_write(u16 a, u8 v);
u8 a26_riot_read(u16 a);
void a26_riot_write(u16 a, u8 v);
void a26_riot_input(u8 swcha, u8 swchb);
u8 a26_tia_read(u16 a);
void a26_tia_write(u16 a, u8 v);
void a26_tia_input(int fire);
void a26_audio_start(void);
void a26_audio_write(u8 reg, u8 v);
extern const u32 a26_palette[128];
