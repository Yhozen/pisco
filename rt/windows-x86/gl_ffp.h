// SPDX-License-Identifier: GPL-2.0-or-later
// OpenGL 1.1's fixed-function pipeline (with GL_ARB_multitexture's second unit, GL_EXT_texture_env_add,
// GL_ARB_texture_env_combine and _dot3, and cube maps) as WGSL:
// one vertex stage for every draw and a fragment stage made from a small key. A pure function of the key, built
// natively as well, so tests/gfx/gl-ffp.sh validates every key's text with naga.
//
// What the shaders take from OpenGL (the rest is in opengl32.c):
//   - matrices are OpenGL's, column by column, as WGSL reads a mat4x4f: `m * v` is OpenGL's product;
//   - clip space: OpenGL's z runs from -w to w, WebGPU's from 0 to w: the vertex stage moves it (z + w) / 2, and
//     scales x and y when the viewport is cut to the window (GlUniforms.view);
//   - texture environments per unit and per base format of the bound texture (GL 1.3 specification, table 3.22):
//     what a texture without colour (GL_ALPHA) or without alpha (GL_RGB, GL_LUMINANCE) gives is settled here;
//   - the alpha test, fog by the eye's distance (linear, exp, exp2) and one user clip plane are done per fragment.
#pragma once
#include <stddef.h>
#include <stdint.h>

// The vertex every fixed-function draw sends (opengl32.c packs it): position xyzw, colour RGBA bytes, two sets of
// coordinates s t r q (texture coordinate generation is done before, by opengl32.c)
enum { GL_LOC_POSITION = 0, GL_LOC_COLOR = 1, GL_LOC_TEX0 = 2, GL_LOC_TEX1 = 3 };
typedef struct { float pos[4]; uint8_t color[4]; float tex0[4], tex1[4]; } GlVertex;
_Static_assert(sizeof(GlVertex) == 52, "GlVertex is the vertex buffer's layout");

enum { GL_FFP_UNITS = 2 };
enum { GL_UNIT_OFF = 0, GL_UNIT_2D, GL_UNIT_CUBE };
enum { GL_ENV_MODULATE = 0, GL_ENV_REPLACE, GL_ENV_DECAL, GL_ENV_BLEND, GL_ENV_ADD, GL_ENV_COMBINE };
enum { GL_BASE_RGB = 0, GL_BASE_RGBA, GL_BASE_ALPHA };   // what the texture has: colour only, both, alpha only
enum { GL_FOG_OFF = 0, GL_FOG_LINEAR, GL_FOG_EXP, GL_FOG_EXP2 };
// GL_ARB_texture_env_combine (and _dot3): a unit's function, its three arguments' sources and operands, its scale
enum { GL_COMBINE_REPLACE = 0, GL_COMBINE_MODULATE, GL_COMBINE_ADD, GL_COMBINE_ADD_SIGNED, GL_COMBINE_INTERPOLATE, GL_COMBINE_SUBTRACT, GL_COMBINE_DOT3_RGB, GL_COMBINE_DOT3_RGBA };
enum { GL_SOURCE_TEXTURE = 0, GL_SOURCE_CONSTANT, GL_SOURCE_PRIMARY, GL_SOURCE_PREVIOUS };
enum { GL_OPERAND_COLOR = 0, GL_OPERAND_ONE_MINUS_COLOR, GL_OPERAND_ALPHA, GL_OPERAND_ONE_MINUS_ALPHA };
typedef struct GlCombine {
  uint8_t mode_rgb, mode_a;            // GL_COMBINE_* (alpha has no dot products)
  uint8_t src_rgb[3], op_rgb[3];       // GL_SOURCE_*, GL_OPERAND_*
  uint8_t src_a[3], op_a[3];           // GL_SOURCE_*, GL_OPERAND_ALPHA or GL_OPERAND_ONE_MINUS_ALPHA
  uint8_t scale_rgb, scale_a;          // 0, 1, 2: times 1, 2, 4
} GlCombine;
// ---- the fragment key: one byte a field, compared and printed as its bytes ----
typedef struct GlFragmentKey {
  uint8_t unit_on[GL_FFP_UNITS];   // GL_UNIT_*: the unit has a target on and a complete texture bound
  uint8_t env[GL_FFP_UNITS];       // GL_ENV_*
  uint8_t base[GL_FFP_UNITS];      // GL_BASE_*
  uint8_t alpha_test;              // 0 off, else the comparison 1 never ... 8 always (OpenGL's GL_NEVER + 1 ...)
  uint8_t fog;                     // GL_FOG_*
  uint8_t clip;                    // GL_CLIP_PLANE0 is on
  uint8_t pad[3];
  GlCombine combine[GL_FFP_UNITS]; // of a unit whose environment is GL_ENV_COMBINE (zeros otherwise)
} GlFragmentKey;
_Static_assert(sizeof(GlFragmentKey) == 44, "GlFragmentKey has no hidden padding");

// ---- the uniform block: the WGSL `U`, member for member. What the fragment stage reads comes first: a translated
// program (gl_arb.h) reads the same first seven vectors, and has its own parameters after the block ----
typedef struct GlUniforms {
  float view[4];          // x' = x * view[0] + w * view[1], y' = y * view[2] + w * view[3]: OpenGL's viewport may reach
                          // past the window, WebGPU's may not; the part inside is WebGPU's and this keeps OpenGL's mapping
  float misc[4];          // the alpha test's reference (0 to 1), the window's height
  float fog_color[4];
  float fog[4];           // start, end, 1 / (end - start), density
  float env_color[GL_FFP_UNITS][4];
  float clip[4];          // clip plane 0, in eye coordinates
  float mvp[16];          // projection x modelview
  float modelview[16];    // for the eye's distance (fog) and the clip plane
  float tex[GL_FFP_UNITS][16];   // the texture matrices
} GlUniforms;
_Static_assert(sizeof(GlUniforms) == 368, "GlUniforms is the WGSL block");

// What goes from a vertex stage to a fragment stage, the same for the fixed-function stages and the translated
// programs, so that either vertex stage draws with either fragment stage
#define GL_VARYINGS_WGSL \
  "struct V {\n  @builtin(position) @invariant position: vec4f,\n  @location(0) color: vec4f,\n" \
  "  @location(1) tex0: vec4f,\n  @location(2) tex1: vec4f,\n  @location(3) tex2: vec4f,\n  @location(4) tex3: vec4f,\n" \
  "  @location(5) tex4: vec4f,\n  @location(6) tex5: vec4f,\n  @location(7) tex6: vec4f,\n  @location(8) tex7: vec4f,\n" \
  "  @location(9) eye: vec4f,\n}\n"
// The end of every vertex stage: OpenGL's clip space (z from -w to w) as WebGPU's (0 to w), and the viewport's fix
#define GL_POSITION_WGSL(view) \
  "  var p = o.position;\n  p.z = (p.z + p.w) * 0.5;\n  p.x = p.x * " view ".x + p.w * " view ".y;\n" \
  "  p.y = p.y * " view ".z + p.w * " view ".w;\n  o.position = p;\n"

// Each writes WGSL text into `out` and returns its length, or 0 (with the reason in `out`) for a key out of range
size_t gl_vertex_wgsl(char *out, size_t cap);
size_t gl_fragment_wgsl(const GlFragmentKey *k, char *out, size_t cap);
void gl_fragment_describe(const GlFragmentKey *k, char *out, size_t cap);
