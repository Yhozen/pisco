// SPDX-License-Identifier: GPL-2.0-or-later
// GLSL 1.10 and 1.20 (OpenGL 2.1's shaders) as WGSL: a program's vertex and fragment shader become two WGSL stages with
// one uniform block between them. Pure functions of the texts, built natively as well, so tests/gfx/gl-glsl-x86.sh validates
// what they write with naga.
//
// A shader is read twice: gl_glsl_read when it is compiled (what it declares, or the first mistake), and gl_glsl_wgsl
// when its program is linked, with the places gl_glsl_link gave (GlGlslProgram).
//
// What a translated stage reads (opengl32.c fills it for each draw):
//   - the uniform block at binding 0: two vec4f as the fixed-function block begins (gl_ffp.h's GlUniforms: `view`,
//     `misc`), then the program's uniforms at GlGlslVar.at, each in 16-byte rows (a float is the first of its row, a
//     matrix a row a column, an array one row or more an element);
//   - the vertex shader's attributes, each a vec4f at its location;
//   - the samplers in the program's order: sampler i at binding 1 + 2 i (the texture) and 2 + 2 i.
//
// The fixed function's inputs of a vertex shader (gl_Vertex, gl_Normal, gl_Color, gl_MultiTexCoord0 to 7) are attributes
// like the others, with GlGlslVar.fixed set: the caller gives them from the arrays of glVertexPointer and its kin.
//
// Not translated (the shader is refused, with the line): structures, the fixed function's other variables
// (gl_ModelViewMatrix, gl_TexCoord, gl_FrontColor ...), gl_FragDepth, gl_FragData past 0, the gl_Max... constants,
// samplers other than sampler2D and samplerCube, arrays of samplers, textures read in a vertex shader, attributes that are
// matrices, varying matrices and arrays, assignments and commas inside an expression, a declaration in a condition, `#if`
// with an expression other than numbers, defined names and defined(), `#extension ... : require`, arrays given whole (a constructor, a
// parameter), an array's size that is a conversion (`int(4.0)`), a uniform with a value, an out argument that is not a
// whole variable of the function, a matrix and a scalar added, matrices divided or compared, outerProduct, noise1 to 4, a
// type with its size (`float[2] a`), an element of several components (`v.xy[0]`), an assignment to what is in
// parentheses, a macro whose text is the name of one with parameters, a function of the shader's own with a built-in
// one's name and other parameters, `?:` with a function that has an effect (WGSL computes both sides). A program is one
// shader of each stage, with at most 64 names of each kind of variable (GL_GLSL_VARS: uniforms, attributes, varyings). Refused as well is what a browser would refuse:
// more than 40 blocks (a loop is up to 3) or 64 parentheses inside each other, 250 terms or 120 else ifs in a row, and a
// loop without an end; and a shader that takes more than 128 MB to translate.
//
// gl_PointSize can be written, and does nothing: a point is a pixel. A constant WGSL has no value for (pow(-1.0, 0.5),
// clamp between constants the wrong way round, smoothstep between two that are equal, a derivative of a constant in a
// `const`, a division by a named constant with a 0 in it) is found by WebGPU only: the program links, and its draws are
// left out.
#pragma once
#include <stddef.h>
#include <stdint.h>

enum { GL_GLSL_VERTEX = 0, GL_GLSL_FRAGMENT = 1 };
enum { GL_GLSL_VARS = 64, GL_GLSL_ROWS = 1024, GL_GLSL_SAMPLERS = 8, GL_GLSL_ATTRIBS = 16, GL_GLSL_VARYINGS = 15 };
// types: a scalar kind and its columns and rows
enum { GLSL_VOID = 0, GLSL_FLOAT, GLSL_INT, GLSL_BOOL, GLSL_SAMPLER_2D, GLSL_SAMPLER_CUBE };
enum { GLSL_FIXED_VERTEX = 1, GLSL_FIXED_NORMAL, GLSL_FIXED_COLOR, GLSL_FIXED_TEXCOORD };   // GlGlslVar.fixed; the last: + the unit
typedef struct { uint8_t kind, rows, cols; } GlslType;   // vec3: 3 rows, 1 column; mat3: 3 rows, 3 columns
typedef struct GlGlslVar {
  char name[64];
  GlslType type;
  uint16_t count;          // an array's elements, or 0
  uint8_t used;            // the shader's code names it (a uniform or an attribute no code names is not in the program)
  uint8_t fixed;           // an attribute that is the fixed function's input: GLSL_FIXED_*, else 0
  uint16_t at;             // a uniform's first row in the block; a sampler's number; an attribute's or a varying's location
} GlGlslVar;
typedef struct GlGlslVars { int count; GlGlslVar v[GL_GLSL_VARS]; } GlGlslVars;
typedef struct GlGlslShader {   // what one shader declares and uses
  int ok, stage;
  GlGlslVars uniforms, attributes, varyings;   // (uniforms: samplers too)
  char log[256];           // the first mistake, as "0:<line>: <what>"
} GlGlslShader;
typedef struct GlGlslProgram {
  int ok;
  GlGlslVars uniforms, samplers, attributes, varyings;
  uint32_t rows;           // the block's rows, the first two counted
  uint32_t attribs;        // the locations the attributes are at, a bit each
  int uses_facing;         // the fragment shader reads gl_FrontFacing (known once its stage was written)
  char log[256];
} GlGlslProgram;
typedef struct GlGlslBinding { char name[64]; uint32_t location; } GlGlslBinding;   // glBindAttribLocation

// Reads a shader: 1, or 0 with s->log set
int gl_glsl_read(int stage, const char *text, size_t len, GlGlslShader *s);
// Gives every variable of the two shaders its place: 1, or 0 with p->log set
int gl_glsl_link(const GlGlslShader *vs, const GlGlslShader *fs, const GlGlslBinding *bound, int nbound, GlGlslProgram *p);
// Writes a stage of a linked program into `out` and returns its length; 0 with p->log set when it does not fit.
// `alpha_test`: 0, or the comparison 1 never ... 8 always the fragment stage ends with (the reference is misc.x)
size_t gl_glsl_wgsl(int stage, const char *text, size_t len, int alpha_test, GlGlslProgram *p, char *out, size_t cap);
