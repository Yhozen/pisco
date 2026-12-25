// SPDX-License-Identifier: GPL-2.0-or-later
// What the parts of the .NET runtime (rt/dotnet/, docs/dotnet.md) share.
#pragma once
#include "rt.h"

// A function managed code calls by P/Invoke: NATIVE(library, result, name, (arguments)) { ... } is a plain C function.
// tools/gen-dotnet-natives.mjs reads these lines (one line each) and writes natives.gen.h: the table a DllImport is
// looked up in, and for each shape of arguments the thunk by which Mono's interpreter calls a C function. In an
// argument list: float, double, s64 and u64 are what they are, everything else (pointers too) is a 32-bit integer.
#define NATIVE(library, result, name, arguments) result name arguments

// start.c: a .NET path ("/app/x", "/dotnet/x", or relative to the current folder) as the vfs's ("C:\title\x")
int dn_path(const char *path, char *out, size_t cap);
// called on the way through: the module has one thread, so the sound is mixed while the app calls the runtime
void dn_pump(void);

void rt_exit_process(u32 code);
// gl.c
void rt_gpu_drain_if_open(void);          // the frames given to the GPU are drawn before the process ends
void gl_window(u32 width, u32 height);       // the window's drawing area is this large from now on
void gl_swap(int interval);                  // SwapBuffers
void gl_cursor(const u8 *rgba, u32 w, u32 h, s32 x, s32 y);   // drawn over the picture at the next swap; null: none
// glsl.c: GLSL 1.10 (one vertex and one fragment shader) as WGSL
enum { GLSL_UNIFORMS = 32, GLSL_VARYINGS = 16 };
typedef struct { char name[48]; int comps, integer, sampler, offset; } GlslUniform;   // offset: bytes from the block's program part; sampler: its number, or -1
typedef struct { GlslUniform u[GLSL_UNIFORMS]; int count, samplers, bytes; char *vs, *fs; char error[256]; } GlslProgram;
int glsl_check(const char *source, char *error, size_t cap);              // 1: it can be translated
int glsl_link(const char *vertex, const char *fragment, GlslProgram *p);  // 1: p's vs and fs are WGSL (the caller's to free)
