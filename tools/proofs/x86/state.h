// SPDX-License-Identifier: GPL-2.0-or-later
// The random values native.c and seq.c start their runs from: a register's 64 bits, a float's, a vector register's 16
// bytes. One xorshift sequence, its start seed0 changed by a seed from the command line and set again (reseed) for
// each form or function, so that one run of one of them can be made again alone.
#pragma once
#include <stdint.h>
#include <string.h>
static uint64_t seed0 = 0x9e3779b97f4a7c15ull, seed;
static uint64_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed; }
static void reseed(unsigned k) { seed = seed0 ^ (0xd1b54a32d192ed03ull * (k + 1)); if (!seed) seed = 1; for (int i = 0; i < 4; i++) rnd(); }
// a register's value: any 64 bits, or one of the values arithmetic turns on
static uint64_t value(void) {
  static const uint64_t edge[] = {0, 1, 2, 0x7f, 0x80, 0xff, 0x100, 0x7fff, 0x8000, 0xffff, 0x10000, 0x7fffffff, 0x80000000, 0xffffffff,
    0x100000000ull, 0x7fffffffffffffffull, 0x8000000000000000ull, 0xffffffffffffffffull, 0xfffffffffffffffeull, 0xffffffff80000000ull};
  uint64_t k = rnd() % 10;
  if (k < 3) return edge[rnd() % (sizeof edge / sizeof *edge)];
  if (k < 5) return rnd() & 0xff;                       // small: shift counts, divisors
  if (k < 6) return (uint64_t)(int64_t)(int8_t)rnd();   // a byte sign-extended
  if (k < 7) return rnd() & 0xffffffff;
  return rnd();
}
// a float's bits: the values IEEE arithmetic turns on (zeros, infinities, quiet and signalling NaNs with payloads,
// denormals, the largest and smallest normals, the integer limits a conversion meets, halves for rounding), small
// numbers, numbers near 1, or any
static const uint32_t f32_edge[] = {0, 0x80000000, 0x3f800000, 0xbf800000, 0x3f000000, 0x3fc00000, 0x40200000, 0xc0200000, 0x3f400000,
  0x7f800000, 0xff800000, 0x7fc00000, 0xffc00000, 0x7fc12345, 0xffe00001, 0x7f800001, 0x7fa00000, 0xff812345, 0x7fbfffff,
  0x00000001, 0x007fffff, 0x80000010, 0x00400000, 0x00800000, 0x80800000, 0x7f7fffff, 0xff7fffff, 0x7e800000, 0x7effffff, 0x00800001,
  0x4effffff, 0x4f000000, 0xcf000000, 0xcf000001, 0x5effffff, 0x5f000000, 0xdf000000, 0xdf000001, 0x4b400001, 0x4b000000, 0xcb7fffff,
  0x477fff00, 0x47000000, 0xc7000080, 0x437f0000, 0x43000000};
static const uint64_t f64_edge[] = {0, 0x8000000000000000ull, 0x3ff0000000000000ull, 0xbff0000000000000ull, 0x3fe0000000000000ull,
  0x3ff8000000000000ull, 0x4004000000000000ull, 0xc004000000000000ull, 0x7ff0000000000000ull, 0xfff0000000000000ull,
  0x7ff8000000000000ull, 0xfff8000000000000ull, 0x7ff8000000012345ull, 0x7ff0000000000001ull, 0x7ff4000000000000ull, 0xfff0000123456789ull,
  0x0000000000000001ull, 0x000fffffffffffffull, 0x8000000000000010ull, 0x0010000000000000ull, 0x7fefffffffffffffull, 0xffefffffffffffffull,
  0x41dfffffffc00000ull, 0x41e0000000000000ull, 0xc1e0000000000000ull, 0xc1e0000000200000ull, 0x41dfffffffffffffull, 0xc1e00000001fffffull,
  0x43dfffffffffffffull, 0x43e0000000000000ull, 0xc3e0000000000000ull, 0xc3e0000000000001ull, 0x47efffffe0000000ull, 0x47efffffffffffffull,
  0x36a0000000000000ull, 0x3690000000000001ull, 0x380fffffffffffffull, 0x4330000000000001ull};
static uint32_t f32_value(void) {
  uint64_t k = rnd() % 10;
  if (k < 4) return f32_edge[rnd() % (sizeof f32_edge / sizeof *f32_edge)];
  if (k < 6) { float v = (float)((int)(rnd() % 81) - 40) / (rnd() % 2 ? 1.0f : 4.0f); uint32_t b; memcpy(&b, &v, 4); return b; }
  if (k < 9) return (uint32_t)(rnd() & 0x807fffff) | (uint32_t)(127 - 40 + rnd() % 80) << 23;
  return (uint32_t)rnd();
}
static uint64_t f64_value(void) {
  uint64_t k = rnd() % 10;
  if (k < 4) return f64_edge[rnd() % (sizeof f64_edge / sizeof *f64_edge)];
  if (k < 6) { double v = (double)((int)(rnd() % 81) - 40) / (rnd() % 2 ? 1.0 : 4.0); uint64_t b; memcpy(&b, &v, 8); return b; }
  if (k < 9) return (rnd() & 0x800fffffffffffffull) | (1023 - 80 + rnd() % 160) << 52;
  return rnd();
}
// a vector register's 16 bytes: random; floats or doubles as above; integer lanes of one width at their edges; small
// numbers (shift counts, shuffle indices, a byte's high bit set now and then); or a few values, so that lanes are equal
static void vector(uint8_t v[16]) {
  static const uint64_t ints[] = {0, 1, 0x7f, 0x80, 0xff, 0x7fff, 0x8000, 0xffff, 0x7fffffff, 0x80000000, 0xffffffff, 0x7fffffffffffffffull,
    0x8000000000000000ull, 0xffffffffffffffffull, 0xff80, 0x8080, 0x00ff00ff, 0x0101};
  static const uint32_t few[] = {0, 0x80000000, 0x3f800000, 0xbf800000, 0x7fc00000, 0x7f800000, 0xff800000, 0x00000001, 0x7f800001};
  unsigned k = (unsigned)(rnd() % 7), w = 1u << (rnd() % 4);
  for (unsigned i = 0; i < 16;) {
    uint64_t x; unsigned n;
    switch (k) {
    case 0: x = rnd(); n = 8; break;
    case 1: x = f32_value(); n = 4; break;
    case 2: x = f64_value(); n = 8; break;
    case 3: x = rnd() % 3 ? ints[rnd() % (sizeof ints / sizeof *ints)] : rnd(); n = w; break;
    case 4: x = rnd() % 5 ? rnd() % 70 : (rnd() & 0xff) | 0x80; n = w; break;
    case 5: x = few[rnd() % (sizeof few / sizeof *few)]; n = 4; break;
    default: x = (uint64_t)f32_value() << 32 | f32_value(); n = 8; break;
    }
    memcpy(v + i, &x, n); i += n;
  }
}
