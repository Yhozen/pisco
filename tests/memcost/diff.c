// SPDX-License-Identifier: GPL-2.0-or-later
// diff.c: how fast a wasm module finds what changed in a buffer by comparing it with a copy, which is what
// rt/windows-x86/d3d9_gpu.c does for large vertex buffers (docs/research/memory-costs.md). diff.mjs times it.
#include <wasm_simd128.h>
typedef unsigned char u8; typedef unsigned long long u64; typedef unsigned u32;
#define N (64u << 20)
static u8 a[N], b[N];
u8 *buf_a(void) { return a; }  u8 *buf_b(void) { return b; }  u32 buf_n(void) { return N; }
// the first and last differing byte of [0, n), 64 bytes at a time: returns hi - lo (0: equal)
u32 diff(u32 n) {
  u32 lo = n, hi = 0;
  for (u32 i = 0; i < n; i += 64) {
    v128_t d = wasm_v128_or(wasm_v128_or(wasm_v128_xor(wasm_v128_load(a + i), wasm_v128_load(b + i)), wasm_v128_xor(wasm_v128_load(a + i + 16), wasm_v128_load(b + i + 16))),
                            wasm_v128_or(wasm_v128_xor(wasm_v128_load(a + i + 32), wasm_v128_load(b + i + 32)), wasm_v128_xor(wasm_v128_load(a + i + 48), wasm_v128_load(b + i + 48))));
    if (wasm_v128_any_true(d)) { if (i < lo) lo = i; hi = i + 64; }
  }
  return hi > lo ? hi - lo : 0;
}
void copy(u32 n) { __builtin_memcpy(b, a, n); }
// FNV-1a over 8-byte words, a content hash in place of a copy
u64 hash(u32 n) { u64 h = 0xcbf29ce484222325ull; for (u32 i = 0; i < n; i += 8) { h ^= *(u64 *)(a + i); h *= 0x100000001b3ull; } return h; }
