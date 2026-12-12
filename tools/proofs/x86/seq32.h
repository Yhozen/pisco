// SPDX-License-Identifier: GPL-2.0-or-later
// The memory of a run of seq32.py's functions, and one run as seq32.c and seq32w.c pass it through a pipe (seq32 runs
// | node wasm32.mjs | seq32 random ...). run32.h's window, twice as large: seq32.py's x87 tables above it.
//
//   WIN_AT ... +0x400     the stack: ESP starts at ESP_IN, where the return address is (PROBE, as run32.h's)
//   +0x400 ... +0x1000    the integer forms' data, as run32.h's: random bytes, a run of zeros (+0x800) and one of 0x5a
//                         (+0x900); the forms' registers point into +0x600 ... +0xe00
//   XD ... +0x100         the x87's tables, new for each run (Seq32 xd; seq32.py DATA): floats, doubles of 24 and of
//                         53 bits, integers of 32 and 16 bits, control words
//   XD+0x100 ... +0x200   scratch: what the function stores and loads again (seq32.py SCR)
//   XD+0x200              where the function's end leaves EAX (its AH and AL then hold the flags)
#pragma once
#include <stdint.h>
#define WIN_AT 0x100000u
#define WIN_SIZE 0x2000u
#define ESP_IN (WIN_AT + 0x300u)
#define PROBE WIN_AT
#define XD (WIN_AT + 0x1000u)
#define XD_SIZE 0x100u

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
static int win_same(const uint8_t *m, const uint8_t *from) {
  uint64_t d = 0, a, b;
  for (uint32_t i = 0; i < WIN_SIZE; i += 8) { __builtin_memcpy(&a, m + i, 8); __builtin_memcpy(&b, from + i, 8); d |= a ^ b; }
  return d == 0;
}
static uint64_t win_hash(const uint8_t *m) {
  uint64_t h = 0xcbf29ce484222325ull, w;
  for (uint32_t i = 0; i < WIN_SIZE; i += 8) { __builtin_memcpy(&w, m + i, 8); h = (h ^ w) * 0x100000001b3ull; h ^= h >> 29; }
  return h;
}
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
  uint32_t fn;        // in: the index in glue.h's tables
  uint32_t pad0;
  uint32_t r[8];      // in: EAX..EDI (ESP is ESP_IN); out: as the lifted C left them
  uint32_t stopped;   // out: 0, or 2 rt_trap, 3 another stop, 5 a trap of wasm's own (wasm32.mjs)
  uint32_t nd;        // out: the window's bytes that differ from the start
  uint64_t hash;      // out: win_hash of the window, when nd is not 0
  uint32_t diff[16];  // out: the first of them (win_diff)
  uint16_t fcw;       // the control word
  uint16_t fsw;       // the status word, TOP in bits 11 to 13
  uint8_t valid;      // in: a bit for each ST(i) that holds a value
  uint8_t pad[3];
  uint8_t st[8][10];  // ST(0) to ST(7), each in the 80-bit format
  uint8_t xd[XD_SIZE];   // in: the x87's tables for this run
} Seq32;
_Static_assert(sizeof(Seq32) == 464, "Seq32 has no padding (seq32w.c's w32_size tells wasm32.mjs)");

// The lifted C's x87 (rt/cpu.h's Cpu, included before) from a run's and back, through rt/cpu.h's f80_load and
// f80_store (run32.h's)
#define MXCSR_IN 0x1f80u
static void x87_to_cpu(Cpu *c, const Seq32 *io) {
  c->fcw = io->fcw; c->fsw = io->fsw & ~0x3800; c->ftop = (io->fsw >> 11) & 7; c->mxcsr = MXCSR_IN;
  for (int i = 0; i < 8; i++) ST(i) = f80_load(c, (u64)(uptr)io->st[i]);
}
static void x87_from_cpu(Cpu *c, Seq32 *io) {
  io->fcw = c->fcw; io->fsw = fstsw(c);
  for (int i = 0; i < 8; i++) f80_store(c, (u64)(uptr)io->st[i], ST(i));
}
