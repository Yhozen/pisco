// SPDX-License-Identifier: GPL-2.0-or-later
// tests/a64fma/probe.c, built for wasm with relaxed SIMD: one relaxed multiply-add (probe.mjs)
typedef float v4f __attribute__((vector_size(16)));
float probe(float x, float y, float a) { v4f X = {x}, Y = {y}, A = {a}; return __builtin_wasm_relaxed_madd_f32x4(X, Y, A)[0]; }
