// SPDX-License-Identifier: GPL-2.0-or-later
// What the two halves of opengl32.dll share: opengl32.c (OpenGL 1.1, the extensions, framebuffer objects, every draw)
// and opengl21.c (what OpenGL 1.2 to 2.1 add: shader and program objects, and the functions that took a name without
// ARB or EXT).
#pragma once
#include "win32.h"
#include "gl_glsl.h"

extern const int rt_opengl;   // recipe.gen.c, [quirks] opengl: the version the app is told, times ten: 11, or 21 with the quirk

// A program object. The uniforms' values lie as the stages read them (gl_glsl.h): row r of the block is values[r],
// the first two are the draw's
typedef struct GlProgram {
  GlGlslProgram info; int relink_failed;   // info.ok: linked; relink_failed: not at the last glLinkProgram, but in use as it was before
  float values[GL_GLSL_ROWS][4]; u32 unit[GL_GLSL_SAMPLERS];
  char *text[2]; u32 len[2];               // the vertex and the fragment shader's, as they were linked
  u32 stage[2][9];                         // the stages' ids; the fragment stage's for each alpha test
  u32 attached[8], attached_count; GlGlslBinding *bound; u32 bound_count; int deleted;
} GlProgram;
// opengl21.c
u32 gl_program_in_use(void);               // glUseProgram's name, or 0
GlProgram *gl_program_ready(void);         // that program when it is linked, or 0
u32 gl_program_stage(GlProgram *p, int stage, int alpha_test);   // its stage's id, or 0
// opengl32.c
void gl_fail(u32 error);                   // what glGetError gives next
int gl_negative(u32 count);                 // 1 for a count below 0, with GL_INVALID_VALUE
int gl_logs(void);                         // SW_GL_STATS
u32 gl_stage_record(const char *wgsl, size_t len);
void gl_drop(u32 id);
void gl_not_done(const char *name);        // said once by each function that does nothing
void gl_attrib_value(u32 index, float x, float y, float z, float w);   // the current value of a generic attribute
const float *gl_attrib_current(u32 index);
void gl_attrib_info(u32 index, u32 name, u32 *out);                    // glGetVertexAttribiv
void gl_texcoord(u32 unit, float s, float t, float r, float q);
void gl_matrix(const float *m, int multiply);                          // the current matrix set, or multiplied
