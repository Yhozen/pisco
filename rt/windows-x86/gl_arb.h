// SPDX-License-Identifier: GPL-2.0-or-later
// GL_ARB_vertex_program and GL_ARB_fragment_program as WGSL: a program's text (the assembly language of the two
// extensions' specifications) becomes one WGSL stage. A pure function of the text, built natively as well, so
// tests/gfx/gl-arb.sh validates what it writes with naga.
//
// What a translated stage reads (opengl32.c fills it for each draw):
//   - the uniform block: an array of vec4f. The first 23 are the fixed-function block (gl_ffp.h, GlUniforms: slot 0
//     is the viewport's fix, slot 1 the alpha test's reference and the window's height), so a program draws with a
//     fixed-function stage as the other one; slots GL_ARB_FRAGMENT_AT.. are the fragment program's, slots
//     GL_ARB_VERTEX_AT.. the vertex program's: each program lists what its slots hold (GlArbSlot);
//   - a vertex program's attributes, each a vec4f at the location of its number (0 the position, 2 the normal,
//     3 the colour, 4 the secondary colour, 5 the fog coordinate, 8 + n the texture coordinates of unit n: the
//     extension's aliasing of the conventional arrays);
//   - a fragment program's textures: unit i at binding 1 + 2 i, its sampler at 2 + 2 i (as gl_ffp.c's).
// Between the stages: the colour at location 0, texture coordinates n at 1 + n, as gl_ffp.c's stages have them, so
// a vertex program draws with the fixed-function fragment stage as well (the engine's shadow volumes). `eye` is what
// fog and clip plane 0 are taken from: the vertex in eye coordinates (a position-invariant program's too), or
// (0, 0, -fog coordinate, 1) after a vertex program that writes one. A secondary colour does not go between the stages.
#pragma once
#include <stddef.h>
#include <stdint.h>

enum { GL_ARB_VERTEX = 0, GL_ARB_FRAGMENT = 1 };
enum { GL_ARB_FRAGMENT_AT = 23, GL_ARB_FRAGMENT_SLOTS = 30, GL_ARB_VERTEX_AT = 53, GL_ARB_VERTEX_SLOTS = 96, GL_ARB_UNITS = 8 };
// the limits a program is held to (the extensions ask for at least 96 of each, and of a vertex program's slots)
enum { GL_ARB_ENV_PARAMS = 128, GL_ARB_LOCAL_PARAMS = 96 };
enum { GL_ARB_COLOR = 3, GL_ARB_SECONDARY = 4, GL_ARB_FOGCOORD = 5, GL_ARB_TEXCOORD = 8 /* + n */ };   // of attribs and results
// what a slot holds
enum { GL_ARB_SLOT_ENV = 0, GL_ARB_SLOT_LOCAL, GL_ARB_SLOT_MATRIX };
enum { GL_ARB_M_MVP = 0, GL_ARB_M_MODELVIEW, GL_ARB_M_PROJECTION, GL_ARB_M_TEXTURE /* + unit */ };
enum { GL_ARB_T_NONE = 0, GL_ARB_T_INVERSE, GL_ARB_T_TRANSPOSE, GL_ARB_T_INVTRANS };
typedef struct GlArbSlot {
  uint8_t kind;        // GL_ARB_SLOT_*
  uint8_t matrix;      // GL_ARB_M_* (a matrix's row)
  uint8_t transform;   // GL_ARB_T_*
  uint8_t row;
  uint32_t index;      // program.env[index], program.local[index]
} GlArbSlot;
typedef struct GlArbProgram {
  int stage;                      // GL_ARB_VERTEX or GL_ARB_FRAGMENT
  uint32_t attribs, results;      // the attributes it reads and the results it writes, a bit each (GL_ARB_COLOR ...)
  int invariant;                  // a vertex program with ARB_position_invariant
  uint32_t units_2d, units_cube;  // a fragment program: the texture units it samples, by target
  uint32_t instructions, temporaries, addresses;
  uint32_t slot_count; GlArbSlot slots[GL_ARB_VERTEX_SLOTS];
  int error_at;                   // -1, or where in the text the translation stopped
  char error[160];
} GlArbProgram;

// Writes the stage into `out` and returns its length; 0 with p->error and p->error_at set when the text is not a
// program this translates. `alpha_test`: 0, or the comparison 1 never ... 8 always a fragment stage ends with
// (gl_ffp.h's numbers; the reference is the block's slot 1, x). `clip`: a fragment stage tests clip plane 0.
size_t gl_arb_wgsl(const char *text, size_t len, int alpha_test, int clip, GlArbProgram *p, char *out, size_t cap);
