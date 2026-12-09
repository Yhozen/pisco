// SPDX-License-Identifier: GPL-2.0-or-later
// The memory of a 32-bit form's run, and one run as native32.c and wasm32.c pass it through a pipe (native32 runs |
// node wasm.mjs | native32 random ...).
//
// The window: WIN_SIZE bytes at WIN_AT, the same address everywhere. On the CPU and in the lifted C built for this
// machine a guest address is a host pointer: native32.c maps the window there (below 4 GiB, so that 32-bit code
// reaches it). As wasm a guest address is an offset in the linear memory (rt/cpu.h GM, rt_gm_base 0): wasm32.c is
// linked with its data and stack above the window (--no-stack-first, --global-base), so the window's bytes are
// memory nothing else uses.
//
//   WIN_AT ... +0x400     the stack: ESP starts at ESP_IN, where the return address is; below it the CPU's run32
//                         left the test function's address (so the others have it there too)
//   +0x400 ... +0x1000    the data: random bytes, with a run of zeros (+0x800) and one of 0x5a (+0x900) for the
//                         string compares and scans; the registers a form names point into +0x600 ... +0xe00
// SLOT, the data's first 16 bytes, hold an x87 form's memory operand: native32.c writes new ones before each of its runs
// (Run32 slot), the bytes win_fill left there before any other form's.
// PROBE, the window's first 4 bytes, are 0: the return address the lifted C of a DOS program finds at ESP_IN (its
// `ret` reads the byte there to see whether an `int n; ret` is there; the CPU's is run32's own).
#pragma once
#include <stdint.h>
#define WIN_AT 0x100000u
#define WIN_SIZE 0x1000u
#define ESP_IN (WIN_AT + 0x300u)
#define PROBE WIN_AT
#define DATA_LO (WIN_AT + 0x600u)
#define DATA_SPAN 0x800u
#define SLOT (WIN_AT + 0x400u)
#define SLOT_SIZE 16u

static void win_fill(uint8_t *m) {
  uint64_t s = 7;
  for (uint32_t i = 0; i < WIN_SIZE; i++) { s = s * 6364136223846793005ull + 1442695040888963407ull; m[i] = (uint8_t)(s >> 56); }
  for (uint32_t i = 0x800; i < 0x900; i++) m[i] = 0;
  for (uint32_t i = 0x900; i < 0xa00; i++) m[i] = 0x5a;
  for (uint32_t i = 0; i < 4; i++) m[PROBE - WIN_AT + i] = 0;
  for (uint32_t i = 0; i < 4; i++) m[ESP_IN - WIN_AT + i] = (uint8_t)(PROBE >> (8 * i));
}
// the address of the test function, below ESP_IN, as run32 leaves it
static void win_at(uint8_t *m, uint32_t at) { for (uint32_t i = 0; i < 4; i++) m[ESP_IN - 4 - WIN_AT + i] = (uint8_t)(at >> (8 * i)); }
// the window as it was: 1 when no byte differs (the common case, so 8 bytes at a time)
static int win_same(const uint8_t *m, const uint8_t *from) {
  uint64_t d = 0, a, b;
  for (uint32_t i = 0; i < WIN_SIZE; i += 8) { __builtin_memcpy(&a, m + i, 8); __builtin_memcpy(&b, from + i, 8); d |= a ^ b; }
  return d == 0;
}
// what a run left in the window, in short: how many bytes differ from the start, and (when some do) a hash of all
static uint64_t win_hash(const uint8_t *m) {
  uint64_t h = 0xcbf29ce484222325ull, w;
  for (uint32_t i = 0; i < WIN_SIZE; i += 8) { __builtin_memcpy(&w, m + i, 8); h = (h ^ w) * 0x100000001b3ull; h ^= h >> 29; }
  return h;
}
// the bytes that differ, as (offset << 8 | byte), the first `cap` of them; returns how many
static uint32_t win_diff(const uint8_t *m, const uint8_t *from, uint32_t *diff, uint32_t cap) {
  uint32_t n = 0;
  for (uint32_t i = 0; i < WIN_SIZE; i += 8) {
    uint64_t a, b; __builtin_memcpy(&a, m + i, 8); __builtin_memcpy(&b, from + i, 8);
    if (a == b) continue;
    for (uint32_t j = i; j < i + 8; j++) if (m[j] != from[j]) { if (n < cap) diff[n] = j << 8 | m[j]; n++; }
  }
  return n;
}

typedef struct {
  uint32_t form;      // in: the index in glue.h's tables
  uint32_t resume;    // in: a DOS program's divide error resumes after the instruction (native32.c dos_resume)
  uint32_t r[8];      // in: EAX..EDI (ESP is ESP_IN); out: as the lifted C left them
  uint32_t stopped;   // out: 0, or 2 rt_trap (#DE), 3 another stop, 5 a trap of wasm's own (wasm32.mjs)
  uint32_t nd;        // out: the window's bytes that differ from the start
  uint64_t hash;      // out: win_hash of the window, when nd is not 0
  uint32_t diff[16];  // out: the first of them (win_diff)
  // the x87 (gen32.py's x87 forms; the others run with what it is): in, and out as the run left it
  uint16_t fcw;       // the control word
  uint16_t fsw;       // the status word, TOP in bits 11 to 13 (as fnstsw has it)
  uint8_t valid;      // in: a bit for each ST(i) that holds a value (the others are empty); out: not used
  uint8_t pad[3];
  uint8_t st[8][10];  // ST(0) to ST(7), each in the 80-bit format (fxsave's order)
  uint8_t slot[16];   // in: the bytes at SLOT for this run
} Run32;
_Static_assert(sizeof(Run32) == 224, "Run32 has no padding (wasm32.mjs reads 224 bytes a record)");

#ifdef X87_CPU
// The lifted C's x87 (rt/cpu.h's Cpu, included before) from a run's and back: its registers are doubles here, and
// they go in and out through rt/cpu.h's own f80_load and f80_store, which fld m80 and fstp m80 run. MXCSR as the
// CPU's run has it (call32.s: native32.c's fxrstor image)
#define MXCSR_IN 0x1f80u
static void x87_to_cpu(Cpu *c, const Run32 *io) {
  c->fcw = io->fcw; c->fsw = io->fsw & ~0x3800; c->ftop = (io->fsw >> 11) & 7; c->mxcsr = MXCSR_IN;
  for (int i = 0; i < 8; i++) ST(i) = f80_load(c, (u64)(uptr)io->st[i]);
}
static void x87_from_cpu(Cpu *c, Run32 *io) {
  io->fcw = c->fcw; io->fsw = fstsw(c);
  for (int i = 0; i < 8; i++) f80_store(c, (u64)(uptr)io->st[i], ST(i));
}
#endif
