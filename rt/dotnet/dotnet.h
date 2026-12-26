// SPDX-License-Identifier: GPL-2.0-or-later
// What the parts of the .NET runtime (rt/dotnet/, docs/dotnet.md) share.
#pragma once
#include "rt.h"
#include "glsl.h"

// A function managed code calls by P/Invoke: NATIVE(library, result, name, (arguments)) { ... } is a plain C function.
// tools/gen-dotnet-natives.mjs reads these lines (one line each) and writes natives.gen.h: the table a DllImport is
// looked up in, and for each shape of arguments the thunk by which Mono's interpreter calls a C function. In an
// argument list: float, double, s64 and u64 are what they are, everything else (pointers too) is a 32-bit integer.
#define NATIVE(library, result, name, arguments) result name arguments

// start.c: a .NET path ("/app/x", "/dotnet/x", or relative to the current folder) as the vfs's ("C:\title\x")
int dn_path(const char *path, char *out, size_t cap);
// called on the way through: the module has one thread, so the sound is mixed while the app calls the runtime
void dn_pump(void);
void dn_sleep(int ms);   // on the app's clock, the sound going on

void rt_exit_process(u32 code);
// gl.c
void rt_gpu_drain_if_open(void);          // the frames given to the GPU are drawn before the process ends
void gl_window(u32 width, u32 height);       // the window's drawing area is this large from now on
void gl_swap(int interval);                  // SwapBuffers
void gl_cursor(const u8 *rgba, u32 w, u32 h, s32 x, s32 y);   // drawn over the picture at the next swap; null: none
