// SPDX-License-Identifier: GPL-2.0-or-later
// glsl.c, plain C that needs nothing of the runtime (tests/dotnet-glsl.c runs it alone).
#pragma once
#include <stddef.h>
// GLSL 1.10 (one vertex and one fragment shader) as WGSL
enum { GLSL_UNIFORMS = 32, GLSL_VARYINGS = 16 };
typedef struct { char name[48]; int comps, integer, sampler, offset; } GlslUniform;   // offset: bytes from the block's program part; sampler: its number, or -1
typedef struct { GlslUniform u[GLSL_UNIFORMS]; int count, samplers, bytes; char *vs, *fs; char error[256]; } GlslProgram;
int glsl_check(const char *source, char *error, size_t cap);              // 1: it can be translated
int glsl_link(const char *vertex, const char *fragment, GlslProgram *p);  // 1: p's vs and fs are WGSL (the caller's to free)
