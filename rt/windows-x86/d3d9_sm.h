// SPDX-License-Identifier: GPL-2.0-or-later
// Direct3D 9's shader bytecode (shader models 1.1 to 3.0, vertex and pixel) as WGSL. A pure function of the
// tokens and a small link key, like the fixed-function generator beside it (d3d9_ffp.h): no globals, no guest
// memory, so it is built natively and every shader it writes is checked with naga (tests/gfx/d3d9-sm.sh).
// What it does not know (an opcode, a register type, a vertex shader that samples textures) it refuses, with the reason: it never guesses.
//
// How a translated shader meets the rest of the pipeline:
// - Between the stages: the fixed-function generator's locations, extended. 0 the diffuse colour (oD0 / v0),
//   1 the specular colour (oD1 / v1), 2 texture coordinates 0 (oT0 / t0), 3 the fog factor (oFog), 4 to 10
//   texture coordinates 1 to 7. A vertex shader writes all eleven (zero where it writes nothing), so any pixel
//   stage pairs with it; a pixel shader reads the ones it uses. The fixed-function vertex stage writes 0 to 3.
//   Shader model 3 declares what its registers between the stages are (a usage and an index): COLOR 0 and 1, FOG 0 and
//   TEXCOORD 0 to 7 travel at those same locations, TEXCOORD 8 and 9, NORMAL 0, TANGENT 0 and BINORMAL 0 at 11 to 15,
//   written only when the vertex shader declares them. A pixel shader that reads another is refused.
// - Vertex inputs: register vN is @location(N), a vec4f (WebGPU fills missing components with 0, 0, 0, 1, as
//   Direct3D does). SmInfo says which usage and usage index each register was declared with: the pipeline maps
//   the vertex declaration's elements onto those locations.
// - Resources, all in group 0 (the GPU ring's draws bind one group): binding 0 is one uniform block both stages read,
//   SmUniforms (the fixed part, then the pixel stage's constants, then the vertex stage's: a pixel shader declares
//   the block only up to its own); a pixel shader's sampler sN is binding 1 + 2N (the texture) and 2 + 2N (the sampler).
#pragma once
#include <stddef.h>
#include <stdint.h>

// what links a shader to the state it runs under; one byte each, like the fixed-function keys
typedef struct SmLinkKey {
  uint8_t fog;             // pixel stage: the colour goes toward U.fog_color by the fog factor (location 3) afterwards;
                           // above 1: by the pixel's depth, as FfpFragmentKey.fog says it (d3d9_ffp.h)
  uint8_t alpha_test;      // pixel stage: 0 off, else D3DCMP_* (1 never ... 8 always) against U.misc.x (0 to 255)
  uint8_t sampler_types[16]; // pixel stage: SM_TEX_* for each sampler a ps_1_x shader reads (it declares none)
  uint8_t point;           // vertex stage: a point list, drawn as quads (the size from oPts or U.point.x)
  uint8_t flat;            // either stage: D3DSHADE_FLAT, the two colours are a triangle's first vertex's
  uint8_t input_types[16]; // vertex stage: how vN arrives (SM_INPUT_*): an integer vertex format (UBYTE4, SHORT2) gives integers
} SmLinkKey;
enum { SM_INPUT_FLOAT = 0, SM_INPUT_UINT = 1, SM_INPUT_SINT = 2, SM_INPUT_BGRA = 3 };   // BGRA: D3DCOLOR's bytes as unorm8x4, put in order
enum { SM_TEX_NONE = 0, SM_TEX_2D = 2, SM_TEX_CUBE = 3, SM_TEX_3D = 4 };   // D3DSAMPLER_TEXTURE_TYPE >> 27

enum { SM_PS_FLOATS = 32, SM_PS_FLOATS3 = 224 };   // a pixel shader's float constants, up to shader model 2 and in 3
// the uniform block of binding 0 (the WGSL struct U, member for member)
typedef struct SmFixedUniforms {
  float half_pixel[4];     // x y: what moves a clip-space position (times its w) by half a pixel
  float fog_color[4];
  float misc[4];           // the alpha reference (0 to 255); table fog's end, 1 / (end - start), density
  float point[4];          // D3DRS_POINTSIZE, _MIN, _MAX, the viewport's height
} SmFixedUniforms;
typedef struct SmUniforms {
  SmFixedUniforms fx;
  float ps_f[SM_PS_FLOATS][4]; int32_t ps_i[16][4]; uint32_t ps_b[16][4];   // the pixel shader's c, i (count, start, step), b (x: 0 or 1)
  int32_t vs_i[16][4]; uint32_t vs_b[16][4];
  float vs_f[256][4];                                              // the vertex shader's c: as many as SmInfo.float_count says
  float ps_more[SM_PS_FLOATS3 - SM_PS_FLOATS][4];                  // the pixel shader's c32 and later, for one of model 3 that reads them
} SmUniforms;
#define SM_UNIFORM_BYTES(vs_floats) (offsetof(SmUniforms, vs_f) + 16 * (size_t)(vs_floats))   // the block a draw sends
#define SM_PIXEL_UNIFORM_BYTES offsetof(SmUniforms, vs_i)                                   // what a pixel shader declares (the whole block when it reads c32 or later)

enum { SM_USAGE_POSITION = 0, SM_USAGE_BLENDWEIGHT, SM_USAGE_BLENDINDICES, SM_USAGE_NORMAL, SM_USAGE_PSIZE, SM_USAGE_TEXCOORD,
       SM_USAGE_TANGENT, SM_USAGE_BINORMAL, SM_USAGE_TESSFACTOR, SM_USAGE_POSITIONT, SM_USAGE_COLOR, SM_USAGE_FOG, SM_USAGE_DEPTH, SM_USAGE_SAMPLE };
typedef struct SmInfo {
  uint8_t pixel;           // 0 a vertex shader, 1 a pixel shader
  uint8_t major, minor;    // the shader model
  uint16_t inputs;         // vertex: the input registers it reads (bit N: vN)
  uint8_t usage[16], usage_index[16];   // vertex: what each input register was declared as (vs_1_1 without dcl: by number)
  uint16_t varyings;       // pixel: the locations it reads; vertex: the locations it writes (bit per location)
  uint16_t samplers;       // pixel: the samplers it reads (bit N: sN)
  uint8_t sampler_types[16]; // SM_TEX_* of each
  uint16_t float_count;    // the float constants it reads (at least 1; a vertex shader's block ends after this many)
  uint8_t int_bool;        // it reads integer or boolean constants
  uint8_t relative;        // it indexes the float constants with a0 or aL
  uint8_t writes_depth;    // pixel: oDepth
  uint8_t writes_psize;    // vertex: oPts
  uint8_t colors;          // pixel: the colour outputs it writes (bit N: oCN; ps_1_x: r0, bit 0)
} SmInfo;

// The WGSL for the bytecode (`count` 32-bit tokens, the version token first) into `out` (at most `cap` bytes with
// the final zero); `info` is filled in. Returns the text's length, or 0 when the shader asks for something not
// covered: `out` then holds the reason.
size_t sm_wgsl(const uint32_t *tokens, size_t count, const SmLinkKey *link, SmInfo *info, char *out, size_t cap);
// The bytecode's length in tokens up to and including its end token (0 when there is none within `max`)
size_t sm_length(const uint32_t *tokens, size_t max);
// "vs_2_0", "ps_1_4" ... for a version token
void sm_version_name(uint32_t version, char *out, size_t cap);
