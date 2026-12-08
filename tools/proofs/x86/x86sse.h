// SPDX-License-Identifier: GPL-2.0-or-later
// What Intel's manual says the SSE and AVX instructions do (SDM volume 2: each instruction's "Operation"; volume 1,
// 4.8 and 4.9 for the formats, NaNs and the masked responses to exceptions; 10.2.3 for MXCSR), on the vector
// registers of X86 (x86spec.h): YMM0-15 as 32 bytes each, the XMM register in bytes 0-15. Written from the manual,
// not from rt/cpu.h or rt/avx.h, and tested the same way: native.c runs each form's bytes on the CPU against it.
//
// The manual's two rules for the upper bits: a legacy SSE instruction leaves bits 128 and up of its destination
// ("DEST[MAXVL-1:128] (Unmodified)"); a VEX.128 one clears them (x_vex128).
#pragma once
#include <string.h>

// lane k of `bits` (8, 16, 32, 64) of a register, and its write
static uint64_t x_lane(const X86 *s, unsigned reg, unsigned bits, unsigned k) { uint64_t v = 0; memcpy(&v, &s->x[reg][k * bits / 8], bits / 8); return v; }
static void x_lane_set(X86 *s, unsigned reg, unsigned bits, unsigned k, uint64_t v) { memcpy(&s->x[reg][k * bits / 8], &v, bits / 8); }
// a VEX.128 instruction's destination: DEST[MAXVL-1:128] := 0
static void x_vex128(X86 *s, unsigned d) { memset(&s->x[d][16], 0, 16); }

// ---- moves ----
// MOVAPS, MOVUPS, MOVAPD, MOVUPD, MOVDQA, MOVDQU between registers: DEST[127:0] := SRC[127:0] (bytes: 16; 32 for the
// VEX.256 forms)
static void x_mov(X86 *s, unsigned d, unsigned src, unsigned bytes) { uint8_t t[32]; memcpy(t, s->x[src], bytes); memcpy(s->x[d], t, bytes); }
// MOVD xmm, r32 and MOVQ xmm, r64: DEST[bits-1:0] := SRC; DEST[127:bits] := 0
static void x_movd_to(X86 *s, unsigned d, uint64_t v, unsigned bits) { memset(s->x[d], 0, 16); x_lane_set(s, d, bits, 0, v); }
// MOVQ xmm1, xmm2: DEST[63:0] := SRC[63:0]; DEST[127:64] := 0
static void x_movq(X86 *s, unsigned d, unsigned src) { uint64_t v = x_lane(s, src, 64, 0); x_movd_to(s, d, v, 64); }
// MOVSS, MOVSD between registers: the low 32 (64) bits, the others of DEST kept
static void x_movs(X86 *s, unsigned d, unsigned src, unsigned bits) { x_lane_set(s, d, bits, 0, x_lane(s, src, bits, 0)); }
// MOVHLPS: DEST[63:0] := SRC[127:64]. MOVLHPS: DEST[127:64] := SRC[63:0]
static void x_movhlps(X86 *s, unsigned d, unsigned src) { x_lane_set(s, d, 64, 0, x_lane(s, src, 64, 1)); }
static void x_movlhps(X86 *s, unsigned d, unsigned src) { x_lane_set(s, d, 64, 1, x_lane(s, src, 64, 0)); }

// ---- bitwise: PAND, PANDN, POR, PXOR and the PS/PD forms (ANDPS ...): DEST := DEST op SRC on 128 bits ----
enum { X_AND, X_ANDN, X_OR, X_XOR };
static void x_logic128(X86 *s, int op, unsigned d, unsigned a, unsigned b, unsigned bytes) {
  for (unsigned i = 0; i < bytes; i++) {
    uint8_t x = s->x[a][i], y = s->x[b][i];
    s->x[d][i] = op == X_AND ? x & y : op == X_ANDN ? (uint8_t)~x & y : op == X_OR ? x | y : x ^ y;
  }
}
