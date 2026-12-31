// SPDX-License-Identifier: GPL-2.0-or-later
// GLSL 1.10 and 1.20 (OpenGL 2's shaders) as WGSL: a shader's text becomes one WGSL stage. A pure function of the text,
// built natively as well, so tests/gfx/gl-glsl64.sh validates what it writes with naga.
//
// What a translated stage reads (opengl32.c fills it for each draw):
//   - the uniform block at binding 0: `view` (OpenGL's viewport and orientation as WebGPU's) and `depth` (z = z * x + w * y:
//     1/2 and 1/2, or -1/2 and 1/2 for a depth range whose far end is the nearer), then an array of vec4f, a slot for each uniform (a matrix: one for each column). The two stages of a program share the slots: a
//     uniform both declare is one;
//   - attributes, each a vec4f at the location the program gives it;
//   - sampler2D number k (in the order the program's stages declare them): its texture at binding 1 + 2 k, its sampler at
//     2 + 2 k. Its slot holds the texture unit, which only opengl32.c reads.
// Between the stages: each varying at the location of its place in the program's list, which the vertex stage makes.
// Every name of the shader's is written with `g_` before it: `texture`, `sampler` or `loop` are names there.
//
// Translated: main() with declarations, assignments, if, for, while, discard and return; float, int, bool, vec2 to vec4,
// mat2 to mat4, sampler2D; the operators but the bits'; the common functions (`builtins` in gl_glsl.c); the preprocessor but
// for macros with arguments. Refused, with the line and the reason, as a compiler refuses a mistake: other functions, arrays,
// structures, ivec and bvec types, other samplers, do loops, ++ and -- and = within an expression, a uniform's own value,
// texture2D in a vertex shader, the fixed-function pipeline's variables (gl_Vertex, gl_ModelViewMatrix, ...), gl_FragCoord,
// gl_FragData and derivatives (their y depends on what is drawn into).
#pragma once
#include <stddef.h>
#include <stdint.h>

enum { GL_GLSL_VERTEX = 0, GL_GLSL_FRAGMENT = 1 };
enum { GLSL_VOID = 0, GLSL_FLOAT, GLSL_VEC2, GLSL_VEC3, GLSL_VEC4, GLSL_INT, GLSL_BOOL, GLSL_MAT2, GLSL_MAT3, GLSL_MAT4, GLSL_SAMPLER2D };
enum { GL_GLSL_ATTRIBS = 16, GL_GLSL_VARYINGS = 15, GL_GLSL_UNIFORMS = 64, GL_GLSL_SLOTS = 128, GL_GLSL_SAMPLERS = 8, GL_GLSL_NAME = 48 };
typedef struct { char name[GL_GLSL_NAME]; uint8_t type; int place; } GlslVar;   // place: an attribute's location, a uniform's first slot
typedef struct GlslProgram {
  GlslVar uniforms[GL_GLSL_UNIFORMS], attribs[GL_GLSL_ATTRIBS], varyings[GL_GLSL_VARYINGS], bound[GL_GLSL_ATTRIBS];
  int samplers[GL_GLSL_SAMPLERS];   // the uniform each sampler is
  int uniform_count, slot_count, attrib_count, varying_count, sampler_count;
  int bound_count;                  // `bound`: the locations glBindAttribLocation gave names, set by the caller
  int alone;                        // set by the caller: a fragment stage without its vertex stage (glCompileShader), which declares its varyings itself
  int error_line; char error[160];
} GlslProgram;

// Writes the stage into `out` and returns its length; 0 with p->error and p->error_line set for a text it does not
// translate. A program: a zeroed GlslProgram, its vertex stage, then with the same one its fragment stage
size_t gl_glsl_wgsl(const char *text, size_t len, int stage, GlslProgram *p, char *out, size_t cap);
