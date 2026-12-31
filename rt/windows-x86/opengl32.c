// SPDX-License-Identifier: GPL-2.0-or-later
// OpenGL 1.1 for Windows desktop apps (opengl32.dll) and the extensions two engines draw with, on the GPU ring's
// explicit records (rt/d3d12_cmd.h), as Direct3D 9 is (d3d9_gpu.c): no OpenGL is underneath. One context draws
// into the window it was made current with; SwapBuffers presents it. The fixed-function stages are WGSL from
// gl_ffp.c; a vertex or fragment program is WGSL from gl_arb.c.
// The extensions (the string glGetString gives): id Tech 3's GL_ARB_multitexture, GL_EXT_compiled_vertex_array and
// GL_EXT_texture_env_add; id Tech 4's combine environment and dot3, cube maps, textures of any size, S3TC,
// anisotropy, buffer objects (GL_ARB_vertex_buffer_object, kept here: a draw packs from them),
// GL_ARB_vertex_program and GL_ARB_fragment_program, GL_EXT_stencil_wrap and GL_EXT_stencil_two_side; and
// WGL_EXT_swap_control. tests/gfx/opengl.sh draws with each and reads the pixels back.
// What OpenGL 1.2 to 2.1 add (GLSL programs among it: gl_glsl.c) is in opengl21.c, its draws and
// GL_EXT_framebuffer_object here. An app is told of them when its recipe says [quirks] opengl = "2.1": id Tech's engines
// choose what they draw with by the version and the extensions, and were checked with 1.1's.
//
// What a draw becomes: its vertices (from the client arrays or buffer objects between the least and greatest index,
// or from the glBegin / glEnd calls) are packed into one interleaved stream (GlVertex; a vertex program's
// attributes, a vec4 each), strips, fans, quads and polygons into lists of triangles (WebGPU has neither fans nor
// quads), then a pipeline made of the state, the textures and samplers of the units that are on (those a fragment
// program reads), the uniform block (gl_ffp.h, then the programs' parameters: gl_arb.h), one GPU_R_DRAW.
//
// ---- where OpenGL and WebGPU differ, each handled once ----
//  Window y       OpenGL counts from the bottom, WebGPU from the top: viewport, scissor, raster positions and
//                 glReadPixels rows are turned over here (set_view, draw_pixels, read_pixels), and a copy of the
//                 window into a texture is drawn turned over (copy_window). A texture drawn into (a framebuffer
//                 object) has OpenGL's lowest row first, as one the app gave: there clip space is turned over
//                 instead (set_view_rect), and with it which side of a triangle is the front.
//  Clip z         -w..w against 0..w: the vertex stage maps it (gl_ffp.c); depth ranges are WebGPU's as they are.
//  Winding        a triangle's turn is the one it has on the screen, in OpenGL, Direct3D and WebGPU alike:
//                 GL_CCW is the ring's "counter-clockwise" (Direct3D 9's default front face is the clockwise one).
//  Textures       RGBA8 on the GPU (one the window was copied into BGRA8, as the window is), or the S3TC blocks
//                 as they came where the device reads them (kept_blocks); its base format (GL_RGB, GL_RGBA,
//                 GL_ALPHA, ...) is kept for the texture environment, which reads only the components the format has.
//  Clears         a glClear the scissor rectangle or a mask cuts is drawn as a rectangle; a whole one begins a pass.
//  Stencil        the test is part of the pipeline's record, its reference of each draw's: one reference and one pair
//                 of masks for both faces.
//  Not covered (said once, and the draw goes on without it, or is left out): lighting, display lists, the
//  accumulation buffer, polygon modes other than GL_FILL, textures of types other than GL_UNSIGNED_BYTE and
//  GL_UNSIGNED_INT_8_8_8_8 (_REV), copies of the window into a cube map's face or a level other than 0, texture coordinates generated from the normal
//  (GL_SPHERE_MAP; GL_NORMAL_MAP, GL_REFLECTION_MAP of GL_ARB_texture_cube_map), a vertex program's back colours and
//  the secondary colour it gives a fragment program; in a framebuffer object, cube maps, more than one colour
//  buffer; a depth texture read by a shader or given pixels (it is drawn into, as a depth buffer), and an ARB fragment program's fragment.position (its y counts from the other side).
#include <math.h>
#include "opengl32.h"
#include "../windows/com.h"
#include "gl_ffp.h"
#include "gl_arb.h"
#include "../gpu_ring.h"

#define UNSURE_ONCE(...) do { static int told_; if (!told_++) com_unsure(__VA_ARGS__); } while (0)
static float f32_of(u32 bits) { float f; memcpy(&f, &bits, 4); return f; }
static u32 bits_of(float f) { u32 v; memcpy(&v, &f, 4); return v; }
// stdcall arguments: a float takes one 4-byte slot, a double two
static float argf(Cpu *c, int slot) { return f32_of((u32)ARG(slot)); }
static double argd(Cpu *c, int slot) { u64 v = (u64)(u32)ARG(slot) | (u64)(u32)ARG(slot + 1) << 32; double d; memcpy(&d, &v, 8); return d; }
static int gl_stats;
static void gl_session_shot(const char *name, u32 frame);

// ---- OpenGL's numbers ----
enum {
  GL_POINTS = 0, GL_LINES, GL_LINE_LOOP, GL_LINE_STRIP, GL_TRIANGLES, GL_TRIANGLE_STRIP, GL_TRIANGLE_FAN, GL_QUADS, GL_QUAD_STRIP, GL_POLYGON,
  GL_NEVER = 0x200, GL_FRONT = 0x404, GL_BACK = 0x405, GL_FRONT_AND_BACK = 0x408, GL_CW = 0x900, GL_CCW = 0x901,
  GL_CULL_FACE = 0x0B44, GL_LIGHTING = 0x0B50, GL_FOG = 0x0B60, GL_DEPTH_TEST = 0x0B71, GL_STENCIL_TEST = 0x0B90, GL_ALPHA_TEST = 0x0BC0, GL_BLEND = 0x0BE2,
  GL_SCISSOR_TEST = 0x0C11, GL_TEXTURE_GEN_S = 0x0C60, GL_TEXTURE_GEN_T = 0x0C61, GL_TEXTURE_2D = 0x0DE1, GL_POLYGON_OFFSET_FILL = 0x8037, GL_CLIP_PLANE0 = 0x3000,
  GL_VERTEX_ARRAY = 0x8074, GL_NORMAL_ARRAY = 0x8075, GL_COLOR_ARRAY = 0x8076, GL_TEXTURE_COORD_ARRAY = 0x8078,
  GL_BYTE = 0x1400, GL_UNSIGNED_BYTE, GL_SHORT, GL_UNSIGNED_SHORT, GL_INT, GL_UNSIGNED_INT, GL_FLOAT, GL_DOUBLE = 0x140A,
  GL_MODELVIEW = 0x1700, GL_PROJECTION, GL_TEXTURE,
  GL_ALPHA = 0x1906, GL_RGB, GL_RGBA, GL_LUMINANCE, GL_LUMINANCE_ALPHA, GL_BGR = 0x80E0, GL_BGRA = 0x80E1,
  GL_TEXTURE_CUBE_MAP = 0x8513, GL_CUBE_FACE0 = 0x8515, GL_VERTEX_PROGRAM = 0x8620, GL_FRAGMENT_PROGRAM = 0x8804, GL_COMBINE = 0x8570,
  GL_TEXTURE0 = 0x84C0, GL_COLOR_BUFFER_BIT = 0x4000, GL_DEPTH_BUFFER_BIT = 0x100, GL_STENCIL_BUFFER_BIT = 0x400,
};

// ---- the GPU side: ids and records ----
static u32 next_id = 0x40000000u;   // apart from the other front ends' ids
static void rec(u32 op, const u32 *w, u32 n) { u8 *p = rt_gpu_rec_begin(op, 4 * n); memcpy(p, w, 4 * n); rt_gpu_rec_end_quiet(); }
// (what is drawn into, flags 1 and 2, and has one level is GPU_RESOURCE_SCALABLE: the host may draw it larger, rt/d3d12_cmd.h)
static u32 resource_as(u32 dim, u32 format, u32 width, u32 height, u32 layers, u32 mips, u32 flags) {
  u32 w[14] = {next_id++, dim, format, width, 0, height, layers, mips, 1, flags, 1, 0, 0, 0};
  rec(GPU_R_RESOURCE, w, 14); return w[0];
}
static u32 resource_of(u32 dim, u32 format, u32 width, u32 height, u32 layers, u32 mips, u32 flags) {
  return resource_as(dim, format, width, height, layers, mips, (flags & 3) && mips == 1 ? flags | GPU_RESOURCE_SCALABLE : flags);
}
static u32 resource(u32 dim, u32 format, u32 width, u32 height, u32 mips, u32 flags) { return resource_of(dim, format, width, height, 1, mips, flags); }
static void destroy(u32 id) { if (id) rec(GPU_R_DESTROY, &id, 1); }
// Bytes for a buffer, in pieces the ring takes (a record is at most half of it)
static void write_buffer(u32 id, u32 offset, const void *src, u32 bytes, u32 mode) {
  for (u32 at = 0, n; at < bytes; at += n) {
    n = bytes - at < (4u << 20) ? bytes - at : 4u << 20;
    u32 padded = (n + 3) & ~3u;
    u8 *p = rt_gpu_rec_begin(GPU_R_WRITE_BUFFER, 16 + padded); u32 *w = (u32 *)p;
    w[0] = id; w[1] = offset + at; w[2] = padded; w[3] = at ? GPU_WRITE_APPEND : mode; memcpy(p + 16, (const u8 *)src + at, n); rt_gpu_rec_end_quiet();
  }
}
// `count` rows of `pitch` bytes, each `side` pixels high (4: S3TC blocks), in records of at most 4 MiB
static void write_rows(u32 id, u32 mip, u32 layer, u32 x, u32 y, u32 width, u32 count, u32 side, u32 pitch, const u8 *src) {
  u32 rows = (4u << 20) / (pitch ? pitch : 1); if (!rows) rows = 1;
  for (u32 r = 0; r < count; r += rows) {
    u32 n = count - r < rows ? count - r : rows;
    u8 *p = rt_gpu_rec_begin(GPU_R_WRITE_TEXTURE, 36 + n * pitch); u32 *w = (u32 *)p;
    w[0] = id; w[1] = mip; w[2] = x; w[3] = y + r * side; w[4] = layer; w[5] = width; w[6] = n * side; w[7] = 1; w[8] = pitch;
    memcpy(p + 36, src + (size_t)r * pitch, (size_t)n * pitch); rt_gpu_rec_end_quiet();
  }
}
static void write_layer(u32 id, u32 mip, u32 layer, u32 x, u32 y, u32 width, u32 height, const u8 *rgba) { write_rows(id, mip, layer, x, y, width, height, 1, 4 * width, rgba); }
static void write_texture(u32 id, u32 mip, u32 x, u32 y, u32 width, u32 height, const u8 *rgba) { write_layer(id, mip, 0, x, y, width, height, rgba); }
enum { DXGI_RGBA8 = 28, DXGI_BGRA8 = 87, DXGI_BC1 = 71, DXGI_BC2 = 74, DXGI_BC3 = 77, DXGI_D24S8 = 45, DXGI_R32G32B32A32_FLOAT = 2, DXGI_R8G8B8A8_UNORM = 28, DXGI_R32G32_FLOAT = 16 };
static struct { u64 draws, skipped, vertices, frames, texture_bytes, clears_drawn, copies; } stat;

// ---- textures ----
typedef struct {
  u32 gpu, w, h, levels;            // the GPU texture (all levels of a w x h level 0; a cube map's six layers)
  u32 defined[6];                   // which levels were given, for each face (a 2D texture has one)
  u32 internal;                     // the internal format level 0 was given with
  u8 base, lum, cube, told;         // GL_BASE_*; LUM_*; a cube map; said to be incomplete
  u8 drawn;                         // the GPU texture is one to draw into: BGRA8 (drawable)
  u8 blocks;                        // the GPU texture has the S3TC blocks of `internal` as they came
  u8 depth;                         // a depth texture: D24S8, level 0 only
  u8 makes;                         // GL_GENERATE_MIPMAP: the smaller levels are made anew when level 0 is given or changed
  u32 min, mag, wrap_s, wrap_t, most; float aniso;   // most: GL_TEXTURE_MAX_LEVEL
  float min_lod, max_lod;
  u32 samp;                         // the sampler of the line above, or 0
} Tex;
static Tex **texs; static u32 tex_cap;   // by name
#define TEX_NEW {.min = 0x2702, .mag = 0x2601, .wrap_s = 0x2901, .wrap_t = 0x2901, .most = 1000, .min_lod = -1000, .max_lod = 1000}
static Tex unnamed[2] = {TEX_NEW, TEX_NEW};   // name 0: a texture of each target's own (2D, cube map)
static Tex *tex_of(u32 name, int make) {
  if (name >= tex_cap) {
    if (!make || name >= (1u << 22)) return 0;
    u32 n = tex_cap ? tex_cap : 1024; while (n <= name) n *= 2;
    texs = realloc(texs, n * sizeof *texs); memset(texs + tex_cap, 0, (n - tex_cap) * sizeof *texs); tex_cap = n;
  }
  if (!texs[name] && make) { Tex *t = calloc(1, sizeof *t); *t = (Tex)TEX_NEW; texs[name] = t; }
  return texs[name];
}

// ---- the context's state ----
// The fixed-function stages draw with GL_FFP_UNITS texture units (what GL_MAX_TEXTURE_UNITS says); a fragment
// program reads UNITS of them, and a vertex program ATTRIBS attributes (GL_ARB_vertex_program, GL_ARB_fragment_program)
enum { UNITS = GL_ARB_UNITS, ATTRIBS = 16, ENV_PARAMS = GL_ARB_ENV_PARAMS, LOCAL_PARAMS = GL_ARB_LOCAL_PARAMS };
typedef struct { int on; u32 size, type, stride, ptr; int normalized; u32 buffer; } Array;   // buffer: the buffer object `ptr` is a place in, or 0
typedef struct { u8 on; u32 mode[4]; float object[4][4], eye[4][4]; } TexGen;   // on: a bit for each of s t r q
typedef struct { u32 mode_rgb, mode_a, src_rgb[3], src_a[3], op_rgb[3], op_a[3]; float scale_rgb, scale_a; } Combine;   // OpenGL's numbers
typedef struct { float m[32][16]; int depth; } Stack;
typedef struct { u32 func, ref, mask, fail, zfail, zpass, write; } Stencil;   // a face's stencil test, OpenGL's numbers
static struct {
  int current;                        // a context is current
  u32 hdc, hwnd;                      // the window
  u32 width, height;                  // what is drawn into, the window or a framebuffer object: its size,
  u32 color_tex, depth_tex, level;    // its colour and depth textures (0: no depth), the level of the colour one
  u32 fbo, rbo; int no_alpha;         // the framebuffer object bound, or 0; the renderbuffer bound; its texture has no alpha
  int no_depth, no_stencil;           // it has only the other one of the two: a depth texture here is both
  int new_frame;                      // nothing was drawn since the last present
  int pass_open; u32 copy_dst, copy_mip;   // copy_dst: the pass begun last is on this texture (copy_into), or 0
  u32 frames;
  // enables
  int tex2d[UNITS], texcube[UNITS], blend, depth_test, cull, alpha_test, fog, scissor, offset_fill, clip0, stencil, stencil_two_side, lighting;
  u32 active, client_active;          // texture units
  u32 bound[UNITS], bound_cube[UNITS];   // texture names, by target
  u32 array_buffer, element_buffer, pack_buffer, unpack_buffer;   // buffer objects
  u32 env[UNITS]; float env_color[UNITS][4]; Combine combine[UNITS]; TexGen texgen[UNITS];
  // programs: which are on and bound, their environment parameters (0 the vertex programs', 1 the fragment programs')
  int vp_on, fp_on; u32 vp_bound, fp_bound; float env_param[2][ENV_PARAMS][4];
  int program_error_at; char program_error[200];
  u32 src, dst, src_a, dst_a, equation, equation_a, depth_func, cull_face, front_face, alpha_func; float alpha_ref;
  int depth_mask; u8 color_mask;
  float offset_factor, offset_units;
  s32 vp[4], sc[4]; double depth_near, depth_far;
  u32 fog_mode; float fog_start, fog_end, fog_density, fog_color[4];
  float clear_color[4]; double clear_depth; u32 clear_stencil;
  Stencil stencil_face[2]; u32 stencil_active;   // 0 the front faces' (and both, without GL_STENCIL_TEST_TWO_SIDE_EXT), 1 the back faces'; the face the calls set
  double clip_plane[4];               // in eye coordinates
  u32 matrix_mode; Stack modelview, projection, texture[UNITS];
  float color[4], tex[UNITS][4], normal[3];   // the current values
  float attrib_now[ATTRIBS][4];       // the generic attributes' current values
  Array vertex, color_array, normal_array, tex_array[UNITS], attrib[ATTRIBS];
  u32 unpack_alignment, pack_alignment, unpack_row_length, pack_row_length;
  float raster[4]; int raster_valid; float zoom_x, zoom_y;
  u32 error;
  // glBegin / glEnd
  int in_begin; u32 begin_mode; GlVertex *imm; u32 imm_count, imm_cap;
} gl;

static void identity(float *m) { memset(m, 0, 64); m[0] = m[5] = m[10] = m[15] = 1.0f; }
static void reset_state(void) {
  for (int i = 0; i < UNITS; i++) {
    gl.env[i] = 0x2100; identity(gl.texture[i].m[0]); gl.texture[i].depth = 0; gl.tex[i][3] = 1.0f;
    gl.combine[i] = (Combine){0x2100, 0x2100, {0x1702, 0x8578, 0x8576}, {0x1702, 0x8578, 0x8576}, {0x0300, 0x0300, 0x0302}, {0x0302, 0x0302, 0x0302}, 1.0f, 1.0f};
    for (int k = 0; k < 4; k++) gl.texgen[i].mode[k] = 0x2400;
    gl.texgen[i].object[0][0] = gl.texgen[i].eye[0][0] = gl.texgen[i].object[1][1] = gl.texgen[i].eye[1][1] = 1.0f;
  }
  gl.program_error_at = -1;
  gl.stencil_face[0] = gl.stencil_face[1] = (Stencil){0x207, 0, ~0u, 0x1E00, 0x1E00, 0x1E00, ~0u}; gl.stencil_active = 0;
  identity(gl.modelview.m[0]); identity(gl.projection.m[0]); gl.modelview.depth = gl.projection.depth = 0;
  for (int i = 0; i < ATTRIBS; i++) gl.attrib_now[i][3] = 1.0f;
  gl.src = gl.src_a = 1; gl.dst = gl.dst_a = 0; gl.equation = gl.equation_a = 0x8006; gl.depth_func = 0x201; gl.cull_face = GL_BACK; gl.front_face = GL_CCW; gl.alpha_func = 0x207;
  gl.depth_mask = 1; gl.color_mask = 15; gl.depth_near = 0; gl.depth_far = 1;
  gl.fog_mode = 0x0800; gl.fog_end = 1; gl.fog_density = 1;
  gl.clear_depth = 1; gl.matrix_mode = GL_MODELVIEW;
  gl.color[0] = gl.color[1] = gl.color[2] = gl.color[3] = 1.0f; gl.normal[2] = 1.0f;
  gl.unpack_alignment = gl.pack_alignment = 4; gl.zoom_x = gl.zoom_y = 1.0f; gl.raster[3] = 1.0f; gl.raster_valid = 1;
}
static Stack *stack(void) { return gl.matrix_mode == GL_PROJECTION ? &gl.projection : gl.matrix_mode == GL_TEXTURE ? &gl.texture[gl.active] : &gl.modelview; }
static float *top(Stack *s) { return s->m[s->depth]; }
static void mul(float *r, const float *a, const float *b) {   // r = a b, column-major
  float t[16];
  for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) { float v = 0; for (int k = 0; k < 4; k++) v += a[k * 4 + j] * b[i * 4 + k]; t[i * 4 + j] = v; }
  memcpy(r, t, 64);
}
static void mult(const float *m) { float *t = top(stack()); mul(t, t, m); }
static int inverse(double *inv, const float *m) {   // a 4x4 inverse by cofactors; 0 if singular
  double a[16]; for (int i = 0; i < 16; i++) a[i] = m[i];
  inv[0] = a[5]*a[10]*a[15] - a[5]*a[11]*a[14] - a[9]*a[6]*a[15] + a[9]*a[7]*a[14] + a[13]*a[6]*a[11] - a[13]*a[7]*a[10];
  inv[4] = -a[4]*a[10]*a[15] + a[4]*a[11]*a[14] + a[8]*a[6]*a[15] - a[8]*a[7]*a[14] - a[12]*a[6]*a[11] + a[12]*a[7]*a[10];
  inv[8] = a[4]*a[9]*a[15] - a[4]*a[11]*a[13] - a[8]*a[5]*a[15] + a[8]*a[7]*a[13] + a[12]*a[5]*a[11] - a[12]*a[7]*a[9];
  inv[12] = -a[4]*a[9]*a[14] + a[4]*a[10]*a[13] + a[8]*a[5]*a[14] - a[8]*a[6]*a[13] - a[12]*a[5]*a[10] + a[12]*a[6]*a[9];
  inv[1] = -a[1]*a[10]*a[15] + a[1]*a[11]*a[14] + a[9]*a[2]*a[15] - a[9]*a[3]*a[14] - a[13]*a[2]*a[11] + a[13]*a[3]*a[10];
  inv[5] = a[0]*a[10]*a[15] - a[0]*a[11]*a[14] - a[8]*a[2]*a[15] + a[8]*a[3]*a[14] + a[12]*a[2]*a[11] - a[12]*a[3]*a[10];
  inv[9] = -a[0]*a[9]*a[15] + a[0]*a[11]*a[13] + a[8]*a[1]*a[15] - a[8]*a[3]*a[13] - a[12]*a[1]*a[11] + a[12]*a[3]*a[9];
  inv[13] = a[0]*a[9]*a[14] - a[0]*a[10]*a[13] - a[8]*a[1]*a[14] + a[8]*a[2]*a[13] + a[12]*a[1]*a[10] - a[12]*a[2]*a[9];
  inv[2] = a[1]*a[6]*a[15] - a[1]*a[7]*a[14] - a[5]*a[2]*a[15] + a[5]*a[3]*a[14] + a[13]*a[2]*a[7] - a[13]*a[3]*a[6];
  inv[6] = -a[0]*a[6]*a[15] + a[0]*a[7]*a[14] + a[4]*a[2]*a[15] - a[4]*a[3]*a[14] - a[12]*a[2]*a[7] + a[12]*a[3]*a[6];
  inv[10] = a[0]*a[5]*a[15] - a[0]*a[7]*a[13] - a[4]*a[1]*a[15] + a[4]*a[3]*a[13] + a[12]*a[1]*a[7] - a[12]*a[3]*a[5];
  inv[14] = -a[0]*a[5]*a[14] + a[0]*a[6]*a[13] + a[4]*a[1]*a[14] - a[4]*a[2]*a[13] - a[12]*a[1]*a[6] + a[12]*a[2]*a[5];
  inv[3] = -a[1]*a[6]*a[11] + a[1]*a[7]*a[10] + a[5]*a[2]*a[11] - a[5]*a[3]*a[10] - a[9]*a[2]*a[7] + a[9]*a[3]*a[6];
  inv[7] = a[0]*a[6]*a[11] - a[0]*a[7]*a[10] - a[4]*a[2]*a[11] + a[4]*a[3]*a[10] + a[8]*a[2]*a[7] - a[8]*a[3]*a[6];
  inv[11] = -a[0]*a[5]*a[11] + a[0]*a[7]*a[9] + a[4]*a[1]*a[11] - a[4]*a[3]*a[9] - a[8]*a[1]*a[7] + a[8]*a[3]*a[5];
  inv[15] = a[0]*a[5]*a[10] - a[0]*a[6]*a[9] - a[4]*a[1]*a[10] + a[4]*a[2]*a[9] + a[8]*a[1]*a[6] - a[8]*a[2]*a[5];
  double det = a[0] * inv[0] + a[1] * inv[4] + a[2] * inv[8] + a[3] * inv[12];
  if (det == 0) return 0;
  for (int i = 0; i < 16; i++) inv[i] /= det;
  return 1;
}

// ---- the window's buffers and passes ----
static struct { u32 width, height, color_tex, depth_tex; } win;
static struct { int sent; s32 v[4], s[4]; double n, f; float fix[4]; } view;
static void draw_into(u32 color, u32 level, u32 depth, u32 width, u32 height, int no_alpha) {
  if (gl.color_tex == color && gl.level == level && gl.depth_tex == depth && gl.width == width && gl.height == height && gl.no_alpha == no_alpha) return;
  gl.color_tex = color; gl.level = level; gl.depth_tex = depth; gl.width = width; gl.height = height; gl.no_alpha = no_alpha; gl.pass_open = 0; view.sent = 0;
}
static void draw_into_window(void) { gl.no_depth = gl.no_stencil = 0; draw_into(win.color_tex, 0, win.depth_tex, win.width, win.height, 0); }
// (as large as the window's client area is now)
static void size_buffers(void) {
  s32 w = 640, h = 480;
  if (!win32_client_size(gl.hwnd, &w, &h) || w <= 0 || h <= 0) { w = 640; h = 480; }
  if (win.color_tex && (u32)w == win.width && (u32)h == win.height) return;
  destroy(win.color_tex); destroy(win.depth_tex);
  win.width = (u32)w; win.height = (u32)h;
  win.color_tex = resource(2, DXGI_BGRA8, win.width, win.height, 1, 1);
  win.depth_tex = resource(2, DXGI_D24S8, win.width, win.height, 1, 2);
  if (!gl.fbo) draw_into_window();
  if (rt_trace) rt_log("OpenGL: the window's buffers are %ux%u", win.width, win.height);
}
// a context made current in a window: the viewport and the scissor rectangle are the whole of it
static void make_buffers(void) {
  u32 w = win.width, h = win.height; int had = win.color_tex != 0;
  size_buffers();
  if (!had || w != win.width || h != win.height) { gl.vp[2] = gl.sc[2] = (s32)win.width; gl.vp[3] = gl.sc[3] = (s32)win.height; }
}
// before anything draws in a frame: the buffers follow a window that changed its size since the last one. The viewport
// stays the app's to set, as on Windows
static void frame_start(void) { if (gl.new_frame) { gl.new_frame = 0; size_buffers(); } }
static void begin_pass(u32 flags) {
  if (!gl.depth_tex) flags &= GPU_PASS_CLEAR_COLOR;
  u32 w[10] = {gl.color_tex, gl.level, gl.depth_tex, flags, bits_of(gl.clear_color[0]), bits_of(gl.clear_color[1]), bits_of(gl.clear_color[2]), bits_of(gl.no_alpha ? 1.0f : gl.clear_color[3]),
               bits_of((float)gl.clear_depth), gl.clear_stencil & 255};
  rec(GPU_R_PASS, w, 10); gl.pass_open = 1; gl.copy_dst = 0;
}
static void clampi(s32 *v, s32 lo, s32 hi) { if (*v < lo) *v = lo; if (*v > hi) *v = hi; }
// the viewport and the scissor rectangle, turned over (OpenGL's y counts from the bottom); `vp` and `sc` in OpenGL's
// terms. A viewport that reaches past the window is cut to it (WebGPU wants it inside), and view.fix scales clip space
// so that what is drawn lands where OpenGL's viewport puts it (outside the window, nothing is). In a framebuffer object
// rows count as OpenGL counts them: nothing is turned over but clip space's y.
static void set_view_rect(const s32 *vp, const s32 *sc, double n, double f) {
  if (view.sent && !memcmp(view.v, vp, 16) && !memcmp(view.s, sc, 16) && view.n == n && view.f == f) return;
  view.sent = 1; memcpy(view.v, vp, 16); memcpy(view.s, sc, 16); view.n = n; view.f = f;
  s32 x0 = sc[0], y0 = sc[1], x1 = sc[0] + sc[2], y1 = sc[1] + sc[3];
  clampi(&x0, 0, (s32)gl.width); clampi(&x1, 0, (s32)gl.width); clampi(&y0, 0, (s32)gl.height); clampi(&y1, 0, (s32)gl.height);
  if (x1 < x0) x1 = x0; if (y1 < y0) y1 = y0;
  float lo = (float)(n < 0 ? 0 : n > 1 ? 1 : n), hi = (float)(f < 0 ? 0 : f > 1 ? 1 : f);
  // OpenGL's viewport in WebGPU's coordinates (y from the top), and its part inside the window
  float W = (float)gl.width, H = (float)gl.height, vw = (float)(vp[2] > 0 ? vp[2] : 1), vh = (float)(vp[3] > 0 ? vp[3] : 1), vx = (float)vp[0], vt = gl.fbo ? (float)vp[1] : H - (float)vp[1] - vh;
  float cx0 = vx < 0 ? 0 : vx > W ? W : vx, cx1 = vx + vw > W ? W : vx + vw < 0 ? 0 : vx + vw, ct0 = vt < 0 ? 0 : vt > H ? H : vt, ct1 = vt + vh > H ? H : vt + vh < 0 ? 0 : vt + vh;
  float cw = cx1 - cx0, ch = ct1 - ct0;
  if (cw < 1 || ch < 1) { cx0 = 0; ct0 = 0; cw = W; ch = H; x0 = x1 = 0; y0 = y1 = 0; }   // nothing of it is in the window: an empty scissor draws nothing
  view.fix[0] = vw / cw; view.fix[1] = (2 * (vx - cx0) + vw) / cw - 1;
  view.fix[2] = gl.fbo ? -vh / ch : vh / ch; view.fix[3] = 1 - (2 * (vt - ct0) + vh) / ch;
  u32 w[10] = {bits_of(cx0), bits_of(ct0), bits_of(cw), bits_of(ch), bits_of(lo), bits_of(hi), (u32)x0, (u32)(gl.fbo ? y0 : (s32)gl.height - y1), (u32)(x1 - x0), (u32)(y1 - y0)};
  rec(GPU_R_VIEWPORT, w, 10);
}
static void set_view(void) {
  s32 full[4] = {0, 0, (s32)gl.width, (s32)gl.height};
  set_view_rect(gl.vp, gl.scissor ? gl.sc : full, gl.depth_near, gl.depth_far);
}

// ---- shaders, samplers, pipelines ----
static u32 shader_record(const char *text, size_t len) {
  u8 *p = rt_gpu_rec_begin(GPU_R_SHADER, 8 + (u32)len); u32 *w = (u32 *)p;
  w[0] = next_id++; w[1] = (u32)len; memcpy(p + 8, text, len); rt_gpu_rec_end_quiet();
  return w[0];
}
static char shader_text[16384];
static u32 vertex_shader(void) {
  static u32 id; if (id) return id;
  size_t n = gl_vertex_wgsl(shader_text, sizeof shader_text);
  if (!n) rt_fatal("OpenGL: the vertex stage: %s", shader_text);
  return id = shader_record(shader_text, n);
}
typedef struct { GlFragmentKey key; u32 id; } FragmentShader;
static FragmentShader *fragment_shaders; static u32 fragment_shader_count;
static u32 fragment_shader(const GlFragmentKey *k) {
  for (u32 i = 0; i < fragment_shader_count; i++) if (!memcmp(&fragment_shaders[i].key, k, sizeof *k)) return fragment_shaders[i].id;
  char hex[2 * sizeof *k + 1], what[200];
  for (size_t i = 0; i < sizeof *k; i++) snprintf(hex + 2 * i, 3, "%02x", ((const u8 *)k)[i]);
  gl_fragment_describe(k, what, sizeof what);
  size_t n = gl_fragment_wgsl(k, shader_text, sizeof shader_text);
  u32 id = n ? shader_record(shader_text, n) : 0;
  if (!n) com_unsure("OpenGL: no fragment stage for %s (%s): %s", hex, what, shader_text);
  else if (gl_stats) rt_log("OpenGL shader fs %s: %s", hex, what);
  fragment_shaders = realloc(fragment_shaders, (fragment_shader_count + 1) * sizeof *fragment_shaders);
  fragment_shaders[fragment_shader_count++] = (FragmentShader){*k, id};
  return id;
}
typedef struct { u8 u, v, mag, min, mip, lod, aniso, pad; u32 id; } Sampler;   // lod: the greatest level read
static Sampler *samplers; static u32 sampler_count;
static u32 sampler_of(Sampler k) {
  for (u32 i = 0; i < sampler_count; i++) if (!memcmp(&samplers[i], &k, 8)) return samplers[i].id;
  k.id = next_id++;
  u32 w[9] = {k.id, k.u, k.v, 3, k.mag, k.min, k.mip, k.aniso, bits_of((float)k.lod)};
  rec(GPU_R_SAMPLER, w, 9);
  samplers = realloc(samplers, (sampler_count + 1) * sizeof *samplers); samplers[sampler_count++] = k;
  return k.id;
}
// GL_REPEAT, GL_MIRRORED_REPEAT; GL_CLAMP, _TO_EDGE and _TO_BORDER clamp
static u8 wrap(u32 w) { return w == 0x2901 ? 1 : w == 0x8370 ? 2 : 3; }
static u32 sampler(Tex *t) {
  if (t->samp) return t->samp;
  Sampler k = {0};
  k.u = wrap(t->wrap_s); k.v = wrap(t->wrap_t);
  k.mag = t->mag == 0x2601;
  k.min = t->min == 0x2601 || t->min == 0x2701 || t->min == 0x2703;
  k.mip = t->min == 0x2702 || t->min == 0x2703;
  k.lod = t->min >= 0x2700 && t->min <= 0x2703 ? (u8)(t->most < 32 ? t->most : 32) : 0;
  if (t->max_lod < k.lod) k.lod = t->max_lod > 0 ? (u8)t->max_lod : 0;
  if (t->max_lod <= 0) { k.min = k.mag; k.mip = 0; }   // (never smaller than the texture, then: OpenGL reads it with the other filter)
  k.aniso = t->aniso > 1 ? (u8)(t->aniso > 16 ? 16 : t->aniso) : 1;
  return t->samp = sampler_of(k);
}
// vs 0: the fixed-function vertex stage; attribs: a vertex program's attributes (0: the fixed-function vertex, GlVertex);
// units, cubes: the texture units bound, and which of them are cube maps; block: the uniform block's bytes;
// offscreen: 1, the target has no depth buffer (copy_into, a framebuffer object without one); 2, the fragment stage asks
// which side is the front; ops: the blend operation | the one for alpha << 4 (0: added)
typedef struct {
  u32 vs, fs; u8 topology, cull, front, write_mask, blend, src, dst, src_a, dst_a, depth_compare, depth_write, units, cubes, offscreen; u16 attribs; s32 bias; u32 slope, block;
  u16 stencil[2]; u8 stencil_read, stencil_write, stencil_on, ops;   // the front faces' and the back faces' stencil test, as GPU_R_PIPELINE packs them
} PipelineKey;
_Static_assert(sizeof(PipelineKey) == 44, "PipelineKey has no hidden padding");
// State that changes nothing of what is drawn leaves the key, so that it makes no pipeline of its own: blending where
// no colour is written, or by one and zero; a depth bias where depth is neither tested nor written; a stencil test that
// always passes and changes nothing (id Tech 4 leaves one on while it fills the depth buffer); which side is the front
// where the two are drawn alike. (The alpha test's is settled in the draw: it is the fragment stage's.)
static void settle(PipelineKey *k) {
  enum { PASSES = 0x8111 };   // always; keep, keep, keep
  if (!k->write_mask || (!k->ops && k->src == 2 && k->dst == 1 && k->src_a == 2 && k->dst_a == 1)) k->blend = k->src = k->dst = k->src_a = k->dst_a = k->ops = 0;
  if (k->depth_compare == 8 && !k->depth_write) { k->bias = 0; k->slope = 0; }
  if (k->stencil[0] == PASSES && k->stencil[1] == PASSES) k->stencil[0] = k->stencil[1] = k->stencil_read = k->stencil_write = k->stencil_on = 0;
  if (!k->cull && k->stencil[0] == k->stencil[1] && !(k->offscreen & 2)) k->front = 0;
}
typedef struct { PipelineKey key; u32 id; } Pipeline;
static Pipeline *pipelines; static u32 pipeline_count;
static u32 pipeline(const PipelineKey *k) {
  for (u32 i = 0; i < pipeline_count; i++) if (!memcmp(&pipelines[i].key, k, sizeof *k)) return pipelines[i].id;
  u32 w[GPU_PIPELINE_WORDS + 3 + 6 * UNITS + 2 + 4 * ATTRIBS + 3], n = GPU_PIPELINE_WORDS, id = next_id++, units = __builtin_popcount(k->units);
  u32 head[GPU_PIPELINE_WORDS] = {id, k->vs, k->fs, k->topology, k->cull, k->front, DXGI_BGRA8, k->write_mask, k->blend, k->src, k->dst, k->ops ? k->ops & 15 : 1, k->src_a, k->dst_a, k->ops ? k->ops >> 4 : 1,
    k->offscreen & 1 ? 0 : DXGI_D24S8, k->depth_compare, k->depth_write, (u32)k->bias, k->slope, 1 + 2 * units, 1, k->attribs ? __builtin_popcount(k->attribs) : 4, k->stencil_on};
  memcpy(w, head, sizeof head);
  w[n++] = 0; w[n++] = GPU_BIND_UNIFORM; w[n++] = k->block;
  for (u32 i = 0; i < UNITS; i++) if (k->units & (1u << i)) { w[n++] = 1 + 2 * i; w[n++] = (k->cubes >> i & 1) ? GPU_BIND_TEXTURE_CUBE : GPU_BIND_TEXTURE_2D; w[n++] = 0; w[n++] = 2 + 2 * i; w[n++] = GPU_BIND_SAMPLER; w[n++] = 0; }
  if (k->attribs) {   // a vertex program's: a vec4f each, at the location of its number
    w[n++] = 16 * __builtin_popcount(k->attribs); w[n++] = 0;
    for (u32 i = 0, at = 0; i < ATTRIBS; i++) if (k->attribs >> i & 1) { w[n++] = i; w[n++] = 0; w[n++] = at; w[n++] = DXGI_R32G32B32A32_FLOAT; at += 16; }
  } else {
    w[n++] = sizeof(GlVertex); w[n++] = 0;
    u32 attrs[4][4] = {{GL_LOC_POSITION, 0, offsetof(GlVertex, pos), DXGI_R32G32B32A32_FLOAT}, {GL_LOC_COLOR, 0, offsetof(GlVertex, color), DXGI_R8G8B8A8_UNORM},
                       {GL_LOC_TEX0, 0, offsetof(GlVertex, tex0), DXGI_R32G32B32A32_FLOAT}, {GL_LOC_TEX1, 0, offsetof(GlVertex, tex1), DXGI_R32G32B32A32_FLOAT}};
    memcpy(w + n, attrs, sizeof attrs); n += 16;
  }
  if (k->stencil_on) { w[n++] = k->stencil[0]; w[n++] = k->stencil[1]; w[n++] = k->stencil_read | (u32)k->stencil_write << 8; }
  rec(GPU_R_PIPELINE, w, n);
  pipelines = realloc(pipelines, (pipeline_count + 1) * sizeof *pipelines); pipelines[pipeline_count++] = (Pipeline){*k, id};
  return id;
}

// ---- programs (GL_ARB_vertex_program, GL_ARB_fragment_program): the text, and its WGSL stage (gl_arb.c) ----
typedef struct {
  char *text; u32 len; int ok; GlArbProgram info;
  u32 shader[2][9];                 // the stage's id; a fragment program's without and with clip plane 0, for each alpha test (0: off)
  float local[LOCAL_PARAMS][4];
} Prog;
static Prog **progs; static u32 prog_cap;
static Prog *prog_of(u32 name, int make) {
  if (name >= prog_cap) {
    if (!make || name >= (1u << 20)) return 0;
    u32 n = prog_cap ? prog_cap : 256; while (n <= name) n *= 2;
    progs = realloc(progs, n * sizeof *progs); memset(progs + prog_cap, 0, (n - prog_cap) * sizeof *progs); prog_cap = n;
  }
  if (!progs[name] && make) progs[name] = calloc(1, sizeof(Prog));
  return progs[name];
}
static void drop_shaders(Prog *p) { for (int i = 0; i < 18; i++) { destroy(p->shader[i / 9][i % 9]); p->shader[i / 9][i % 9] = 0; } }
static u32 prog_shader(Prog *p, int alpha_test, int clip) {
  u32 *id = &p->shader[clip][alpha_test]; if (*id) return *id;
  size_t cap = 16 * (size_t)p->len + 16384; char *out = malloc(cap); GlArbProgram info;
  size_t n = gl_arb_wgsl(p->text, p->len, alpha_test, clip, &info, out, cap);
  if (!n) { com_unsure("OpenGL: a program is not translated: %s", info.error); p->ok = 0; }
  else *id = shader_record(out, n);
  free(out);
  return *id;
}
// OpenGL's blend factors -> the ring's (Direct3D's numbers); for alpha, the colour factors read alpha
static u8 blend_factor(u32 f, int alpha) {
  switch (f) {
  case 0: return 1; case 1: return 2;
  case 0x300: return alpha ? 5 : 3; case 0x301: return alpha ? 6 : 4; case 0x302: return 5; case 0x303: return 6;
  case 0x304: return 7; case 0x305: return 8; case 0x306: return alpha ? 7 : 9; case 0x307: return alpha ? 8 : 10; case 0x308: return 11;
  default: UNSURE_ONCE("OpenGL: blend factor 0x%x", f); return 2;
  }
}

static u8 blend_operation(u32 e) { return e == 0x800A ? 2 : e == 0x800B ? 3 : e == 0x8007 ? 4 : e == 0x8008 ? 5 : 1; }
static void blend_state(PipelineKey *k) {
  k->blend = 1; k->src = blend_factor(gl.src, 0); k->dst = blend_factor(gl.dst, 0); k->src_a = blend_factor(gl.src_a, 1); k->dst_a = blend_factor(gl.dst_a, 1);
  u8 op = blend_operation(gl.equation), op_a = blend_operation(gl.equation_a);
  if (op > 3) k->src = k->dst = 2; if (op_a > 3) k->src_a = k->dst_a = 2;   // (the least and the greatest do not read the factors; WebGPU wants them to be one)
  k->ops = op == 1 && op_a == 1 ? 0 : (u8)(op | op_a << 4);
}

// ---- vertices from the client arrays ----
static float read_comp(u32 type, const u8 *p, int normalize) {
  switch (type) {
  case GL_FLOAT: { float f; memcpy(&f, p, 4); return f; }
  case GL_DOUBLE: { double d; memcpy(&d, p, 8); return (float)d; }
  case GL_SHORT: { s16 v; memcpy(&v, p, 2); return normalize ? (float)v / 32767.0f : (float)v; }
  case GL_INT: { s32 v; memcpy(&v, p, 4); return normalize ? (float)v / 2147483647.0f : (float)v; }
  case GL_UNSIGNED_BYTE: return normalize ? (float)*p / 255.0f : (float)*p;
  case GL_BYTE: return normalize ? (float)(s8)*p / 127.0f : (float)(s8)*p;
  case GL_UNSIGNED_SHORT: { u16 v; memcpy(&v, p, 2); return normalize ? (float)v / 65535.0f : (float)v; }
  case GL_UNSIGNED_INT: { u32 v; memcpy(&v, p, 4); return normalize ? (float)((double)v / 4294967295.0) : (float)v; }
  default: UNSURE_ONCE("OpenGL: an array of type 0x%x", type); return 0;
  }
}
static u32 type_size(u32 type) { switch (type) { case GL_BYTE: case GL_UNSIGNED_BYTE: return 1; case GL_SHORT: case GL_UNSIGNED_SHORT: return 2; case GL_DOUBLE: return 8; default: return 4; } }
// ---- buffer objects (GL_ARB_vertex_buffer_object): the bytes are kept here; a draw reads its vertices from them as
// it reads an array in the app's memory, the array's pointer being the place in the buffer ----
typedef struct { u8 *data; u32 size; int mapped; } Buf;
static Buf **bufs; static u32 buf_cap;
static Buf *buf_of(u32 name, int make) {
  if (name >= buf_cap) {
    if (!make || name >= (1u << 22)) return 0;
    u32 n = buf_cap ? buf_cap : 1024; while (n <= name) n *= 2;
    bufs = realloc(bufs, n * sizeof *bufs); memset(bufs + buf_cap, 0, (n - buf_cap) * sizeof *bufs); buf_cap = n;
  }
  if (!bufs[name] && make) bufs[name] = calloc(1, sizeof(Buf));
  return bufs[name];
}
// `bytes` at `at` of a buffer, or of the app's memory when `buffer` is 0; zeros when the buffer does not have them
static const u8 *bytes_at(u32 buffer, u64 at, u32 bytes) {
  static const u8 zeros[64];
  if (!buffer) return (const u8 *)GP(at);
  Buf *b = buf_of(buffer, 0);
  return b && b->data && at + bytes <= b->size ? b->data + at : zeros;
}
static const u8 *element(const Array *a, u32 i) {
  u32 size = a->size * type_size(a->type), stride = a->stride ? a->stride : size;
  return bytes_at(a->buffer, (u64)a->ptr + (u64)stride * i, size > 32 ? 32 : size);
}
// Where element `lo` of an array is, and the bytes from one to the next; 0 when the array is in a buffer that does not
// have all of the `nv` from there on (element() then answers for each)
static const u8 *elements(const Array *a, u32 lo, u32 nv, u32 *stride) {
  u32 size = a->size * type_size(a->type); *stride = a->stride ? a->stride : size;
  u64 at = (u64)a->ptr + (u64)*stride * lo;
  if (!a->buffer) return (const u8 *)GP(at);
  Buf *b = buf_of(a->buffer, 0);
  return b && b->data && at + (u64)*stride * (nv - 1) + (size > 32 ? 32 : size) <= b->size ? b->data + at : 0;
}
// `nv` elements of an array from `lo` as vec4f, `step` floats from one to the next; what an element does not have is
// 0, 0, 0, 1. A draw spends most of its time here: the array is looked up once, and what engines give has its own loop
static void load(float *o, u32 step, const Array *a, u32 lo, u32 nv, int normalize) {
  u32 size = a->size < 4 ? a->size : 4, ts = type_size(a->type), stride; const u8 *q = elements(a, lo, nv, &stride);
  if (q && a->type == GL_FLOAT && size == 3) for (; nv; nv--, o += step, q += stride) { memcpy(o, q, 12); o[3] = 1; }
  else if (q && a->type == GL_FLOAT && size == 2) for (; nv; nv--, o += step, q += stride) { memcpy(o, q, 8); o[2] = 0; o[3] = 1; }
  else if (q && a->type == GL_FLOAT && size == 4) for (; nv; nv--, o += step, q += stride) memcpy(o, q, 16);
  else if (q && a->type == GL_UNSIGNED_BYTE && size == 4 && normalize) for (; nv; nv--, o += step, q += stride) for (int j = 0; j < 4; j++) o[j] = (float)q[j] / 255.0f;
  else for (u32 v = 0; v < nv; v++, o += step) {
    const u8 *p = q ? q + (size_t)stride * v : element(a, lo + v);
    o[0] = o[1] = o[2] = 0; o[3] = 1;
    for (u32 j = 0; j < size; j++) o[j] = read_comp(a->type, p + j * ts, normalize);
  }
}
static u8 to_byte(float v) { v = v < 0 ? 0 : v > 1 ? 1 : v; return (u8)(v * 255.0f + 0.5f); }
// Texture coordinate generation, done here for each vertex: a coordinate that is generated is the plane's product
// with the vertex (GL_OBJECT_LINEAR) or with the vertex in eye coordinates (GL_EYE_LINEAR: the plane was taken
// through the inverse of the modelview matrix when it was given, glTexGen)
static void texgen(int unit, float *t, const float *pos) {
  const TexGen *g = &gl.texgen[unit]; float eye[4]; int have = 0;
  for (int k = 0; k < 4; k++) {
    if (!(g->on >> k & 1)) continue;
    if (g->mode[k] == 0x2401) t[k] = g->object[k][0] * pos[0] + g->object[k][1] * pos[1] + g->object[k][2] * pos[2] + g->object[k][3] * pos[3];
    else if (g->mode[k] == 0x2400) {
      const float *m = top(&gl.modelview);
      if (!have++) for (int i = 0; i < 4; i++) eye[i] = m[i] * pos[0] + m[4 + i] * pos[1] + m[8 + i] * pos[2] + m[12 + i] * pos[3];
      t[k] = g->eye[k][0] * eye[0] + g->eye[k][1] * eye[1] + g->eye[k][2] * eye[2] + g->eye[k][3] * eye[3];
    }
    else UNSURE_ONCE("OpenGL: texture coordinate generation of mode 0x%x is not done", g->mode[k]);
  }
}
// `nv` vertices from `lo`, as the fixed-function vertex stage has them
static void fetch(GlVertex *v, u32 lo, u32 nv) {
  enum { STEP = sizeof *v / 4 };
  load((float *)v, STEP, &gl.vertex, lo, nv, 0);
  if (gl.color_array.on) {
    const Array *a = &gl.color_array; u32 size = a->size < 4 ? a->size : 4, ts = type_size(a->type), stride; int bytes = a->type == GL_UNSIGNED_BYTE; const u8 *q = elements(a, lo, nv, &stride);
    if (q && bytes && size == 4) for (u32 i = 0; i < nv; i++) memcpy(v[i].color, q + (size_t)stride * i, 4);
    else for (u32 i = 0; i < nv; i++) {
      const u8 *p = q ? q + (size_t)stride * i : element(a, lo + i);
      v[i].color[3] = 255; for (u32 k = 0; k < size; k++) v[i].color[k] = bytes ? p[k] : to_byte(read_comp(a->type, p + k * ts, 1));
    }
  } else {
    u8 cur[4]; for (int k = 0; k < 4; k++) cur[k] = to_byte(gl.color[k]);
    for (u32 i = 0; i < nv; i++) memcpy(v[i].color, cur, 4);
  }
  for (int u = 0; u < GL_FFP_UNITS; u++) {
    float *t = (float *)v + (u ? offsetof(GlVertex, tex1) : offsetof(GlVertex, tex0)) / 4;
    if (gl.tex_array[u].on) load(t, STEP, &gl.tex_array[u], lo, nv, 0);
    else for (u32 i = 0; i < nv; i++) memcpy(t + STEP * i, gl.tex[u], 16);
    if (gl.texgen[u].on) for (u32 i = 0; i < nv; i++) texgen(u, t + STEP * i, v[i].pos);
  }
}
// A vertex program's attributes, `nv` vertices from `lo`: a vec4f each, in the order of their numbers. An attribute
// comes from its generic array when that is on, else from the conventional array it shares its number with (0 the
// position, 2 the normal, 3 the colour, 8 + n the coordinates of unit n), else it is the current value. glsl: a GLSL
// program's, or 0. Those share no number but 0's; the ones that are the fixed function's inputs (gl_MultiTexCoord0) are
// from its arrays, wherever the link placed them
static float *pack_attribs(u32 mask, u32 lo, u32 nv, const GlGlslProgram *glsl) {
  u32 count = (u32)__builtin_popcount(mask), k = 0; float *out = malloc((size_t)nv * count * 16 + 16); u8 fixed[ATTRIBS] = {0};
  if (glsl) for (int i = 0; i < glsl->attributes.count; i++) fixed[glsl->attributes.v[i].at] = glsl->attributes.v[i].fixed;
  for (u32 i = 0; i < ATTRIBS; i++) {
    if (!(mask >> i & 1)) continue;
    const Array *a = 0; float cur[4] = {0, 0, 0, 1}; int normalize = 0;
    // (the conventional array's number, as a vertex program counts them)
    u32 n = !glsl ? i : fixed[i] >= GLSL_FIXED_TEXCOORD ? 8u + fixed[i] - GLSL_FIXED_TEXCOORD : fixed[i] == GLSL_FIXED_COLOR ? 3 : fixed[i] == GLSL_FIXED_NORMAL ? 2 : i;
    int generic = !glsl || !fixed[i] || fixed[i] == GLSL_FIXED_VERTEX;
    if (generic && gl.attrib[i].on) { a = &gl.attrib[i]; normalize = a->normalized; }
    else if (i == 0 && gl.vertex.on) a = &gl.vertex;
    else if (glsl && generic) memcpy(cur, gl.attrib_now[i], 16);
    else if (n == 2) { if (gl.normal_array.on) { a = &gl.normal_array; normalize = 1; } else memcpy(cur, gl.normal, 12); }
    else if (n == 3) { if (gl.color_array.on) { a = &gl.color_array; normalize = 1; } else memcpy(cur, gl.color, 16); }
    else if (n >= 8) { if (gl.tex_array[n - 8].on) a = &gl.tex_array[n - 8]; else memcpy(cur, gl.tex[n - 8], 16); }
    float *o = out + 4 * k++;
    if (a && (a->ptr || a->buffer)) load(o, 4 * count, a, lo, nv, normalize);
    else for (u32 v = 0; v < nv; v++, o += 4 * count) memcpy(o, cur, 16);
  }
  return out;
}

// ---- a draw ----
// Ring buffers for vertices and indices: what a draw needs is appended; when the end is reached the buffer starts
// again with new storage (GPU_WRITE_DISCARD), and the draws before keep the old.
enum { VB_SIZE = 8u << 20, IB_SIZE = 4u << 20 };
static u32 vb, vb_at, ib, ib_at;
static u32 put_vertices(const void *v, u32 bytes) {
  u32 mode = GPU_WRITE_APPEND;
  if (bytes > VB_SIZE) return ~0u;
  if (!vb) { vb = resource(0, 0, VB_SIZE, 1, 1, 0); vb_at = VB_SIZE; }
  if (vb_at + bytes > VB_SIZE) { vb_at = 0; mode = GPU_WRITE_DISCARD; }
  u32 at = vb_at; write_buffer(vb, at, v, bytes, mode); vb_at += (bytes + 15) & ~15u;
  return at;
}
static u32 put_indices(const u32 *ix, u32 count) {
  u32 bytes = 4 * count, mode = GPU_WRITE_APPEND;
  if (bytes > IB_SIZE) return ~0u;
  if (!ib) { ib = resource(0, 0, IB_SIZE, 1, 1, 0); ib_at = IB_SIZE; }
  if (ib_at + bytes > IB_SIZE) { ib_at = 0; mode = GPU_WRITE_DISCARD; }
  u32 at = ib_at; write_buffer(ib, at, ix, bytes, mode); ib_at += (bytes + 15) & ~15u;
  return at;
}
// a primitive's indices as a list: `in` are positions in the vertex list; the topology the list is drawn with
static u32 *expand(u32 mode, const u32 *in, u32 n, u32 *out_n, u8 *topology) {
  u32 cap = 3 * n + 6, k = 0; u32 *o = malloc(4 * cap);
  switch (mode) {
  case GL_POINTS: *topology = 1; for (u32 i = 0; i < n; i++) o[k++] = in[i]; break;
  case GL_LINES: *topology = 2; for (u32 i = 0; i + 1 < n; i += 2) { o[k++] = in[i]; o[k++] = in[i + 1]; } break;
  case GL_LINE_STRIP: case GL_LINE_LOOP: *topology = 2;
    for (u32 i = 0; i + 1 < n; i++) { o[k++] = in[i]; o[k++] = in[i + 1]; }
    if (mode == GL_LINE_LOOP && n > 2) { o[k++] = in[n - 1]; o[k++] = in[0]; }
    break;
  case GL_TRIANGLES: *topology = 4; for (u32 i = 0; i + 2 < n; i += 3) { o[k++] = in[i]; o[k++] = in[i + 1]; o[k++] = in[i + 2]; } break;
  case GL_TRIANGLE_STRIP: *topology = 4;   // every other triangle turned, so that all keep the first one's winding
    for (u32 i = 0; i + 2 < n; i++) { if (i & 1) { o[k++] = in[i + 1]; o[k++] = in[i]; } else { o[k++] = in[i]; o[k++] = in[i + 1]; } o[k++] = in[i + 2]; }
    break;
  case GL_TRIANGLE_FAN: case GL_POLYGON: *topology = 4; for (u32 i = 1; i + 1 < n; i++) { o[k++] = in[0]; o[k++] = in[i]; o[k++] = in[i + 1]; } break;
  case GL_QUADS: *topology = 4;
    for (u32 i = 0; i + 3 < n; i += 4) { o[k++] = in[i]; o[k++] = in[i + 1]; o[k++] = in[i + 2]; o[k++] = in[i]; o[k++] = in[i + 2]; o[k++] = in[i + 3]; }
    break;
  case GL_QUAD_STRIP: *topology = 4;
    for (u32 i = 0; i + 3 < n; i += 2) { o[k++] = in[i]; o[k++] = in[i + 1]; o[k++] = in[i + 3]; o[k++] = in[i]; o[k++] = in[i + 3]; o[k++] = in[i + 2]; }
    break;
  default: UNSURE_ONCE("OpenGL: primitive mode %u", mode); *topology = 4;
  }
  *out_n = k; return o;
}
// (programs: both stages are, and read nothing of the texture units' environments and matrices)
static void uniforms(GlUniforms *u, int programs) {
  mul(u->mvp, top(&gl.projection), top(&gl.modelview));
  memcpy(u->modelview, top(&gl.modelview), 64);
  if (!programs) for (int i = 0; i < GL_FFP_UNITS; i++) { memcpy(u->tex[i], top(&gl.texture[i]), 64); memcpy(u->env_color[i], gl.env_color[i], 16); }
  memcpy(u->fog_color, gl.fog_color, 16);
  u->fog[0] = gl.fog_start; u->fog[1] = gl.fog_end; u->fog[2] = gl.fog_end != gl.fog_start ? 1.0f / (gl.fog_end - gl.fog_start) : 0.0f; u->fog[3] = gl.fog_density;
  u->misc[0] = roundf((gl.alpha_ref < 0 ? 0 : gl.alpha_ref > 1 ? 1 : gl.alpha_ref) * 255.0f) / 255.0f;
  u->misc[1] = (float)gl.height;
  for (int i = 0; i < 4; i++) u->clip[i] = (float)gl.clip_plane[i];
}
static int complete(const Tex *t) {   // what OpenGL would sample: level 0, and every level when a mipmap filter is on
  if (!t || !t->gpu) return 0;
  if (t->depth) { UNSURE_ONCE("OpenGL: a depth texture is read by a draw: it is black here"); return 0; }
  u32 all = (2u << (t->most < t->levels ? t->most : t->levels - 1)) - 1, need = t->min >= 0x2700 && t->min <= 0x2703 ? all : 1;   // (levels are at most 14: textures are at most TEXTURE_MOST wide)
  for (int f = 0; f < (t->cube ? 6 : 1); f++) if ((t->defined[f] & need) != need) return 0;
  return 1;
}
// the texture of a unit's target, or 0: none is bound, or it is incomplete (OpenGL: as if the target were off)
static Tex *unit_texture(int unit, int cube) {
  u32 name = cube ? gl.bound_cube[unit] : gl.bound[unit]; Tex *t = name ? tex_of(name, 0) : &unnamed[cube];
  if (complete(t) && t->cube == cube) return t;
  if (gl_stats > 1 && t && !t->told) { t->told = 1; rt_log("OpenGL: texture %u (%ux%u, %u levels, levels given 0x%x, min 0x%x) is incomplete", name, t->w, t->h, t->levels, t->defined[0], t->min); }
  return 0;
}
// what a program samples where no complete texture is bound: black, as OpenGL gives
static u32 no_texture(int cube, u32 *samp) {
  static u32 id[2], s;
  if (!id[cube]) { u8 black[4] = {0, 0, 0, 255}; id[cube] = resource_of(2, DXGI_RGBA8, 1, 1, cube ? 6 : 1, 1, 0); for (u32 f = 0; f < (cube ? 6u : 1u); f++) write_layer(id[cube], 0, f, 0, 0, 1, 1, black); }
  if (!s) { Tex t = {0}; t.min = t.mag = 0x2600; t.wrap_s = t.wrap_t = 0x812F; s = sampler(&t); }
  *samp = s; return id[cube];
}
// A program's parameters as its stage reads them (gl_arb.h): the slots of its uniform block
static void matrix_of(int which, int transform, const GlUniforms *u, float *m) {
  memcpy(m, which == GL_ARB_M_MVP ? u->mvp : top(which == GL_ARB_M_MODELVIEW ? &gl.modelview : which == GL_ARB_M_PROJECTION ? &gl.projection : &gl.texture[which - GL_ARB_M_TEXTURE]), 64);
  if (transform == GL_ARB_T_INVERSE || transform == GL_ARB_T_INVTRANS) { double inv[16]; if (inverse(inv, m)) for (int i = 0; i < 16; i++) m[i] = (float)inv[i]; }
  if (transform == GL_ARB_T_TRANSPOSE || transform == GL_ARB_T_INVTRANS) for (int i = 0; i < 4; i++) for (int j = i + 1; j < 4; j++) { float t = m[4 * i + j]; m[4 * i + j] = m[4 * j + i]; m[4 * j + i] = t; }
}
static void fill_slots(float (*dst)[4], const Prog *p, int stage, const GlUniforms *u) {
  float m[16]; int have = -1;
  for (u32 i = 0; i < p->info.slot_count; i++) {
    const GlArbSlot *sl = &p->info.slots[i];
    if (sl->kind == GL_ARB_SLOT_ENV) memcpy(dst[i], gl.env_param[stage][sl->index], 16);
    else if (sl->kind == GL_ARB_SLOT_LOCAL) memcpy(dst[i], p->local[sl->index], 16);
    else {
      int key = sl->matrix << 8 | sl->transform;
      if (key != have) { matrix_of(sl->matrix, sl->transform, u, m); have = key; }
      for (int j = 0; j < 4; j++) dst[i][j] = m[4 * j + sl->row];   // (a row of a matrix kept column by column)
    }
  }
}
// a unit's combine environment as the fragment key has it (gl_ffp.h); arguments the function does not read are 0
static void combine_key(GlCombine *k, const Combine *m) {
  static const u32 modes[8] = {0x1E01, 0x2100, 0x0104, 0x8574, 0x8575, 0x84E7, 0x86AE, 0x86AF}, args[8] = {1, 2, 2, 2, 3, 2, 2, 2};
  for (u8 i = 0; i < 8; i++) { if (modes[i] == m->mode_rgb) k->mode_rgb = i; if (modes[i] == m->mode_a && i < 6) k->mode_a = i; }
  for (u32 j = 0; j < args[k->mode_rgb]; j++) { k->src_rgb[j] = (u8)(m->src_rgb[j] == 0x1702 ? GL_SOURCE_TEXTURE : m->src_rgb[j] - 0x8576 + GL_SOURCE_CONSTANT) & 3; k->op_rgb[j] = (u8)(m->op_rgb[j] - 0x0300) & 3; }
  k->scale_rgb = m->scale_rgb >= 4 ? 2 : m->scale_rgb >= 2 ? 1 : 0; k->scale_a = m->scale_a >= 4 ? 2 : m->scale_a >= 2 ? 1 : 0;
  if (k->mode_rgb == GL_COMBINE_DOT3_RGBA) { k->mode_a = 0; return; }   // (its dot product is the alpha too; the alpha's scale counts)
  for (u32 j = 0; j < args[k->mode_a]; j++) { k->src_a[j] = (u8)(m->src_a[j] == 0x1702 ? GL_SOURCE_TEXTURE : m->src_a[j] - 0x8576 + GL_SOURCE_CONSTANT) & 3; k->op_a[j] = m->op_a[j] == 0x0303 ? GL_OPERAND_ONE_MINUS_ALPHA : GL_OPERAND_ALPHA; }
}
// a face's stencil test as the pipeline's record has it (d3d12_cmd.h): the three operations and the comparison
static u32 stencil_op(u32 op) {
  switch (op) { case 0: return 2; case 0x1E01: return 3; case 0x1E02: return 4; case 0x1E03: return 5; case 0x150A: return 6; case 0x8507: return 7; case 0x8508: return 8; default: return 1; }
}
static int stencil_compares(const Stencil *s) { return s->func != GL_NEVER && s->func != GL_NEVER + 7; }   // reads the reference through the mask
static int stencil_refers(const Stencil *s) { return stencil_compares(s) || s->fail == 0x1E01 || s->zfail == 0x1E01 || s->zpass == 0x1E01; }   // (GL_REPLACE writes it)
static u16 stencil_key(const Stencil *s) { return (u16)(stencil_op(s->fail) | stencil_op(s->zfail) << 4 | stencil_op(s->zpass) << 8 | (s->func - GL_NEVER + 1) << 12); }
// The state's stencil test in a pipeline's key; the draw's reference is returned. The reference and the masks are one for
// both faces (WebGPU's, Direct3D's). A face that does not read one (it always passes, and replaces nothing) takes the
// other's: id Tech 4's shadows set the front faces' only. sided: 0 for points, lines and pixels, which are front faces
static u32 stencil_state(PipelineKey *k, int sided) {
  const Stencil *f = &gl.stencil_face[0], *b = &gl.stencil_face[sided && gl.stencil_two_side];
  const Stencil *ref = stencil_refers(f) || !stencil_refers(b) ? f : b, *read = stencil_compares(f) || !stencil_compares(b) ? f : b;
  if ((stencil_refers(f) && stencil_refers(b) && (u8)b->ref != (u8)f->ref) || (stencil_compares(f) && stencil_compares(b) && (u8)b->mask != (u8)f->mask) || (u8)b->write != (u8)f->write)
    UNSURE_ONCE("OpenGL: a stencil reference or mask of the back faces that is not the front faces'");
  k->stencil_on = 1; k->stencil_read = stencil_compares(read) ? (u8)read->mask : 255; k->stencil_write = (u8)f->write;
  k->stencil[0] = stencil_key(f); k->stencil[1] = stencil_key(b);
  return stencil_refers(ref) ? ref->ref & 255 : 0;
}
// Draws `n` indices (into `verts`, `nv` of them, `stride` bytes each) with the state as it is. `vp`: the vertex
// program the vertices were packed for (pack_attribs), or 0: they are GlVertex. `own`: a draw of this file's own (a
// clear, glDrawPixels) gives its pipeline key, uniforms, texture and stencil reference instead. `glsl`: a linked
// program, which is both stages.
typedef struct { PipelineKey pk; GlUniforms u; u32 texture, samp; u8 base, ref; } Own;
// a target without a depth and stencil buffer: both tests pass, and nothing is written
static void no_depth(PipelineKey *k) { k->offscreen |= 1; k->depth_compare = 8; k->depth_write = 0; k->stencil[0] = k->stencil[1] = 0; k->stencil_read = k->stencil_write = k->stencil_on = 0; }
// a target with one of the two: the other's test passes, and nothing of it is written
static void one_of_two(PipelineKey *k) {
  if (gl.no_depth) { k->depth_compare = 8; k->depth_write = 0; }
  if (gl.no_stencil) k->stencil[0] = k->stencil[1] = k->stencil_read = k->stencil_write = k->stencil_on = 0;
}
static int target(void);
static void draw(u32 mode, const void *verts, u32 stride, u32 nv, const u32 *idx, u32 n, const Own *own, Prog *vp, GlProgram *glsl) {
  if (!gl.current || !nv || !n) return;
  frame_start();
  if (!own && !target()) { stat.skipped++; return; }
  if (gl.lighting) UNSURE_ONCE("OpenGL: lighting is not drawn (the vertex colours are used)");
  u32 nl; u8 topology; u32 *list = expand(mode, idx, n, &nl, &topology);
  if (!nl) { free(list); return; }
  if (!gl.pass_open) begin_pass(0);
  if (!own) set_view();
  static _Alignas(8) u8 block[16 * GL_GLSL_ROWS]; _Static_assert(GL_GLSL_ROWS >= GL_ARB_VERTEX_AT + GL_ARB_VERTEX_SLOTS, "both kinds of program fit");
  PipelineKey pk; GlUniforms *u = (GlUniforms *)block; u32 bind[2 * UNITS], nb = 0, stencil_ref = 0;
  if (own) { pk = own->pk; stencil_ref = own->ref; *u = own->u; pk.vs = vertex_shader(); pk.block = sizeof *u; if (pk.units) { bind[nb++] = own->texture; bind[nb++] = own->samp; } }
  else {
    Prog *fp = gl.fp_on ? prog_of(gl.fp_bound, 0) : 0;
    int alpha = gl.alpha_test && gl.alpha_func != GL_NEVER + 7 ? (int)(gl.alpha_func - GL_NEVER + 1) : 0;   // (GL_ALWAYS is no test)
    int clip = gl.clip0 && (!vp || vp->info.invariant);   // (OpenGL: no other vertex program's vertices are clipped)
    if (clip && vp && vp->info.results >> GL_ARB_FOGCOORD & 1) { UNSURE_ONCE("OpenGL: a clip plane with a vertex program that gives a fog coordinate (not clipped)"); clip = 0; }
    memset(&pk, 0, sizeof pk);
    if (glsl) {
      pk.fs = gl_program_stage(glsl, GL_GLSL_FRAGMENT, alpha); pk.attribs = glsl->info.attribs ? (u16)glsl->info.attribs : 1; pk.block = 16 * glsl->info.rows;
      if (glsl->info.uses_facing) pk.offscreen = 2;
      for (int i = 0; i < glsl->info.samplers.count; i++) {
        int cube = glsl->info.samplers.v[i].type.kind == GLSL_SAMPLER_CUBE; Tex *t = glsl->unit[i] < UNITS ? unit_texture((int)glsl->unit[i], cube) : 0;
        pk.units |= (u8)(1u << i); pk.cubes |= (u8)(cube << i);
        if (t) { bind[nb++] = t->gpu; bind[nb++] = sampler(t); } else { u32 sm, id = no_texture(cube, &sm); bind[nb++] = id; bind[nb++] = sm; }
      }
      memcpy(block + 32, glsl->values[2], pk.block - 32);
      u->misc[0] = gl.alpha_ref < 0 ? 0 : gl.alpha_ref > 1 ? 1 : gl.alpha_ref; u->misc[1] = (float)gl.height;
      u->misc[2] = gl.fbo ? 0 : (float)gl.height; u->misc[3] = gl.fbo ? 1 : -1;   // (where a pixel is: gl_FragCoord.y)
    } else { uniforms(u, vp && fp); pk.block = sizeof *u; }
    if (glsl) {}
    else if (fp && fp->ok) {   // a fragment program: the textures of the units it reads, by the target it reads them as
      pk.fs = prog_shader(fp, alpha, clip);
      if (vp && vp->info.results & fp->info.attribs & 1u << GL_ARB_SECONDARY) UNSURE_ONCE("OpenGL: a vertex program's secondary colour does not reach the fragment program");
      if (!vp && fp->info.attribs >> (GL_ARB_TEXCOORD + GL_FFP_UNITS)) UNSURE_ONCE("OpenGL: a fragment program without a vertex program has the texture coordinates of %u units only", GL_FFP_UNITS);
      for (int i = 0; i < UNITS; i++) {
        int cube = fp->info.units_cube >> i & 1;
        if (!((fp->info.units_2d | fp->info.units_cube) >> i & 1)) continue;
        Tex *t = unit_texture(i, cube);
        pk.units |= (u8)(1u << i); pk.cubes |= (u8)(cube << i);
        if (t) { bind[nb++] = t->gpu; bind[nb++] = sampler(t); } else { u32 sm, id = no_texture(cube, &sm); bind[nb++] = id; bind[nb++] = sm; }
      }
      fill_slots((float (*)[4])(block + 16 * GL_ARB_FRAGMENT_AT), fp, 1, u); pk.block = 16 * (GL_ARB_FRAGMENT_AT + GL_ARB_FRAGMENT_SLOTS);
    } else if (fp) { free(list); stat.skipped++; return; }
    else {
      GlFragmentKey fk; memset(&fk, 0, sizeof fk);
      for (int i = 0; i < GL_FFP_UNITS; i++) {
        int cube = gl.texcube[i];
        if (!cube && !gl.tex2d[i]) continue;
        Tex *t = unit_texture(i, cube);
        if (!t) continue;   // OpenGL: an incomplete texture is as if texturing were off for the unit
        fk.unit_on[i] = cube ? GL_UNIT_CUBE : GL_UNIT_2D; fk.base[i] = t->base;
        fk.env[i] = gl.env[i] == 0x1E01 ? GL_ENV_REPLACE : gl.env[i] == 0x2101 ? GL_ENV_DECAL : gl.env[i] == 0x0BE2 ? GL_ENV_BLEND : gl.env[i] == 0x0104 ? GL_ENV_ADD : gl.env[i] == GL_COMBINE ? GL_ENV_COMBINE : GL_ENV_MODULATE;
        if (fk.env[i] == GL_ENV_COMBINE) combine_key(&fk.combine[i], &gl.combine[i]);
        pk.units |= (u8)(1u << i); pk.cubes |= (u8)(cube << i); bind[nb++] = t->gpu; bind[nb++] = sampler(t);
      }
      fk.alpha_test = (u8)alpha;
      if (gl.fog) fk.fog = gl.fog_mode == 0x2601 ? GL_FOG_LINEAR : gl.fog_mode == 0x0801 ? GL_FOG_EXP2 : GL_FOG_EXP;
      fk.clip = (u8)clip;
      pk.fs = fragment_shader(&fk);
    }
    if (glsl) pk.vs = gl_program_stage(glsl, GL_GLSL_VERTEX, 0);
    else if (vp) {
      pk.vs = prog_shader(vp, 0, 0); pk.attribs = (u16)vp->info.attribs;
      fill_slots((float (*)[4])(block + 16 * GL_ARB_VERTEX_AT), vp, 0, u); pk.block = 16 * (GL_ARB_VERTEX_AT + (vp->info.slot_count ? vp->info.slot_count : 1));
    } else pk.vs = vertex_shader();
    if (!pk.fs || !pk.vs) { free(list); stat.skipped++; return; }
    if (gl.cull && topology == 4) {
      if (gl.cull_face == GL_FRONT_AND_BACK) { free(list); return; }
      pk.cull = gl.cull_face == GL_FRONT ? 1 : 2;
    }
    pk.front = (gl.front_face == GL_CW) != (gl.fbo != 0);
    pk.write_mask = gl.color_mask;
    if (gl.no_alpha) pk.write_mask &= 7;
    if (gl.blend) blend_state(&pk);
    pk.depth_compare = gl.depth_test ? (u8)(gl.depth_func - GL_NEVER + 1) : 8;
    pk.depth_write = gl.depth_test && gl.depth_mask;
    if (gl.offset_fill && topology == 4) { pk.bias = (s32)gl.offset_units; pk.slope = bits_of(gl.offset_factor); }
    if (gl.stencil) stencil_ref = stencil_state(&pk, topology == 4);
    if (!gl.depth_tex) no_depth(&pk); else one_of_two(&pk);
  }
  pk.topology = topology;
  memcpy(u->view, view.fix, 16);
  u32 at = put_vertices(verts, nv * stride), iat = put_indices(list, nl);
  free(list);
  if (at == ~0u || iat == ~0u) { UNSURE_ONCE("OpenGL: a draw of %u vertices is too large", nv); stat.skipped++; return; }
  settle(&pk);
  u32 pid = pipeline(&pk);
  u32 words = GPU_DRAW_WORDS + 2 + nb + 1;
  u8 *p = rt_gpu_rec_begin(GPU_R_DRAW, 4 * words + pk.block); u32 *w = (u32 *)p;
  u32 head[GPU_DRAW_WORDS] = {pid, GPU_DRAW_INDEXED | GPU_DRAW_INDEX32 | stencil_ref << GPU_DRAW_STENCIL_REF_SHIFT, nl, 1, 0, 0, 0, ib, iat, 1, 1 + nb, pk.block};
  memcpy(w, head, sizeof head);
  u32 k = GPU_DRAW_WORDS;
  w[k++] = vb; w[k++] = at;
  w[k++] = 0; for (u32 i = 0; i < nb; i++) w[k++] = bind[i];
  memcpy(p + 4 * k, block, pk.block);
  rt_gpu_rec_end_quiet();
  stat.draws++; stat.vertices += nv;
}

// glDrawArrays / glDrawElements: the vertices between the least and greatest index, packed: as a vertex program's
// attributes when one is on, else as the fixed-function vertex
static void draw_arrays_range(u32 mode, u32 lo, u32 hi, const u32 *idx, u32 n) {
  GlProgram *glsl = gl_program_ready();
  Prog *vp = gl.vp_on && !glsl ? prog_of(gl.vp_bound, 0) : 0;
  if (vp && !vp->ok) { stat.skipped++; return; }
  if (!(gl.vertex.on && (gl.vertex.ptr || gl.vertex.buffer)) && !((vp && gl.attrib[0].on) || glsl)) { UNSURE_ONCE("OpenGL: a draw without a vertex array"); return; }
  u32 nv = hi - lo + 1;
  u32 *rel = malloc(4 * n); for (u32 i = 0; i < n; i++) rel[i] = idx[i] - lo;
  if (vp || glsl) {
    u32 mask = vp ? vp->info.attribs : glsl->info.attribs ? glsl->info.attribs : 1;
    float *v = pack_attribs(mask, lo, nv, glsl ? &glsl->info : 0);
    draw(mode, v, 16 * (u32)__builtin_popcount(mask), nv, rel, n, 0, vp, glsl); free(v);
  } else {
    GlVertex *v = malloc(nv * sizeof *v);
    fetch(v, lo, nv);
    draw(mode, v, sizeof *v, nv, rel, n, 0, 0, 0); free(v);
  }
  free(rel);
}
IMP(opengl32, glDrawArrays) { // (mode, first, count)
  if (gl_negative((u32)ARG(2))) return;
  u32 first = (u32)ARG(1), n = (u32)ARG(2); if (!n) return;
  u32 *ix = malloc(4 * n); for (u32 i = 0; i < n; i++) ix[i] = first + i;
  draw_arrays_range((u32)ARG(0), first, first + n - 1, ix, n); free(ix);
}
IMP(opengl32, glDrawElements) { // (mode, count, type, indices)
  if (gl_negative((u32)ARG(1))) return;
  u32 n = (u32)ARG(1), type = (u32)ARG(2), size = type_size(type); if (!n) return;
  const u8 *p = bytes_at(gl.element_buffer, ARG(3), 0); Buf *eb = gl.element_buffer ? buf_of(gl.element_buffer, 0) : 0;
  if (gl.element_buffer && (!eb || !eb->data || ARG(3) + (u64)n * size > eb->size)) { UNSURE_ONCE("OpenGL: a draw's indices reach past their buffer"); return; }
  u32 *ix = malloc(4 * n), lo = ~0u, hi = 0;
  // (a loop for each type: a copy whose size the compiler does not know is a memory.copy for each index, seven times as slow)
#define READ_INDICES(T) for (u32 i = 0; i < n; i++) { T v; memcpy(&v, p + sizeof v * i, sizeof v); ix[i] = v; if (v < lo) lo = v; if (v > hi) hi = v; }
  if (size == 2) READ_INDICES(u16) else if (size == 1) READ_INDICES(u8) else READ_INDICES(u32)
  draw_arrays_range((u32)ARG(0), lo, hi, ix, n); free(ix);
}
// What a vertex of glBegin does not keep of its own (GlVertex), as it was at the first one: a GLSL program reads it.
// `changed`: a later vertex had it otherwise; 1 the normal, 2 the coordinates of units 2 and on, 4 a generic attribute
static struct { float normal[3], tex[UNITS][4], attrib[ATTRIBS][4]; u32 changed; } begun;
static void begun_rest(void) {
  if (!gl_program_in_use()) return;
  if (!gl.imm_count) { memcpy(begun.normal, gl.normal, sizeof begun.normal); memcpy(begun.tex, gl.tex, sizeof begun.tex); memcpy(begun.attrib, gl.attrib_now, sizeof begun.attrib); begun.changed = 0; return; }
  if (memcmp(begun.normal, gl.normal, sizeof begun.normal)) begun.changed |= 1;
  if (memcmp(begun.tex[2], gl.tex[2], sizeof begun.tex - 2 * sizeof *begun.tex)) begun.changed |= 2;
  if (memcmp(begun.attrib[1], gl.attrib_now[1], sizeof begun.attrib - sizeof *begun.attrib)) begun.changed |= 4;   // (attribute 0 is the vertex)
}
IMP(opengl32, glArrayElement) { // inside glBegin: one vertex from the arrays
  if (!gl.in_begin || !gl.vertex.on) return;
  begun_rest();
  if (gl_program_in_use()) {
    int more = gl.normal_array.on; for (int i = 2; i < UNITS; i++) more |= gl.tex_array[i].on; for (int i = 0; i < ATTRIBS; i++) more |= gl.attrib[i].on;
    if (more) UNSURE_ONCE("OpenGL: glArrayElement with a GLSL program and an array of normals, of a unit past 1 or of an attribute (not read)");
  }
  if (gl.imm_count == gl.imm_cap) { gl.imm_cap = gl.imm_cap ? 2 * gl.imm_cap : 1024; gl.imm = realloc(gl.imm, gl.imm_cap * sizeof *gl.imm); }
  fetch(&gl.imm[gl.imm_count++], (u32)ARG(0), 1);
}
IMP(opengl32, glLockArraysEXT) {}
IMP(opengl32, glUnlockArraysEXT) {}

// ---- glBegin / glEnd ----
IMP(opengl32, glBegin) { gl.in_begin = 1; gl.begin_mode = (u32)ARG(0); gl.imm_count = 0; }
static void vertex4(float x, float y, float z, float w) {
  if (!gl.in_begin) return;
  begun_rest();
  if (gl.imm_count == gl.imm_cap) { gl.imm_cap = gl.imm_cap ? 2 * gl.imm_cap : 1024; gl.imm = realloc(gl.imm, gl.imm_cap * sizeof *gl.imm); }
  GlVertex *v = &gl.imm[gl.imm_count++];
  v->pos[0] = x; v->pos[1] = y; v->pos[2] = z; v->pos[3] = w;
  for (int k = 0; k < 4; k++) v->color[k] = to_byte(gl.color[k]);
  memcpy(v->tex0, gl.tex[0], 16); memcpy(v->tex1, gl.tex[1], 16);
  if (!gl_program_in_use()) for (int u = 0; u < GL_FFP_UNITS; u++) if (gl.texgen[u].on) texgen(u, u ? v->tex1 : v->tex0, v->pos);
}
// The vertices of glBegin for a GLSL program: as arrays of what each has of its own, the position, the colour and the
// coordinates of units 0 and 1. The normal, the other units' and the program's own attributes are the first vertex's
static void begun_arrays(const GlProgram *glsl, const u32 *ix) {
  for (int i = 0; i < glsl->info.attributes.count; i++) {
    const GlGlslVar *v = &glsl->info.attributes.v[i]; u32 kind = v->fixed == GLSL_FIXED_NORMAL ? 1 : v->fixed >= GLSL_FIXED_TEXCOORD + 2 ? 2 : !v->fixed && v->at ? 4 : 0;
    if (begun.changed & kind) UNSURE_ONCE("OpenGL: glBegin with a GLSL program that reads %s: its value at the first vertex is every vertex's", v->name);
  }
  float now_normal[3], now_tex[UNITS][4], now_attrib[ATTRIBS][4];
  memcpy(now_normal, gl.normal, sizeof now_normal); memcpy(now_tex, gl.tex, sizeof now_tex); memcpy(now_attrib, gl.attrib_now, sizeof now_attrib);
  memcpy(gl.normal, begun.normal, sizeof now_normal); memcpy(gl.tex, begun.tex, sizeof now_tex); memcpy(gl.attrib_now, begun.attrib, sizeof now_attrib);
  Array vertex = gl.vertex, color = gl.color_array, normal = gl.normal_array, tex[UNITS], attrib[ATTRIBS]; memcpy(tex, gl.tex_array, sizeof tex); memcpy(attrib, gl.attrib, sizeof attrib);
  u32 at = (u32)(uptr)gl.imm;
#define BEGUN(member, n, t) (Array){.size = n, .type = t, .stride = sizeof(GlVertex), .ptr = at + (u32)offsetof(GlVertex, member), .on = 1}
  gl.normal_array.on = 0; for (int i = 0; i < UNITS; i++) gl.tex_array[i].on = 0; for (int i = 0; i < ATTRIBS; i++) gl.attrib[i].on = 0;
  gl.vertex = BEGUN(pos, 4, GL_FLOAT); gl.color_array = BEGUN(color, 4, GL_UNSIGNED_BYTE); gl.tex_array[0] = BEGUN(tex0, 4, GL_FLOAT); gl.tex_array[1] = BEGUN(tex1, 4, GL_FLOAT);
#undef BEGUN
  draw_arrays_range(gl.begin_mode, 0, gl.imm_count - 1, ix, gl.imm_count);
  gl.vertex = vertex; gl.color_array = color; gl.normal_array = normal; memcpy(gl.tex_array, tex, sizeof tex); memcpy(gl.attrib, attrib, sizeof attrib);
  memcpy(gl.normal, now_normal, sizeof now_normal); memcpy(gl.tex, now_tex, sizeof now_tex); memcpy(gl.attrib_now, now_attrib, sizeof now_attrib);
}
IMP(opengl32, glEnd) {
  gl.in_begin = 0; if (!gl.imm_count) return;
  u32 *ix = malloc(4 * gl.imm_count); for (u32 i = 0; i < gl.imm_count; i++) ix[i] = i;
  const GlProgram *glsl = gl_program_ready();
  if (glsl) { begun_arrays(glsl, ix); free(ix); return; }
  if (gl.vp_on) UNSURE_ONCE("OpenGL: glBegin with a vertex program on (drawn by the fixed-function stage)");
  draw(gl.begin_mode, gl.imm, sizeof *gl.imm, gl.imm_count, ix, gl.imm_count, 0, 0, 0); free(ix);
}
IMP(opengl32, glVertex2f) { vertex4(argf(c, 0), argf(c, 1), 0, 1); }
IMP(opengl32, glVertex2i) { vertex4((float)(s32)ARG(0), (float)(s32)ARG(1), 0, 1); }
IMP(opengl32, glVertex2s) { vertex4((float)(s16)ARG(0), (float)(s16)ARG(1), 0, 1); }
IMP(opengl32, glVertex2d) { vertex4((float)argd(c, 0), (float)argd(c, 2), 0, 1); }
IMP(opengl32, glVertex2fv) { u64 p = ARG(0); vertex4(f32_of(M32(p)), f32_of(M32(p + 4)), 0, 1); }
IMP(opengl32, glVertex2iv) { u64 p = ARG(0); vertex4((float)(s32)M32(p), (float)(s32)M32(p + 4), 0, 1); }
IMP(opengl32, glVertex3f) { vertex4(argf(c, 0), argf(c, 1), argf(c, 2), 1); }
IMP(opengl32, glVertex3i) { vertex4((float)(s32)ARG(0), (float)(s32)ARG(1), (float)(s32)ARG(2), 1); }
IMP(opengl32, glVertex3d) { vertex4((float)argd(c, 0), (float)argd(c, 2), (float)argd(c, 4), 1); }
IMP(opengl32, glVertex3fv) { u64 p = ARG(0); vertex4(f32_of(M32(p)), f32_of(M32(p + 4)), f32_of(M32(p + 8)), 1); }
IMP(opengl32, glVertex3dv) { u64 p = ARG(0); double d[3]; memcpy(d, (void *)GP(p), 24); vertex4((float)d[0], (float)d[1], (float)d[2], 1); }
IMP(opengl32, glVertex4f) { vertex4(argf(c, 0), argf(c, 1), argf(c, 2), argf(c, 3)); }
IMP(opengl32, glVertex4fv) { u64 p = ARG(0); vertex4(f32_of(M32(p)), f32_of(M32(p + 4)), f32_of(M32(p + 8)), f32_of(M32(p + 12))); }
static void color4(float r, float g, float b, float a) { gl.color[0] = r; gl.color[1] = g; gl.color[2] = b; gl.color[3] = a; }
IMP(opengl32, glColor3f) { color4(argf(c, 0), argf(c, 1), argf(c, 2), 1); }
IMP(opengl32, glColor4f) { color4(argf(c, 0), argf(c, 1), argf(c, 2), argf(c, 3)); }
IMP(opengl32, glColor3fv) { u64 p = ARG(0); color4(f32_of(M32(p)), f32_of(M32(p + 4)), f32_of(M32(p + 8)), 1); }
IMP(opengl32, glColor4fv) { u64 p = ARG(0); color4(f32_of(M32(p)), f32_of(M32(p + 4)), f32_of(M32(p + 8)), f32_of(M32(p + 12))); }
IMP(opengl32, glColor3ub) { color4((u8)ARG(0) / 255.0f, (u8)ARG(1) / 255.0f, (u8)ARG(2) / 255.0f, 1); }
IMP(opengl32, glColor4ub) { color4((u8)ARG(0) / 255.0f, (u8)ARG(1) / 255.0f, (u8)ARG(2) / 255.0f, (u8)ARG(3) / 255.0f); }
IMP(opengl32, glColor3ubv) { u64 p = ARG(0); color4(M8(p) / 255.0f, M8(p + 1) / 255.0f, M8(p + 2) / 255.0f, 1); }
IMP(opengl32, glColor4ubv) { u64 p = ARG(0); color4(M8(p) / 255.0f, M8(p + 1) / 255.0f, M8(p + 2) / 255.0f, M8(p + 3) / 255.0f); }
IMP(opengl32, glColor3d) { color4((float)argd(c, 0), (float)argd(c, 2), (float)argd(c, 4), 1); }
IMP(opengl32, glColor4d) { color4((float)argd(c, 0), (float)argd(c, 2), (float)argd(c, 4), (float)argd(c, 6)); }
static void texcoord(int unit, float s, float t) { gl.tex[unit][0] = s; gl.tex[unit][1] = t; gl.tex[unit][2] = 0; gl.tex[unit][3] = 1; }
IMP(opengl32, glTexCoord2f) { texcoord(0, argf(c, 0), argf(c, 1)); }
IMP(opengl32, glTexCoord2d) { texcoord(0, (float)argd(c, 0), (float)argd(c, 2)); }
IMP(opengl32, glTexCoord2fv) { u64 p = ARG(0); texcoord(0, f32_of(M32(p)), f32_of(M32(p + 4))); }
IMP(opengl32, glTexCoord3f) { texcoord(0, argf(c, 0), argf(c, 1)); gl.tex[0][2] = argf(c, 2); }
IMP(opengl32, glTexCoord3fv) { u64 p = ARG(0); texcoord(0, f32_of(M32(p)), f32_of(M32(p + 4))); gl.tex[0][2] = f32_of(M32(p + 8)); }
IMP(opengl32, glTexCoord2i) { texcoord(0, (float)(s32)ARG(0), (float)(s32)ARG(1)); }
IMP(opengl32, glMultiTexCoord2fARB) { u32 t = (u32)ARG(0) - GL_TEXTURE0; if (t < UNITS) texcoord((int)t, argf(c, 1), argf(c, 2)); }
IMP(opengl32, glMultiTexCoord2fvARB) { u32 t = (u32)ARG(0) - GL_TEXTURE0; u64 p = ARG(1); if (t < UNITS) texcoord((int)t, f32_of(M32(p)), f32_of(M32(p + 4))); }
IMP(opengl32, glNormal3f) { gl.normal[0] = argf(c, 0); gl.normal[1] = argf(c, 1); gl.normal[2] = argf(c, 2); }
IMP(opengl32, glNormal3fv) { u64 p = ARG(0); gl.normal[0] = f32_of(M32(p)); gl.normal[1] = f32_of(M32(p + 4)); gl.normal[2] = f32_of(M32(p + 8)); }

// ---- arrays ----
static void set_array(Array *a, u32 size, u32 type, u32 stride, u32 ptr) { a->size = size; a->type = type; a->stride = stride; a->ptr = ptr; a->buffer = gl.array_buffer; }
IMP(opengl32, glVertexPointer) { set_array(&gl.vertex, (u32)ARG(0), (u32)ARG(1), (u32)ARG(2), (u32)ARG(3)); }
IMP(opengl32, glColorPointer) { set_array(&gl.color_array, (u32)ARG(0), (u32)ARG(1), (u32)ARG(2), (u32)ARG(3)); }
IMP(opengl32, glNormalPointer) { set_array(&gl.normal_array, 3, (u32)ARG(0), (u32)ARG(1), (u32)ARG(2)); }
IMP(opengl32, glTexCoordPointer) { set_array(&gl.tex_array[gl.client_active], (u32)ARG(0), (u32)ARG(1), (u32)ARG(2), (u32)ARG(3)); }
static Array *client_array(u32 cap) {
  switch (cap) { case GL_VERTEX_ARRAY: return &gl.vertex; case GL_COLOR_ARRAY: return &gl.color_array; case GL_NORMAL_ARRAY: return &gl.normal_array;
                 case GL_TEXTURE_COORD_ARRAY: return &gl.tex_array[gl.client_active]; default: return 0; }
}
IMP(opengl32, glEnableClientState) { Array *a = client_array((u32)ARG(0)); if (a) a->on = 1; else UNSURE_ONCE("OpenGL: client state 0x%x", (u32)ARG(0)); }
IMP(opengl32, glDisableClientState) { Array *a = client_array((u32)ARG(0)); if (a) a->on = 0; }
IMP(opengl32, glClientActiveTextureARB) { u32 t = (u32)ARG(0) - GL_TEXTURE0; if (t < UNITS) gl.client_active = t; else UNSURE_ONCE("OpenGL: texture unit %u", t); }
IMP(opengl32, glActiveTextureARB) { u32 t = (u32)ARG(0) - GL_TEXTURE0; if (t < UNITS) gl.active = t; else UNSURE_ONCE("OpenGL: texture unit %u", t); }
// a vertex program's generic attributes: (index, size, type, normalized, stride, pointer)
IMP(opengl32, glVertexAttribPointerARB) { u32 i = (u32)ARG(0); if (i >= ATTRIBS) { gl.error = 0x501; return; } set_array(&gl.attrib[i], (u32)ARG(1), (u32)ARG(2), (u32)ARG(4), (u32)ARG(5)); gl.attrib[i].normalized = (u8)ARG(3) != 0; }
IMP(opengl32, glEnableVertexAttribArrayARB) { u32 i = (u32)ARG(0); if (i < ATTRIBS) gl.attrib[i].on = 1; else gl.error = 0x501; }
IMP(opengl32, glDisableVertexAttribArrayARB) { u32 i = (u32)ARG(0); if (i < ATTRIBS) gl.attrib[i].on = 0; else gl.error = 0x501; }

// ---- enables ----
static int *flag(u32 cap) {
  switch (cap) {
  case GL_TEXTURE_2D: return &gl.tex2d[gl.active]; case GL_TEXTURE_CUBE_MAP: return &gl.texcube[gl.active];
  case GL_VERTEX_PROGRAM: return &gl.vp_on; case GL_FRAGMENT_PROGRAM: return &gl.fp_on; case GL_BLEND: return &gl.blend; case GL_DEPTH_TEST: return &gl.depth_test; case GL_CULL_FACE: return &gl.cull;
  case GL_ALPHA_TEST: return &gl.alpha_test; case GL_FOG: return &gl.fog; case GL_SCISSOR_TEST: return &gl.scissor; case GL_POLYGON_OFFSET_FILL: return &gl.offset_fill;
  case GL_CLIP_PLANE0: return &gl.clip0; case GL_STENCIL_TEST: return &gl.stencil; case 0x8910: return &gl.stencil_two_side; case GL_LIGHTING: return &gl.lighting;
  default: return 0;
  }
}
static void enable(u32 cap, int on) {
  int *f = flag(cap);
  if (f) { *f = on; return; }
  if (cap >= GL_TEXTURE_GEN_S && cap < GL_TEXTURE_GEN_S + 4) { u8 bit = (u8)(1u << (cap - GL_TEXTURE_GEN_S)); if (on) gl.texgen[gl.active].on |= bit; else gl.texgen[gl.active].on &= (u8)~bit; return; }
  if (cap == 0x806F || cap == 0x0DE0) return;   // GL_TEXTURE_3D, GL_TEXTURE_1D: no such textures here
  // dithering, smooth lines and points, normalizing, colour material, lights...: of no consequence while lighting is off
  if (cap == 0x0BD0 || cap == 0x0B20 || cap == 0x0B10 || cap == 0x0BA1 || cap == 0x0B57 || (cap >= 0x4000 && cap < 0x4008) || cap == 0x0DE0 || cap == 0x8037 + 1 || cap == 0x2A02 || cap == 0x2A01) return;
  if (on) UNSURE_ONCE("OpenGL: glEnable 0x%x", cap);
}
IMP(opengl32, glEnable) { enable((u32)ARG(0), 1); }
IMP(opengl32, glDisable) { enable((u32)ARG(0), 0); }
IMP(opengl32, glIsEnabled) { u32 cap = (u32)ARG(0), k = cap - GL_TEXTURE_GEN_S; int *f = flag(cap); Array *a = client_array(cap); RET(f ? *f != 0 : a ? a->on != 0 : k < 4 ? gl.texgen[gl.active].on >> k & 1 : 0); }

// ---- per-fragment state ----
IMP(opengl32, glBlendFunc) { gl.src = gl.src_a = (u32)ARG(0); gl.dst = gl.dst_a = (u32)ARG(1); }
IMP(opengl32, glBlendFuncSeparate) { gl.src = (u32)ARG(0); gl.dst = (u32)ARG(1); gl.src_a = (u32)ARG(2); gl.dst_a = (u32)ARG(3); }   // (for the colour, for alpha)
static int equation(u32 e) { if (e == 0x8006 || e == 0x8007 || e == 0x8008 || e == 0x800A || e == 0x800B) return 1; gl.error = 0x500; return 0; }   // GL_FUNC_ADD, GL_MIN, GL_MAX, GL_FUNC_SUBTRACT, GL_FUNC_REVERSE_SUBTRACT
IMP(opengl32, glBlendEquation) { if (equation((u32)ARG(0))) gl.equation = gl.equation_a = (u32)ARG(0); }
IMP(opengl32, glBlendEquationSeparate) { if (equation((u32)ARG(0)) && equation((u32)ARG(1))) { gl.equation = (u32)ARG(0); gl.equation_a = (u32)ARG(1); } }
IMP(opengl32, glBlendFuncSeparateEXT) { imp_opengl32_glBlendFuncSeparate(c); }
IMP(opengl32, glBlendEquationEXT) { imp_opengl32_glBlendEquation(c); }
IMP(opengl32, glBlendColor) {}   // (a blend factor that reads it is said when it is drawn with: blend_factor)
IMP(opengl32, glDepthFunc) { if ((u32)ARG(0) - GL_NEVER > 7) { gl.error = 0x500; return; } gl.depth_func = (u32)ARG(0); }   // GL_NEVER to GL_ALWAYS
IMP(opengl32, glDepthMask) { gl.depth_mask = (u8)ARG(0) != 0; }
IMP(opengl32, glColorMask) { gl.color_mask = (u8)(((u8)ARG(0) ? 1 : 0) | ((u8)ARG(1) ? 2 : 0) | ((u8)ARG(2) ? 4 : 0) | ((u8)ARG(3) ? 8 : 0)); }
IMP(opengl32, glAlphaFunc) { u32 f = (u32)ARG(0); if (f - GL_NEVER > 7) { gl.error = 0x500; return; } gl.alpha_func = f; gl.alpha_ref = argf(c, 1); }
IMP(opengl32, glCullFace) { gl.cull_face = (u32)ARG(0); }
IMP(opengl32, glFrontFace) { gl.front_face = (u32)ARG(0); }
IMP(opengl32, glPolygonOffset) { gl.offset_factor = argf(c, 0); gl.offset_units = argf(c, 1); }
IMP(opengl32, glDepthRange) { gl.depth_near = argd(c, 0); gl.depth_far = argd(c, 2); }
IMP(opengl32, glViewport) { gl.vp[0] = (s32)ARG(0); gl.vp[1] = (s32)ARG(1); gl.vp[2] = (s32)ARG(2); gl.vp[3] = (s32)ARG(3); }
IMP(opengl32, glScissor) { gl.sc[0] = (s32)ARG(0); gl.sc[1] = (s32)ARG(1); gl.sc[2] = (s32)ARG(2); gl.sc[3] = (s32)ARG(3); }
IMP(opengl32, glShadeModel) { if ((u32)ARG(0) != 0x1D01) UNSURE_ONCE("OpenGL: flat shading (the colours are interpolated)"); }
IMP(opengl32, glPolygonMode) { if ((u32)ARG(1) != 0x1B02) UNSURE_ONCE("OpenGL: polygon mode 0x%x (drawn filled)", (u32)ARG(1)); }
IMP(opengl32, glLineWidth) {}
IMP(opengl32, glPointSize) {}
IMP(opengl32, glHint) {}
IMP(opengl32, glDrawBuffer) {}   // the back buffer and the front one are the same image here: what is drawn is presented
IMP(opengl32, glReadBuffer) {}
// The stencil test. With GL_EXT_stencil_two_side the calls set the face glActiveStencilFaceEXT chose, and the back
// faces' state is read only while GL_STENCIL_TEST_TWO_SIDE_EXT is on
IMP(opengl32, glStencilFunc) {
  u32 f = (u32)ARG(0); if (f - GL_NEVER > 7) { gl.error = 0x500; return; }
  Stencil *s = &gl.stencil_face[gl.stencil_active]; s->func = f; s->ref = (s32)ARG(1) < 0 ? 0 : (u32)ARG(1) > 255 ? 255 : (u32)ARG(1); s->mask = (u32)ARG(2);
}
IMP(opengl32, glStencilOp) { Stencil *s = &gl.stencil_face[gl.stencil_active]; s->fail = (u32)ARG(0); s->zfail = (u32)ARG(1); s->zpass = (u32)ARG(2); }
IMP(opengl32, glStencilMask) { gl.stencil_face[gl.stencil_active].write = (u32)ARG(0); }
IMP(opengl32, glActiveStencilFaceEXT) { u32 f = (u32)ARG(0); if (f == GL_FRONT || f == GL_BACK) gl.stencil_active = f == GL_BACK; else gl.error = 0x500; }
IMP(opengl32, glClearStencil) { gl.clear_stencil = (u32)ARG(0); }
static void fog_param(u32 p, const float *v) {
  switch (p) {
  case 0x0B65: gl.fog_mode = (u32)v[0]; break;
  case 0x0B62: gl.fog_density = v[0]; break;
  case 0x0B63: gl.fog_start = v[0]; break;
  case 0x0B64: gl.fog_end = v[0]; break;
  case 0x0B66: memcpy(gl.fog_color, v, 16); break;
  case 0x855A: break;   // GL_FOG_DISTANCE_MODE_NV
  default: UNSURE_ONCE("OpenGL: fog parameter 0x%x", p);
  }
}
IMP(opengl32, glFogf) { float v = argf(c, 1); fog_param((u32)ARG(0), &v); }
IMP(opengl32, glFogi) { float v = (float)(s32)ARG(1); fog_param((u32)ARG(0), &v); }
IMP(opengl32, glFogfv) { float v[4]; memcpy(v, (void *)GP(ARG(1)), (u32)ARG(0) == 0x0B66 ? 16 : 4); fog_param((u32)ARG(0), v); }
IMP(opengl32, glFogiv) { float v[4] = {(float)(s32)M32(ARG(1))}; if ((u32)ARG(0) == 0x0B66) for (int i = 0; i < 4; i++) v[i] = (float)((double)(s32)M32(ARG(1) + 4 * i) / 2147483647.0); fog_param((u32)ARG(0), v); }
IMP(opengl32, glClipPlane) { // (plane, double *equation): kept in eye coordinates, through the inverse of the modelview matrix
  if ((u32)ARG(0) != GL_CLIP_PLANE0) { UNSURE_ONCE("OpenGL: clip plane %u", (u32)ARG(0) - GL_CLIP_PLANE0); return; }
  double e[4], inv[16]; memcpy(e, (void *)GP(ARG(1)), 32);
  if (!inverse(inv, top(&gl.modelview))) return;
  for (int j = 0; j < 4; j++) gl.clip_plane[j] = e[0] * inv[4 * j] + e[1] * inv[4 * j + 1] + e[2] * inv[4 * j + 2] + e[3] * inv[4 * j + 3];
}

// ---- matrices ----
IMP(opengl32, glMatrixMode) { gl.matrix_mode = (u32)ARG(0); }
IMP(opengl32, glLoadIdentity) { identity(top(stack())); }
IMP(opengl32, glLoadMatrixf) { memcpy(top(stack()), (void *)GP(ARG(0)), 64); }
IMP(opengl32, glLoadMatrixd) { double d[16]; memcpy(d, (void *)GP(ARG(0)), 128); float *t = top(stack()); for (int i = 0; i < 16; i++) t[i] = (float)d[i]; }
IMP(opengl32, glMultMatrixf) { float m[16]; memcpy(m, (void *)GP(ARG(0)), 64); mult(m); }
IMP(opengl32, glMultMatrixd) { double d[16]; float m[16]; memcpy(d, (void *)GP(ARG(0)), 128); for (int i = 0; i < 16; i++) m[i] = (float)d[i]; mult(m); }
IMP(opengl32, glPushMatrix) { Stack *s = stack(); if (s->depth == 31) { gl.error = 0x503; return; } memcpy(s->m[s->depth + 1], s->m[s->depth], 64); s->depth++; }
IMP(opengl32, glPopMatrix) { Stack *s = stack(); if (!s->depth) { gl.error = 0x504; return; } s->depth--; }
static void ortho(double l, double r, double b, double t, double n, double f) {
  float m[16] = {0}; m[0] = (float)(2 / (r - l)); m[5] = (float)(2 / (t - b)); m[10] = (float)(-2 / (f - n));
  m[12] = (float)(-(r + l) / (r - l)); m[13] = (float)(-(t + b) / (t - b)); m[14] = (float)(-(f + n) / (f - n)); m[15] = 1; mult(m);
}
IMP(opengl32, glOrtho) { ortho(argd(c, 0), argd(c, 2), argd(c, 4), argd(c, 6), argd(c, 8), argd(c, 10)); }
IMP(opengl32, glFrustum) {
  double l = argd(c, 0), r = argd(c, 2), b = argd(c, 4), t = argd(c, 6), n = argd(c, 8), f = argd(c, 10);
  float m[16] = {0}; m[0] = (float)(2 * n / (r - l)); m[5] = (float)(2 * n / (t - b)); m[8] = (float)((r + l) / (r - l)); m[9] = (float)((t + b) / (t - b));
  m[10] = (float)(-(f + n) / (f - n)); m[11] = -1; m[14] = (float)(-2 * f * n / (f - n)); mult(m);
}
static void translate(float x, float y, float z) { float m[16]; identity(m); m[12] = x; m[13] = y; m[14] = z; mult(m); }
static void scale(float x, float y, float z) { float m[16]; identity(m); m[0] = x; m[5] = y; m[10] = z; mult(m); }
static void rotate(float a, float x, float y, float z) {
  float l = sqrtf(x * x + y * y + z * z); if (l == 0) return; x /= l; y /= l; z /= l;
  float r = a * 3.14159265358979f / 180.0f, cs = cosf(r), sn = sinf(r), t = 1 - cs;
  float m[16] = {x * x * t + cs, y * x * t + z * sn, x * z * t - y * sn, 0, x * y * t - z * sn, y * y * t + cs, y * z * t + x * sn, 0,
                 x * z * t + y * sn, y * z * t - x * sn, z * z * t + cs, 0, 0, 0, 0, 1};
  mult(m);
}
IMP(opengl32, glTranslatef) { translate(argf(c, 0), argf(c, 1), argf(c, 2)); }
IMP(opengl32, glTranslated) { translate((float)argd(c, 0), (float)argd(c, 2), (float)argd(c, 4)); }
IMP(opengl32, glScalef) { scale(argf(c, 0), argf(c, 1), argf(c, 2)); }
IMP(opengl32, glScaled) { scale((float)argd(c, 0), (float)argd(c, 2), (float)argd(c, 4)); }
IMP(opengl32, glRotatef) { rotate(argf(c, 0), argf(c, 1), argf(c, 2), argf(c, 3)); }
IMP(opengl32, glRotated) { rotate((float)argd(c, 0), (float)argd(c, 2), (float)argd(c, 4), (float)argd(c, 6)); }

// ---- textures ----
static void let_go(u32 texture, u32 renderbuffer);
IMP(opengl32, glGenTextures) { // names past every one in use
  if (gl_negative((u32)ARG(0))) return;
  static u32 next = 1; u32 n = (u32)ARG(0); u64 out = ARG(1);
  for (u32 i = 0; i < n; i++) { while (tex_of(next, 0)) next++; tex_of(next, 1); M32(out + 4ull * i) = next++; }
}
IMP(opengl32, glDeleteTextures) {
  if (gl_negative((u32)ARG(0))) return;
  u32 n = (u32)ARG(0); u64 p = ARG(1);
  for (u32 i = 0; i < n; i++) { u32 name = M32(p + 4ull * i); Tex *t = name ? tex_of(name, 0) : 0; if (!t) continue; let_go(name, 0); destroy(t->gpu); free(t); texs[name] = 0;
    for (int u = 0; u < UNITS; u++) { if (gl.bound[u] == name) gl.bound[u] = 0; if (gl.bound_cube[u] == name) gl.bound_cube[u] = 0; } }
}
IMP(opengl32, glBindTexture) {
  u32 target = (u32)ARG(0), name = (u32)ARG(1);
  if (target == 0x806F) return;   // GL_TEXTURE_3D: an app unbinds it with the others
  if (target != GL_TEXTURE_2D && target != GL_TEXTURE_CUBE_MAP) { UNSURE_ONCE("OpenGL: texture target 0x%x", target); return; }
  if (target == GL_TEXTURE_2D) gl.bound[gl.active] = name; else gl.bound_cube[gl.active] = name;
  if (name) { Tex *t = tex_of(name, 1); if (t && !t->gpu) t->cube = target == GL_TEXTURE_CUBE_MAP; }
}
// the texture a target names on the active unit (a cube map's faces name the cube map)
static Tex *target_texture(u32 target, int make) {
  int cube = target == GL_TEXTURE_CUBE_MAP || (target >= GL_CUBE_FACE0 && target < GL_CUBE_FACE0 + 6);
  if (!cube && target != GL_TEXTURE_2D) return 0;
  u32 name = cube ? gl.bound_cube[gl.active] : gl.bound[gl.active]; Tex *t = name ? tex_of(name, make) : &unnamed[cube];
  if (t && !t->gpu) t->cube = (u8)cube;
  return t;
}
IMP(opengl32, glIsTexture) { RET(ARG(0) && tex_of((u32)ARG(0), 0) != 0); }
IMP(opengl32, glPrioritizeTextures) {}
IMP(opengl32, glAreTexturesResident) { u32 n = (u32)ARG(0); for (u32 i = 0; i < n; i++) M8(ARG(2) + i) = 1; RET(1); }
static void tex_param(u32 target, u32 p, float v) {
  Tex *t = target_texture(target, 1); if (!t) return;
  t->samp = 0;
  switch (p) {
  case 0x2801: t->min = (u32)v; break; case 0x2800: t->mag = (u32)v; break;
  case 0x2802: t->wrap_s = (u32)v; break; case 0x2803: t->wrap_t = (u32)v; break;
  case 0x84FE: t->aniso = v; break;   // GL_TEXTURE_MAX_ANISOTROPY_EXT
  case 0x813D: t->most = v < 0 ? 0 : (u32)v; break;   // GL_TEXTURE_MAX_LEVEL
  case 0x813C: if (v) UNSURE_ONCE("OpenGL: GL_TEXTURE_BASE_LEVEL %g is not done", v); break;
  case 0x8191: t->makes = v != 0; break;   // GL_GENERATE_MIPMAP
  case 0x813A: t->min_lod = v; if (v > 0) UNSURE_ONCE("OpenGL: GL_TEXTURE_MIN_LOD %g is not done", v); break;
  case 0x813B: t->max_lod = v; if (v > 0 && v < 32 && v != (float)(u32)v) UNSURE_ONCE("OpenGL: GL_TEXTURE_MAX_LOD %g is taken as %u", v, (u32)v); break;
  case 0x884B: case 0x884C: case 0x884D: break;   // GL_DEPTH_TEXTURE_MODE, GL_TEXTURE_COMPARE_MODE, _FUNC: how a depth texture is read, which is said where one is (complete)
  case 0x8501: case 0x1004: case 0x8072: case 0x8066: break;   // level of detail bias, border colour, wrap r, priority: not used
  default: UNSURE_ONCE("OpenGL: texture parameter 0x%x", p);
  }
}
IMP(opengl32, glTexParameterf) { tex_param((u32)ARG(0), (u32)ARG(1), argf(c, 2)); }
IMP(opengl32, glTexParameteri) { tex_param((u32)ARG(0), (u32)ARG(1), (float)(s32)ARG(2)); }
IMP(opengl32, glTexParameterfv) { tex_param((u32)ARG(0), (u32)ARG(1), f32_of(M32(ARG(2)))); }
IMP(opengl32, glTexParameteriv) { tex_param((u32)ARG(0), (u32)ARG(1), (float)(s32)M32(ARG(2))); }
static float tex_param_value(u32 target, u32 p) {
  const Tex *t = target_texture(target, 1); if (!t) { gl.error = 0x500; return 0; }
  switch (p) { case 0x2801: return (float)t->min; case 0x2800: return (float)t->mag; case 0x2802: return (float)t->wrap_s; case 0x2803: return (float)t->wrap_t; case 0x84FE: return t->aniso > 1 ? t->aniso : 1; case 0x813D: return (float)t->most; case 0x813A: return t->min_lod; case 0x813B: return t->max_lod;
               case 0x813C: return 0; case 0x8191: return t->makes; case 0x8066: return 1; default: gl.error = 0x500; return 0; }   // GL_TEXTURE_BASE_LEVEL, GL_GENERATE_MIPMAP; GL_TEXTURE_PRIORITY
}
IMP(opengl32, glGetTexParameterfv) { M32(ARG(2)) = bits_of(tex_param_value((u32)ARG(0), (u32)ARG(1))); }
IMP(opengl32, glGetTexParameteriv) { M32(ARG(2)) = (u32)(s32)tex_param_value((u32)ARG(0), (u32)ARG(1)); }
// The values a parameter of the texture environment takes (GL_ARB_texture_env_combine, _dot3). Another one, such as
// those of extensions not offered (GL_COMBINE4_NV, GL_MODULATE_ADD_ATI, another unit's texture as a source), is an
// error and changes nothing
static int env_takes(u32 p, u32 n) {
  if (p == 0x2200) return n == 0x2100 || n == 0x2101 || n == GL_BLEND || n == 0x1E01 || n == 0x0104 || n == GL_COMBINE;
  if (p == 0x8571 || p == 0x8572) return n == 0x1E01 || n == 0x2100 || n == 0x0104 || n == 0x8574 || n == 0x8575 || n == 0x84E7 || (p == 0x8571 && (n == 0x86AE || n == 0x86AF));   // (alpha has no dot products)
  if ((p >= 0x8580 && p <= 0x8582) || (p >= 0x8588 && p <= 0x858A)) return n == 0x1702 || (n >= 0x8576 && n <= 0x8578);
  if (p >= 0x8590 && p <= 0x8592) return n >= 0x0300 && n <= 0x0303;
  if (p >= 0x8598 && p <= 0x859A) return n == 0x0302 || n == 0x0303;
  return 1;
}
static void tex_env(u32 target, u32 p, const float *v) {
  Combine *m = &gl.combine[gl.active]; u32 n = (u32)v[0];
  if (target == 0x8500) return;   // GL_TEXTURE_FILTER_CONTROL: the level of detail bias is not used
  int scale = p == 0x8573 || p == 0x0D1C;
  if (scale ? v[0] != 1 && v[0] != 2 && v[0] != 4 : !env_takes(p, n)) { gl.error = scale ? 0x501 : 0x500; UNSURE_ONCE("OpenGL: texture environment parameter 0x%x = 0x%x (%g)", p, n, v[0]); return; }
  if (p == 0x2200) gl.env[gl.active] = n;
  else if (p == 0x2201) memcpy(gl.env_color[gl.active], v, 16);
  else if (p == 0x8571) m->mode_rgb = n; else if (p == 0x8572) m->mode_a = n;                       // GL_COMBINE_RGB, _ALPHA
  else if (p >= 0x8580 && p <= 0x8582) m->src_rgb[p - 0x8580] = n; else if (p >= 0x8588 && p <= 0x858A) m->src_a[p - 0x8588] = n;   // GL_SOURCE0_RGB.., _ALPHA..
  else if (p >= 0x8590 && p <= 0x8592) m->op_rgb[p - 0x8590] = n; else if (p >= 0x8598 && p <= 0x859A) m->op_a[p - 0x8598] = n;     // GL_OPERAND0_RGB.., _ALPHA..
  else if (p == 0x8573) m->scale_rgb = v[0]; else if (p == 0x0D1C) m->scale_a = v[0];              // GL_RGB_SCALE, GL_ALPHA_SCALE
  else UNSURE_ONCE("OpenGL: texture environment parameter 0x%x", p);
}
IMP(opengl32, glTexEnvf) { float v[4] = {argf(c, 2)}; tex_env((u32)ARG(0), (u32)ARG(1), v); }
IMP(opengl32, glTexEnvi) { float v[4] = {(float)(s32)ARG(2)}; tex_env((u32)ARG(0), (u32)ARG(1), v); }
IMP(opengl32, glTexEnvfv) { float v[4]; memcpy(v, (void *)GP(ARG(2)), (u32)ARG(1) == 0x2201 ? 16 : 4); tex_env((u32)ARG(0), (u32)ARG(1), v); }
IMP(opengl32, glTexEnviv) { float v[4] = {(float)(s32)M32(ARG(2))}; tex_env((u32)ARG(0), (u32)ARG(1), v); }
// Texture coordinate generation: (coordinate GL_S.., GL_TEXTURE_GEN_MODE or a plane, value). An eye plane is kept as
// the plane times the inverse of the modelview matrix of the moment (OpenGL 1.3, 2.10.4)
static void tex_gen(u32 coord, u32 p, const float *v) {
  TexGen *g = &gl.texgen[gl.active]; u32 k = coord - 0x2000;
  if (k > 3) { gl.error = 0x500; return; }
  if (p == 0x2500) g->mode[k] = (u32)v[0];
  else if (p == 0x2501) memcpy(g->object[k], v, 16);
  else if (p == 0x2502) {
    double inv[16]; if (!inverse(inv, top(&gl.modelview))) return;
    for (int j = 0; j < 4; j++) g->eye[k][j] = (float)(v[0] * inv[4 * j] + v[1] * inv[4 * j + 1] + v[2] * inv[4 * j + 2] + v[3] * inv[4 * j + 3]);
  }
  else gl.error = 0x500;
}
IMP(opengl32, glTexGenf) { float v[4] = {argf(c, 2)}; tex_gen((u32)ARG(0), (u32)ARG(1), v); }
IMP(opengl32, glTexGeni) { float v[4] = {(float)(s32)ARG(2)}; tex_gen((u32)ARG(0), (u32)ARG(1), v); }
IMP(opengl32, glTexGend) { float v[4] = {(float)argd(c, 2)}; tex_gen((u32)ARG(0), (u32)ARG(1), v); }
IMP(opengl32, glTexGenfv) { float v[4] = {0}; memcpy(v, (void *)GP(ARG(2)), (u32)ARG(1) == 0x2500 ? 4 : 16); tex_gen((u32)ARG(0), (u32)ARG(1), v); }
IMP(opengl32, glTexGeniv) { float v[4]; for (int i = 0; i < 4; i++) v[i] = (float)(s32)M32(ARG(2) + 4 * ((u32)ARG(1) == 0x2500 ? 0 : i)); tex_gen((u32)ARG(0), (u32)ARG(1), v); }
IMP(opengl32, glTexGendv) { double d[4] = {0}; float v[4]; memcpy(d, (void *)GP(ARG(2)), (u32)ARG(1) == 0x2500 ? 8 : 32); for (int i = 0; i < 4; i++) v[i] = (float)d[i]; tex_gen((u32)ARG(0), (u32)ARG(1), v); }
static void pixel_store(u32 name, s32 v) {
  if (v < 0) { gl.error = 0x501; return; }   // GL_INVALID_VALUE
  switch (name) { case 0x0CF5: gl.unpack_alignment = (u32)v; break; case 0x0D05: gl.pack_alignment = (u32)v; break; case 0x0CF2: gl.unpack_row_length = (u32)v; break; case 0x0D02: gl.pack_row_length = (u32)v; break;
                  default: if (v) UNSURE_ONCE("OpenGL: pixel store 0x%x = %d", name, v); }
}
IMP(opengl32, glPixelStorei) { pixel_store((u32)ARG(0), (s32)ARG(1)); }
IMP(opengl32, glPixelStoref) { pixel_store((u32)ARG(0), (s32)argf(c, 1)); }
// the base format an internal format names
static int base_of(u32 internal) {
  switch (internal) {
  case 3: case GL_RGB: case 0x804F: case 0x8050: case 0x8051: case 0x8052: case 0x8053: case 0x8054: case 0x2A10: case GL_LUMINANCE: case 1:
  case 0x803F: case 0x8040: case 0x8041: case 0x8042: case 0x83F0: case 0x84ED: case 0x84EA: return GL_BASE_RGB;   // RGB, R3_G3_B2, RGB4..16, LUMINANCE4..16, S3TC DXT1, COMPRESSED_RGB, _LUMINANCE
  case 4: case GL_RGBA: case 0x8055: case 0x8056: case 0x8057: case 0x8058: case 0x8059: case 0x805A: case 0x805B: case 2: case GL_LUMINANCE_ALPHA:
  case 0x8043: case 0x8044: case 0x8045: case 0x8046: case 0x8047: case 0x8048: case 0x8049: case 0x804A: case 0x804B: case 0x804C: case 0x804D: case 0x804E:
  case 0x83F1: case 0x83F2: case 0x83F3: case 0x84EE: case 0x84EB: case 0x84EC: case GL_BGRA: return GL_BASE_RGBA;   // RGBA2..16, LUMINANCE_ALPHA*, INTENSITY*, S3TC, COMPRESSED_RGBA, _LUMINANCE_ALPHA, _INTENSITY
  case GL_ALPHA: case 0x803B: case 0x803C: case 0x803D: case 0x803E: case 0x84E9: return GL_BASE_ALPHA;
  default: return -1;
  }
}
// a texel as one 16-bit number: the bits of its components, the first in the highest ones, or in the lowest for the
// _REV types; 0 for any other type. Of three components with GL_RGB, of four with GL_RGBA and GL_BGRA
static const u8 *short_bits(u32 format, u32 type, int *reversed) {
  static const u8 bits[3][4] = {{5, 6, 5, 0}, {4, 4, 4, 4}, {5, 5, 5, 1}}; int k;
  switch (type) {   // GL_UNSIGNED_SHORT_5_6_5, _4_4_4_4, _5_5_5_1, then _5_6_5_REV, _4_4_4_4_REV, _1_5_5_5_REV
  case 0x8363: case 0x8033: case 0x8034: *reversed = 0; k = type == 0x8363 ? 0 : type == 0x8033 ? 1 : 2; break;
  case 0x8364: case 0x8365: case 0x8366: *reversed = 1; k = (int)(type - 0x8364); break;
  default: return 0;
  }
  return (k ? format == GL_RGBA || format == GL_BGRA : format == GL_RGB) ? bits[k] : 0;
}
// Where an app's pixels are, `bytes` of them: at `p`, or that far into the buffer object `name` (GL_PIXEL_UNPACK_BUFFER's,
// GL_PIXEL_PACK_BUFFER's) when one is bound. 0: nowhere, or past the buffer's end or in one that is mapped
// (GL_INVALID_OPERATION)
static u64 pixels_at(u32 name, u64 p, u64 bytes) {
  if (!name) return p;
  Buf *b = buf_of(name, 0); if (!b || !b->data || b->mapped || p + bytes > b->size) { gl.error = 0x502; return 0; }
  return (uptr)b->data + p;
}
// `w` x `h` pixels in format / type at `p` (with the unpack alignment; pixels_at) as RGBA8: what each base format keeps
static u8 *to_rgba(u32 format, u32 type, u64 p, u32 w, u32 h, int base) {
  // a texel as one 32-bit number: GL_UNSIGNED_INT_8_8_8_8_REV has the first component in its lowest byte, which is bytes
  // in order here; GL_UNSIGNED_INT_8_8_8_8 in its highest, bytes turned round
  int packed = (type == 0x8367 || type == 0x8035) && (format == GL_RGBA || format == GL_BGRA), turned = type == 0x8035, reversed = 0;
  const u8 *bits = short_bits(format, type, &reversed);
  if (type != GL_UNSIGNED_BYTE && !packed && !bits) { UNSURE_ONCE("OpenGL: pixels of type 0x%x", type); return 0; }
  u32 n = bits ? 2 : format == GL_RGBA || format == GL_BGRA ? 4 : format == GL_RGB || format == GL_BGR ? 3 : format == GL_LUMINANCE_ALPHA ? 2 : 1;
  u32 row = (gl.unpack_row_length ? gl.unpack_row_length : w) * n, a = gl.unpack_alignment ? gl.unpack_alignment : 1; row = (row + a - 1) / a * a;
  p = pixels_at(gl.unpack_buffer, p, (u64)(h - 1) * row + (u64)w * n); if (!p) return 0;
  u8 *o = malloc((size_t)w * h * 4 + 4);
  for (u32 y = 0; y < h; y++) {
    const u8 *s = (const u8 *)GP(p + (u64)y * row); u8 *d = o + (size_t)y * w * 4;
    for (u32 x = 0; x < w; x++, s += n, d += 4) {
      if (bits) {
        u32 v = s[0] | (u32)s[1] << 8, at = reversed ? 0 : 16, k[4] = {0, 0, 0, 255};
        for (int i = 0; i < 4 && bits[i]; i++) { u32 most = (1u << bits[i]) - 1; if (!reversed) at -= bits[i]; k[i] = ((v >> at & most) * 255 + most / 2) / most; if (reversed) at += bits[i]; }
        int bgr = format == GL_BGRA; d[0] = (u8)k[bgr ? 2 : 0]; d[1] = (u8)k[1]; d[2] = (u8)k[bgr ? 0 : 2]; d[3] = (u8)k[3];
      }
      else if (turned) { int bgr = format == GL_BGRA; d[0] = s[bgr ? 1 : 3]; d[1] = s[2]; d[2] = s[bgr ? 3 : 1]; d[3] = s[0]; }
      else switch (format) {
      case GL_RGBA: d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = s[3]; break;
      case GL_BGRA: d[0] = s[2]; d[1] = s[1]; d[2] = s[0]; d[3] = s[3]; break;
      case GL_RGB: d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = 255; break;
      case GL_BGR: d[0] = s[2]; d[1] = s[1]; d[2] = s[0]; d[3] = 255; break;
      case GL_LUMINANCE: d[0] = d[1] = d[2] = s[0]; d[3] = 255; break;
      case GL_LUMINANCE_ALPHA: d[0] = d[1] = d[2] = s[0]; d[3] = s[1]; break;
      case GL_ALPHA: d[0] = d[1] = d[2] = 0; d[3] = s[0]; break;
      default: UNSURE_ONCE("OpenGL: pixels of format 0x%x", format); free(o); return 0;
      }
      if (base == GL_BASE_RGB) d[3] = 255;
    }
  }
  return o;
}
static u32 levels_of(u32 w, u32 h) { u32 m = w > h ? w : h, n = 1; while (m > 1) { m >>= 1; n++; } return n; }
// An internal format of one component: what the stored RGBA is made of (OpenGL 1.3, table 3.15: a luminance is the
// red of what was given, and reads as (L, L, L, 1), with its alpha (L, L, L, A), an intensity (I, I, I, I))
enum { LUM_NONE = 0, LUM_LUMINANCE, LUM_LUMINANCE_ALPHA, LUM_INTENSITY };
static int lum_of(u32 internal) {
  if (internal == 1 || internal == GL_LUMINANCE || (internal >= 0x803F && internal <= 0x8042) || internal == 0x84EA) return LUM_LUMINANCE;
  if (internal == 2 || internal == GL_LUMINANCE_ALPHA || (internal >= 0x8043 && internal <= 0x8048) || internal == 0x84EB) return LUM_LUMINANCE_ALPHA;
  if ((internal >= 0x8049 && internal <= 0x804E) || internal == 0x84EC) return LUM_INTENSITY;
  return LUM_NONE;
}
static void stored(u8 *rgba, size_t n, int base, int lum) {
  if (lum) for (size_t i = 0; i < n; i++, rgba += 4) { rgba[1] = rgba[2] = rgba[0]; if (lum == LUM_LUMINANCE) rgba[3] = 255; else if (lum == LUM_INTENSITY) rgba[3] = rgba[0]; }
  else if (base == GL_BASE_ALPHA) for (size_t i = 0; i < n; i++, rgba += 4) rgba[0] = rgba[1] = rgba[2] = 0;
}
// GL_EXT_texture_compression_s3tc: where the GPU texture is not one of blocks they are decoded here. A block is 4 x 4
// pixels: two 5:6:5 colours and a 2-bit choice for each pixel among them and two between them; DXT1 with the first
// colour not the greater has one between and transparent black; DXT3 has 4 bits of alpha a pixel before it, DXT5
// two alphas and a 3-bit choice for each pixel among them and the ones between (the S3TC extension's description)
static int is_s3tc(u32 internal) { return internal >= 0x83F0 && internal <= 0x83F3; }
static u32 s3tc_block(u32 internal) { return internal <= 0x83F1 ? 8 : 16; }
static u64 s3tc_bytes(u32 internal, u32 w, u32 h) { return ((u64)w + 3) / 4 * (((u64)h + 3) / 4) * s3tc_block(internal); }
static u8 *s3tc(const u8 *src, u32 w, u32 h, u32 internal) {
  int dxt1 = internal == 0x83F0 || internal == 0x83F1; u32 bw = (w + 3) / 4, bh = (h + 3) / 4, block = s3tc_block(internal);
  u8 *out = malloc((size_t)w * h * 4 + 4);
  for (u32 by = 0; by < bh; by++) for (u32 bx = 0; bx < bw; bx++, src += block) {
    const u8 *cb = dxt1 ? src : src + 8; u8 col[4][4], alpha[16];
    u32 c0 = cb[0] | cb[1] << 8, c1 = cb[2] | cb[3] << 8, bits = cb[4] | cb[5] << 8 | cb[6] << 16 | (u32)cb[7] << 24;
    for (int i = 0; i < 2; i++) { u32 v = i ? c1 : c0, r = v >> 11, g = v >> 5 & 63, b = v & 31; col[i][0] = (u8)(r << 3 | r >> 2); col[i][1] = (u8)(g << 2 | g >> 4); col[i][2] = (u8)(b << 3 | b >> 2); col[i][3] = 255; }
    if (c0 > c1 || !dxt1) for (int k = 0; k < 3; k++) { col[2][k] = (u8)((2 * col[0][k] + col[1][k] + 1) / 3); col[3][k] = (u8)((col[0][k] + 2 * col[1][k] + 1) / 3); }
    else for (int k = 0; k < 3; k++) { col[2][k] = (u8)((col[0][k] + col[1][k]) / 2); col[3][k] = 0; }
    col[2][3] = 255; col[3][3] = (c0 > c1 || internal != 0x83F1) ? 255 : 0;
    if (internal == 0x83F2) for (int i = 0; i < 16; i++) { u32 a = src[i / 2] >> (4 * (i & 1)) & 15; alpha[i] = (u8)(a << 4 | a); }
    else if (internal == 0x83F3) {
      u8 a[8]; a[0] = src[0]; a[1] = src[1]; u64 ix = 0; for (int i = 0; i < 6; i++) ix |= (u64)src[2 + i] << (8 * i);
      if (a[0] > a[1]) for (int i = 1; i < 7; i++) a[1 + i] = (u8)(((7 - i) * a[0] + i * a[1] + 3) / 7);
      else { for (int i = 1; i < 5; i++) a[1 + i] = (u8)(((5 - i) * a[0] + i * a[1] + 2) / 5); a[6] = 0; a[7] = 255; }
      for (int i = 0; i < 16; i++) alpha[i] = a[ix >> (3 * i) & 7];
    }
    for (u32 i = 0; i < 16; i++) {
      u32 x = 4 * bx + (i & 3), y = 4 * by + (i >> 2); if (x >= w || y >= h) continue;
      u8 *d = out + 4 * ((size_t)y * w + x); memcpy(d, col[bits >> (2 * i) & 3], 4);
      if (!dxt1) d[3] = alpha[i];
    }
  }
  return out;
}
// Whether the GPU reads a texture of these blocks as OpenGL does: the device has the formats, the sides are whole blocks
// (WebGPU's rule), and it is no cube map (drawable could not take its faces over)
static int kept_blocks(const Tex *t, u32 w, u32 h) {
  static int device = -1;
  if (!gl.current || t->cube || (w & 3) || (h & 3)) return 0;
  if (device < 0) { rt_gpu_drain(); device = (__atomic_load_n(&rt_gpu_ring[GPU_H_FEATURES], __ATOMIC_ACQUIRE) & GPU_FEATURE_BC) != 0; }   // (said before the first record is read)
  return device;
}
// Blocks of DXT1 without alpha with a texel of the fourth of three colours: black, and opaque. The GPU's format has it
// transparent, so such a texture is decoded
static int black_blocks(u32 internal, const u8 *b, u32 w, u32 h) {
  if (internal != 0x83F0) return 0;
  for (u32 n = (w + 3) / 4 * ((h + 3) / 4); n; n--, b += 8) { u32 v; memcpy(&v, b + 4, 4); if ((b[0] | b[1] << 8) <= (b[2] | b[3] << 8) && (v & v >> 1 & 0x55555555)) return 1; }
  return 0;
}
static void write_blocks(Tex *t, u32 level, u32 x, u32 y, u32 w, u32 h, const u8 *b) {
  u32 across = (w + 3) / 4, down = (h + 3) / 4, pitch = across * s3tc_block(t->internal);
  write_rows(t->gpu, level, 0, x, y, 4 * across, down, 4, pitch, b); stat.texture_bytes += (u64)down * pitch;
}
// pixels (RGBA8, as to_rgba and s3tc give them; changed here) as the texture stores them, into a level
static void write_pixels(Tex *t, u32 level, u32 face, u32 x, u32 y, u32 w, u32 h, u8 *rgba) {
  stored(rgba, (size_t)w * h, t->base, t->lum);
  if (t->drawn) for (size_t i = 0; i < (size_t)w * h; i++) { u8 r = rgba[4 * i]; rgba[4 * i] = rgba[4 * i + 2]; rgba[4 * i + 2] = r; }
  write_layer(t->gpu, level, face, x, y, w, h, rgba); stat.texture_bytes += 4ull * w * h;
}
static u32 side_of(u32 v, u32 level) { v = level < 32 ? v >> level : 0; return v ? v : 1; }
static void copy_into(u32 dst, u32 mip, int whole, s32 dx, s32 dy, s32 w, s32 h, u32 src, u32 level, float u0, float v0, float u1, float v1, int base);
// A 2D texture becomes one the GPU can draw into (BGRA8 as the window's): a new one takes its place, and the levels it
// was given are drawn from the old. It has every level, or (`all` 0) level 0 only: one of one level the host may draw
// larger, as the window (GPU_RESOURCE_SCALABLE)
static void drawable(Tex *t, int all) {
  u32 old = t->gpu, levels = all ? levels_of(t->w, t->h) : 1;
  t->gpu = resource(2, DXGI_BGRA8, t->w, t->h, levels, 1);
  for (u32 l = 0; l < levels; l++) if (t->defined[0] >> l & 1) copy_into(t->gpu, l, 1, 0, 0, (s32)side_of(t->w, l), (s32)side_of(t->h, l), old, l, 0, 0, 1, 1, t->base == GL_BASE_RGB ? GL_BASE_RGB : GL_BASE_RGBA);
  destroy(old); t->levels = levels; t->drawn = 1; t->blocks = 0;
}
// Every level after the first from the one before it, each texel the middle of four (a linear filter at half the size).
// A level is drawn from a copy of the one before: a texture is not read while it is drawn into
static void make_levels(Tex *t) {
  u32 levels = levels_of(t->w, t->h); int base = t->base == GL_BASE_RGB ? GL_BASE_RGB : GL_BASE_RGBA; if (levels == 1) return;
  t->defined[0] = 1; if (!t->drawn || t->levels != levels) drawable(t, 1);
  for (u32 l = 1; l < levels; l++) {
    s32 w = (s32)side_of(t->w, l - 1), h = (s32)side_of(t->h, l - 1); u32 from = resource(2, DXGI_BGRA8, (u32)w, (u32)h, 1, 1);
    copy_into(from, 0, 1, 0, 0, w, h, t->gpu, l - 1, 0, 0, 1, 1, base);
    copy_into(t->gpu, l, 1, 0, 0, (s32)side_of(t->w, l), (s32)side_of(t->h, l), from, 0, 0, 0, 1, 1, base); destroy(from);
  }
  t->defined[0] = (2u << (levels - 1)) - 1;
}
// a level of `t` was given or changed (GL_GENERATE_MIPMAP; what is drawn into one makes none, as OpenGL has it)
static void level_changed(Tex *t, u32 level) {
  if (level || !t->makes) return;
  if (t->cube) { UNSURE_ONCE("OpenGL: GL_GENERATE_MIPMAP of a cube map"); return; }
  make_levels(t);
}
static int is_depth(u32 format) { return format == 0x1902 || format == 0x84F9 || (format >= 0x81A5 && format <= 0x81A7) || format == 0x88F0 || (format >= 0x8D46 && format <= 0x8D49) || format == 0x1901; }   // GL_DEPTH_COMPONENT.., GL_DEPTH_STENCIL.., GL_STENCIL_INDEX..
enum { TEXTURE_MOST = 8192 };   // a side of the largest texture (WebGPU's least limit; more than GL_MAX_TEXTURE_SIZE says, for a copy of a larger window)
static int too_large(u32 w, u32 h) { if (w <= TEXTURE_MOST && h <= TEXTURE_MOST) return 0; gl.error = 0x501; return 1; }
// A level of the texture a target names: its pixels `rgba`, or its S3TC blocks `s3`, or neither yet. The GPU texture is
// made when level 0 comes with another size or format, and a cube map's with its first face
static void tex_level(u32 target, u32 level, u32 internal, u32 w, u32 h, u8 *rgba, const u8 *s3) {
  int base = base_of(internal), lum = lum_of(internal);
  u32 face = target >= GL_CUBE_FACE0 && target < GL_CUBE_FACE0 + 6 ? target - GL_CUBE_FACE0 : 0;
  Tex *t = target_texture(target, 1);
  if (!t || target == GL_TEXTURE_CUBE_MAP) { UNSURE_ONCE("OpenGL: a texture image of target 0x%x", target); return; }
  if (is_depth(internal) && internal != 0x1901) {   // (GL_STENCIL_INDEX is no texture's format)
    if (level || t->cube) { UNSURE_ONCE("OpenGL: a depth texture's level %u, target 0x%x", level, target); return; }
    if (!w || !h) return;
    if (!t->gpu || !t->depth || t->w != w || t->h != h) {
      destroy(t->gpu); t->gpu = 0; t->depth = 1; t->drawn = 0; t->blocks = 0; t->lum = 0; t->base = GL_BASE_RGB; t->w = w; t->h = h; t->levels = 1;
      t->gpu = resource_as(2, DXGI_D24S8, w, h, 1, 1, 2 | GPU_RESOURCE_SCALABLE);   // (a depth buffer to the GPU, as a renderbuffer is)
    }
    t->internal = internal; memset(t->defined, 0, sizeof t->defined); t->defined[0] = 1; return;
  }
  if (base < 0) { UNSURE_ONCE("OpenGL: internal format 0x%x", internal); return; }
  if (!w || !h) return;
  int black = s3 && black_blocks(internal, s3, w, h);
  if (level == 0) {
    int blocks = s3 && !black && kept_blocks(t, w, h);
    if (!t->gpu || t->depth || t->w != w || t->h != h || t->base != (u8)base || t->lum != (u8)lum || t->blocks != blocks || (blocks && t->internal != internal)) {
      destroy(t->gpu); t->depth = 0; t->drawn = 0; t->w = w; t->h = h; t->levels = levels_of(w, h); t->base = (u8)base; t->lum = (u8)lum; t->blocks = (u8)blocks; memset(t->defined, 0, sizeof t->defined);
      t->gpu = resource_of(2, !blocks ? DXGI_RGBA8 : internal <= 0x83F1 ? DXGI_BC1 : internal == 0x83F2 ? DXGI_BC2 : DXGI_BC3, w, h, t->cube ? 6 : 1, t->levels, 0);
    }
    t->internal = internal;
  }
  if (!t->gpu || t->depth || level >= levels_of(t->w, t->h) || w != side_of(t->w, level) || h != side_of(t->h, level)) { UNSURE_ONCE("OpenGL: level %u of %ux%u does not fit a %ux%u texture", level, w, h, t->w, t->h); return; }
  // (a level that is not blocks as level 0 was, or one past those a copy of the window left)
  if ((t->blocks && (!s3 || black || internal != t->internal)) || level >= t->levels) drawable(t, 1);
  t->defined[face] |= 1u << level;
  if (gl_stats > 1 && level == 0) rt_log("OpenGL: a texture image, target 0x%x: %ux%u internal 0x%x%s", target, w, h, internal, t->blocks ? ", its blocks kept" : "");
  if (t->blocks) { write_blocks(t, level, 0, 0, w, h, s3); level_changed(t, level); return; }
  u8 *own = s3 ? s3tc(s3, w, h, internal) : 0; if (own) rgba = own;
  if (rgba) write_pixels(t, level, face, 0, 0, w, h, rgba);
  free(own); level_changed(t, level);
}
IMP(opengl32, glTexImage2D) { // (target, level, internal format, width, height, border, format, type, pixels)
  u32 w = (u32)ARG(3), h = (u32)ARG(4); int base = base_of((u32)ARG(2)), given = ARG(8) || gl.unpack_buffer;
  if (ARG(5)) UNSURE_ONCE("OpenGL: a texture with a border");
  if (too_large(w, h)) return;
  if (given && is_depth((u32)ARG(2))) UNSURE_ONCE("OpenGL: a depth texture given pixels: they are left out");
  u8 *rgba = given && w && h && base >= 0 ? to_rgba((u32)ARG(6), (u32)ARG(7), ARG(8), w, h, base) : 0;
  if (given && w && h && base >= 0 && !rgba) return;
  tex_level((u32)ARG(0), (u32)ARG(1), (u32)ARG(2), w, h, rgba, 0); free(rgba);
}
// a rectangle of a level: inside it, or GL_INVALID_VALUE
static int inside(const Tex *t, u32 level, u32 x, u32 y, u32 w, u32 h) {
  if ((u64)x + w <= side_of(t->w, level) && (u64)y + h <= side_of(t->h, level)) return 1;
  gl.error = 0x501; return 0;
}
IMP(opengl32, glTexSubImage2D) { // (target, level, x, y, width, height, format, type, pixels)
  u32 target = (u32)ARG(0), face = target >= GL_CUBE_FACE0 && target < GL_CUBE_FACE0 + 6 ? target - GL_CUBE_FACE0 : 0;
  Tex *t = target_texture(target, 0); u32 level = (u32)ARG(1), x = (u32)ARG(2), y = (u32)ARG(3), w = (u32)ARG(4), h = (u32)ARG(5);
  if (!t || !t->gpu || level >= t->levels || !w || !h || !inside(t, level, x, y, w, h)) return;
  if (t->depth) { UNSURE_ONCE("OpenGL: a depth texture given pixels: they are left out"); return; }
  u8 *rgba = to_rgba((u32)ARG(6), (u32)ARG(7), ARG(8), w, h, t->base); if (!rgba) return;
  if (t->blocks) drawable(t, 1);
  write_pixels(t, level, face, x, y, w, h, rgba); free(rgba); level_changed(t, level);
}
IMP(opengl32, glGetCompressedTexImageARB) { UNSURE_ONCE("OpenGL: glGetCompressedTexImage is not done"); }
IMP(opengl32, glCompressedTexImage2DARB) { // (target, level, internal format, width, height, border, bytes, data)
  u32 internal = (u32)ARG(2), w = (u32)ARG(3), h = (u32)ARG(4);
  if (!is_s3tc(internal)) { gl.error = 0x500; UNSURE_ONCE("OpenGL: a compressed texture of format 0x%x", internal); return; }
  if (!w || !h || too_large(w, h)) return;
  if ((ARG(7) || gl.unpack_buffer) && (u32)ARG(6) < s3tc_bytes(internal, w, h)) { gl.error = 0x501; return; }
  u64 s3 = pixels_at(gl.unpack_buffer, ARG(7), s3tc_bytes(internal, w, h)); if (!s3 && gl.unpack_buffer) return;
  tex_level((u32)ARG(0), (u32)ARG(1), internal, w, h, 0, s3 ? (const u8 *)GP(s3) : 0);
}
// (target, level, x, y, width, height, format, bytes, data): whole blocks, or up to the level's edge, in the format
// the texture was given with
IMP(opengl32, glCompressedTexSubImage2DARB) {
  u32 target = (u32)ARG(0), face = target >= GL_CUBE_FACE0 && target < GL_CUBE_FACE0 + 6 ? target - GL_CUBE_FACE0 : 0;
  Tex *t = target_texture(target, 0); u32 level = (u32)ARG(1), x = (u32)ARG(2), y = (u32)ARG(3), w = (u32)ARG(4), h = (u32)ARG(5), format = (u32)ARG(6);
  if (!t || !t->gpu || level >= t->levels || !is_s3tc(format) || format != t->internal) { gl.error = 0x502; return; }
  if (!w || !h || !inside(t, level, x, y, w, h)) return;
  if ((x | y) & 3 || ((w & 3) && x + w != side_of(t->w, level)) || ((h & 3) && y + h != side_of(t->h, level))) { gl.error = 0x502; return; }
  if ((u32)ARG(7) < s3tc_bytes(format, w, h)) { gl.error = 0x501; return; }
  u64 from = pixels_at(gl.unpack_buffer, ARG(8), s3tc_bytes(format, w, h)); if (!from) return;
  const u8 *s3 = (const u8 *)GP(from);
  if (t->blocks && black_blocks(format, s3, w, h)) drawable(t, 1);
  if (t->blocks) { write_blocks(t, level, x, y, w, h, s3); level_changed(t, level); return; }
  u8 *rgba = s3tc(s3, w, h, format); write_pixels(t, level, face, x, y, w, h, rgba); free(rgba); level_changed(t, level);
}
// What glGetTexLevelParameter gives (a level that was not given: 0, and the format 1)
static u32 level_value(u32 target, u32 level, u32 p) {
  u32 face = target >= GL_CUBE_FACE0 && target < GL_CUBE_FACE0 + 6 ? target - GL_CUBE_FACE0 : 0;
  const Tex *t = target_texture(target, 0); int none = !t || !t->gpu || level >= t->levels || !(t->defined[face] >> level & 1);
  if (none) return p == 0x1003;
  u32 w = side_of(t->w, level), h = side_of(t->h, level), color = !t->depth && !t->lum && t->base != GL_BASE_ALPHA ? 8 : 0;
  switch (p) {
  case 0x1000: return w; case 0x1001: return h; case 0x1003: return t->internal; case 0x1005: return 0;   // width, height, internal format, border
  case 0x805C: case 0x805D: case 0x805E: return color;                                                    // red, green, blue bits
  case 0x805F: return t->lum == LUM_LUMINANCE_ALPHA || (!t->lum && t->base != GL_BASE_RGB) ? 8 : 0;       // alpha bits
  case 0x8060: return t->lum == LUM_LUMINANCE || t->lum == LUM_LUMINANCE_ALPHA ? 8 : 0; case 0x8061: return t->lum == LUM_INTENSITY ? 8 : 0;   // luminance, intensity bits
  case 0x884A: return t->depth ? 24 : 0; case 0x88F1: return t->depth ? 8 : 0;                            // depth, stencil bits
  case 0x86A1: return (u32)is_s3tc(t->internal);                                                          // GL_TEXTURE_COMPRESSED_ARB
  case 0x86A0: if (is_s3tc(t->internal)) return (u32)s3tc_bytes(t->internal, w, h); gl.error = 0x502; return 0;   // GL_TEXTURE_COMPRESSED_IMAGE_SIZE_ARB
  default: UNSURE_ONCE("OpenGL: glGetTexLevelParameter 0x%x", p); return 0;
  }
}
IMP(opengl32, glGetTexLevelParameteriv) { M32(ARG(3)) = level_value((u32)ARG(0), (u32)ARG(1), (u32)ARG(2)); }
IMP(opengl32, glGetTexLevelParameterfv) { M32(ARG(3)) = bits_of((float)level_value((u32)ARG(0), (u32)ARG(1), (u32)ARG(2))); }

// ---- clears ----
IMP(opengl32, glClearColor) { gl.clear_color[0] = argf(c, 0); gl.clear_color[1] = argf(c, 1); gl.clear_color[2] = argf(c, 2); gl.clear_color[3] = argf(c, 3); }
IMP(opengl32, glClearDepth) { gl.clear_depth = argd(c, 0); }
// A rectangle drawn in window coordinates (OpenGL's: y from the bottom) with this file's own pipeline
static void own_quad(Own *o, float x0, float y0, float x1, float y1, float z, const float *color) {
  frame_start();
  GlVertex v[4]; float W = (float)gl.width, H = (float)gl.height;
  float xs[4] = {x0, x1, x1, x0}, ys[4] = {y0, y0, y1, y1}, ss[4] = {0, 1, 1, 0}, ts[4] = {0, 0, 1, 1};
  for (int i = 0; i < 4; i++) {
    v[i].pos[0] = 2 * xs[i] / W - 1; v[i].pos[1] = 2 * ys[i] / H - 1; v[i].pos[2] = 2 * z - 1; v[i].pos[3] = 1;
    for (int k = 0; k < 4; k++) v[i].color[k] = to_byte(color[k]);
    v[i].tex0[0] = ss[i]; v[i].tex0[1] = ts[i]; v[i].tex0[2] = 0; v[i].tex0[3] = 1; memcpy(v[i].tex1, (float[4]){0, 0, 0, 1}, 16);
  }
  identity(o->u.mvp); identity(o->u.modelview); identity(o->u.tex[0]); identity(o->u.tex[1]);
  s32 full[4] = {0, 0, (s32)gl.width, (s32)gl.height};
  set_view_rect(full, gl.scissor ? gl.sc : full, 0, 1);
  u32 ix[4] = {0, 1, 2, 3};
  if (!gl.depth_tex) no_depth(&o->pk); else one_of_two(&o->pk);
  draw(GL_QUADS, v, sizeof *v, 4, ix, 4, o, 0, 0);
}
IMP(opengl32, glClear) {
  u32 mask = (u32)ARG(0);
  if (!gl.current) return;
  frame_start();
  if (!target()) return;
  if (!gl.depth_tex) mask &= GL_COLOR_BUFFER_BIT;
  if (gl.no_depth) mask &= ~(u32)GL_DEPTH_BUFFER_BIT;
  if (gl.no_stencil) mask &= ~(u32)GL_STENCIL_BUFFER_BIT;
  if (!mask) return;
  int whole = !gl.scissor || (gl.sc[0] <= 0 && gl.sc[1] <= 0 && gl.sc[0] + gl.sc[2] >= (s32)gl.width && gl.sc[1] + gl.sc[3] >= (s32)gl.height);
  u8 swrite = (u8)gl.stencil_face[0].write;   // (a clear writes with the front faces' mask)
  int masked = ((mask & GL_COLOR_BUFFER_BIT) && gl.color_mask != 15) || ((mask & GL_DEPTH_BUFFER_BIT) && !gl.depth_mask) || ((mask & GL_STENCIL_BUFFER_BIT) && swrite != 255);
  if (whole && !masked) {
    begin_pass(((mask & GL_COLOR_BUFFER_BIT) ? GPU_PASS_CLEAR_COLOR : 0) | ((mask & GL_DEPTH_BUFFER_BIT) ? GPU_PASS_CLEAR_DEPTH : 0) | ((mask & GL_STENCIL_BUFFER_BIT) ? GPU_PASS_CLEAR_STENCIL : 0));
    return;
  }
  // a part: a rectangle over the scissor's with the clear values, no test, writing what the mask says
  Own o; memset(&o, 0, sizeof o);
  static u32 fs; if (!fs) { GlFragmentKey k = {0}; fs = fragment_shader(&k); }
  o.pk.fs = fs; o.pk.topology = 4; o.pk.front = 1; o.pk.depth_compare = 8;
  o.pk.write_mask = (mask & GL_COLOR_BUFFER_BIT) ? gl.no_alpha ? gl.color_mask & 7 : gl.color_mask : 0; o.pk.depth_write = (mask & GL_DEPTH_BUFFER_BIT) && gl.depth_mask;
  if ((mask & GL_STENCIL_BUFFER_BIT) && swrite) {   // every pixel of the rectangle passes, and the clear value replaces what the mask lets it
    o.pk.stencil_on = 1; o.pk.stencil_read = 255; o.pk.stencil_write = swrite; o.ref = (u8)gl.clear_stencil;
    o.pk.stencil[0] = o.pk.stencil[1] = 0x8333;   // always; replace, replace, replace
  }
  if (!o.pk.write_mask && !o.pk.depth_write && !o.pk.stencil_on) return;
  float x0 = gl.scissor ? (float)gl.sc[0] : 0, y0 = gl.scissor ? (float)gl.sc[1] : 0, x1 = gl.scissor ? x0 + (float)gl.sc[2] : (float)gl.width, y1 = gl.scissor ? y0 + (float)gl.sc[3] : (float)gl.height;
  own_quad(&o, x0, y0, x1, y1, (float)gl.clear_depth, gl.clear_color);
  stat.clears_drawn++;
}

// ---- glCopyTexImage2D, glCopyTexSubImage2D: the window's pixels into a texture ----
// The texture becomes one the GPU can draw into (drawable), and the copy is a rectangle drawn into its level `mip` that
// reads the source's level `level`: `src` from (u0, v0) to (u1, v1), its first row at v0, into the w x h texels at
// (dx, dy), which are all the level has when `whole`. No copy of the GPU's own does it: the window's rows count from the
// top and a texture's are in the order OpenGL gave them, so a copy turns them over. base: GL_BASE_RGB writes alpha 1.
// Copies into one texture after another are one pass: id Tech 4 copies a frame, then a column and a row at its edges,
// and a pass loads and stores the whole texture.
static void copy_into(u32 dst, u32 mip, int whole, s32 dx, s32 dy, s32 w, s32 h, u32 src, u32 level, float u0, float v0, float u1, float v1, int base) {
  frame_start();   // (not in the middle of it: the window's pass would begin there)
  static u32 fs[2]; if (!fs[base == GL_BASE_RGB]) { GlFragmentKey k = {{1, 0}, {GL_ENV_REPLACE, 0}, {(u8)(base == GL_BASE_RGB ? GL_BASE_RGB : GL_BASE_RGBA), 0}, 0, 0, 0, {0}, {{0}}}; fs[base == GL_BASE_RGB] = fragment_shader(&k); }
  Own o; memset(&o, 0, sizeof o);
  o.texture = src; o.samp = sampler_of((Sampler){.u = 3, .v = 3, .mag = 1, .min = 1, .lod = (u8)level, .aniso = 1});
  o.pk.fs = fs[base == GL_BASE_RGB]; o.pk.front = 1; o.pk.units = 1; o.pk.write_mask = 15; o.pk.depth_compare = 8; o.pk.offscreen = 1;
  identity(o.u.mvp); identity(o.u.modelview); identity(o.u.tex[0]); identity(o.u.tex[1]);
  if (gl.copy_dst != dst || gl.copy_mip != mip) { u32 pw[10] = {dst, mip, 0, whole ? GPU_PASS_CLEAR_COLOR : 0}; rec(GPU_R_PASS, pw, 10); gl.copy_dst = dst; gl.copy_mip = mip; }
  gl.pass_open = 1;
  u32 vw[10] = {bits_of((float)dx), bits_of((float)dy), bits_of((float)w), bits_of((float)h), bits_of(0.0f), bits_of(1.0f), (u32)dx, (u32)dy, (u32)w, (u32)h};
  rec(GPU_R_VIEWPORT, vw, 10); view.sent = 0; memcpy(view.fix, (float[4]){1, 0, 1, 0}, 16);
  GlVertex v[4]; float xs[4] = {-1, 1, 1, -1}, ys[4] = {1, 1, -1, -1}, us[4] = {u0, u1, u1, u0}, vs[4] = {v0, v0, v1, v1};   // (clip space's y is up: 1 is the first row)
  for (int i = 0; i < 4; i++) {
    memcpy(v[i].pos, (float[4]){xs[i], ys[i], 0, 1}, 16); memset(v[i].color, 255, 4);
    memcpy(v[i].tex0, (float[4]){us[i], vs[i], 0, 1}, 16); memcpy(v[i].tex1, (float[4]){0, 0, 0, 1}, 16);
  }
  u32 ix[4] = {0, 1, 2, 3};
  draw(GL_QUADS, v, sizeof *v, 4, ix, 4, &o, 0, 0);
  gl.pass_open = 0;   // the next draw begins a pass on the window again, with what it has
}
static int target_open(void) { return target(); }
// the window's w x h pixels at (x, y), OpenGL's (y from the bottom), into the texture at (dx, dy): the texture's row
// dy is the window's row y, which is the window texture's row height - 1 - y
static void copy_window(Tex *t, s32 dx, s32 dy, s32 x, s32 y, s32 w, s32 h) {
  float W = (float)gl.width, H = (float)gl.height, v0 = (float)y / H, v1 = (float)(y + h) / H;
  if (!gl.fbo) { v0 = (H - (float)y) / H; v1 = (H - (float)(y + h)) / H; }   // (a framebuffer object's rows are a texture's already)
  copy_into(t->gpu, 0, (u32)w == t->w && (u32)h == t->h, dx, dy, w, h, gl.color_tex, gl.level, (float)x / W, v0, (float)(x + w) / W, v1, t->base);
  stat.copies++;
}
IMP(opengl32, glCopyTexImage2D) { // (target, level, internal format, x, y, width, height, border)
  u32 target = (u32)ARG(0), internal = (u32)ARG(2), w = (u32)ARG(5), h = (u32)ARG(6); int base = base_of(internal);
  Tex *t = target_texture(target, 1);
  if (!gl.current || !w || !h || !target_open()) return;
  if (!t || target != GL_TEXTURE_2D || ARG(1) || base < 0 || base == GL_BASE_ALPHA || lum_of(internal) || w > TEXTURE_MOST || h > TEXTURE_MOST) { UNSURE_ONCE("OpenGL: glCopyTexImage2D of target 0x%x level %u internal format 0x%x, %ux%u", target, (u32)ARG(1), internal, w, h); return; }
  if (!t->gpu || !t->drawn || (t->levels != 1 && !t->makes) || t->w != w || t->h != h) { destroy(t->gpu); t->depth = 0; t->gpu = resource(2, DXGI_BGRA8, w, h, 1, 1); t->w = w; t->h = h; t->levels = 1; t->drawn = 1; t->blocks = 0; }
  t->base = (u8)base; t->lum = 0; t->internal = internal; memset(t->defined, 0, sizeof t->defined); t->defined[0] = 1;
  copy_window(t, 0, 0, (s32)ARG(3), (s32)ARG(4), (s32)w, (s32)h); level_changed(t, 0);
}
IMP(opengl32, glCopyTexSubImage2D) { // (target, level, x offset, y offset, x, y, width, height)
  u32 target = (u32)ARG(0); s32 dx = (s32)ARG(2), dy = (s32)ARG(3), w = (s32)ARG(6), h = (s32)ARG(7);
  Tex *t = target_texture(target, 0);
  if (!gl.current || w <= 0 || h <= 0 || !target_open()) return;
  if (!t || !t->gpu || t->depth || target != GL_TEXTURE_2D || ARG(1) || t->lum || t->base == GL_BASE_ALPHA) { UNSURE_ONCE("OpenGL: glCopyTexSubImage2D of target 0x%x level %u", target, (u32)ARG(1)); return; }
  if (!inside(t, 0, (u32)dx, (u32)dy, (u32)w, (u32)h)) return;
  if (!t->drawn) {
    u32 given = t->defined[0]; if ((u32)w == t->w && (u32)h == t->h) t->defined[0] &= ~1u;   // (nothing of level 0 stays)
    drawable(t, given > 1); t->defined[0] = given | 1;
  }
  copy_window(t, dx, dy, (s32)ARG(4), (s32)ARG(5), w, h); level_changed(t, 0);
}

// ---- pixels: glRasterPos, glDrawPixels, glReadPixels ----
static void raster(float x, float y, float z, float w) {
  float p[4] = {x, y, z, w}, e[4], cl[4]; const float *mv = top(&gl.modelview), *pr = top(&gl.projection);
  for (int i = 0; i < 4; i++) e[i] = mv[i] * p[0] + mv[4 + i] * p[1] + mv[8 + i] * p[2] + mv[12 + i] * p[3];
  for (int i = 0; i < 4; i++) cl[i] = pr[i] * e[0] + pr[4 + i] * e[1] + pr[8 + i] * e[2] + pr[12 + i] * e[3];
  if (cl[3] == 0) { gl.raster_valid = 0; return; }
  gl.raster_valid = 1;
  gl.raster[0] = (float)gl.vp[0] + (cl[0] / cl[3] + 1) * 0.5f * (float)gl.vp[2];
  gl.raster[1] = (float)gl.vp[1] + (cl[1] / cl[3] + 1) * 0.5f * (float)gl.vp[3];
  gl.raster[2] = (float)(gl.depth_near + (cl[2] / cl[3] + 1) * 0.5 * (gl.depth_far - gl.depth_near));
}
IMP(opengl32, glRasterPos2i) { raster((float)(s32)ARG(0), (float)(s32)ARG(1), 0, 1); }
IMP(opengl32, glRasterPos2f) { raster(argf(c, 0), argf(c, 1), 0, 1); }
IMP(opengl32, glRasterPos2d) { raster((float)argd(c, 0), (float)argd(c, 2), 0, 1); }
IMP(opengl32, glRasterPos3f) { raster(argf(c, 0), argf(c, 1), argf(c, 2), 1); }
IMP(opengl32, glPixelZoom) { gl.zoom_x = argf(c, 0); gl.zoom_y = argf(c, 1); }
IMP(opengl32, glPixelTransferf) { if ((u32)ARG(0) != 0x0D1C && argf(c, 1) != ((u32)ARG(0) >= 0x0D14 && (u32)ARG(0) <= 0x0D1B && ((u32)ARG(0) & 1) == 0 ? 1.0f : 0.0f)) UNSURE_ONCE("OpenGL: pixel transfer 0x%x", (u32)ARG(0)); }
IMP(opengl32, glPixelTransferi) { if ((u32)ARG(0) <= 0x0D11 && ARG(1)) UNSURE_ONCE("OpenGL: pixel transfer 0x%x = %u", (u32)ARG(0), (u32)ARG(1)); }
// glDrawPixels: the pixels as a texture, drawn as a rectangle from the raster position, the zoom its size; through
// the per-fragment operations of the state (alpha test and blending off here: what apps draw a background with)
static u32 pix_tex, pix_w, pix_h;
IMP(opengl32, glDrawPixels) { // (width, height, format, type, pixels)
  u32 w = (u32)ARG(0), h = (u32)ARG(1);
  if (!gl.current || !w || !h || !gl.raster_valid || too_large(w, h) || !target()) return;
  if (gl_stats > 1) rt_log("OpenGL: glDrawPixels %ux%u format 0x%x at %.1f,%.1f,%.3f zoom %.3f,%.3f (frame %u)", w, h, (u32)ARG(2), gl.raster[0], gl.raster[1], gl.raster[2], gl.zoom_x, gl.zoom_y, gl.frames);
  u8 *rgba = to_rgba((u32)ARG(2), (u32)ARG(3), ARG(4), w, h, GL_BASE_RGBA);
  if (!rgba) return;
  if (!pix_tex || pix_w != w || pix_h != h) { destroy(pix_tex); pix_tex = resource(2, DXGI_RGBA8, w, h, 1, 0); pix_w = w; pix_h = h; }
  write_texture(pix_tex, 0, 0, 0, w, h, rgba); free(rgba);
  Own o; memset(&o, 0, sizeof o);
  static u32 fs; if (!fs) { GlFragmentKey k = {{1, 0}, {GL_ENV_REPLACE, 0}, {GL_BASE_RGBA, 0}, 0, 0, 0, {0}, {{0}}}; fs = fragment_shader(&k); }
  Tex t = {0}; t.min = t.mag = 0x2600; t.wrap_s = t.wrap_t = 0x812F;
  o.texture = pix_tex; o.samp = sampler(&t);
  o.pk.fs = fs; o.pk.topology = 4; o.pk.front = 1; o.pk.units = 1; o.pk.write_mask = gl.color_mask;
  o.pk.depth_compare = gl.depth_test ? (u8)(gl.depth_func - GL_NEVER + 1) : 8; o.pk.depth_write = gl.depth_test && gl.depth_mask;
  if (gl.no_alpha) o.pk.write_mask &= 7;
  if (gl.blend) blend_state(&o.pk);
  if (gl.stencil) o.ref = (u8)stencil_state(&o.pk, 0);
  float white[4] = {1, 1, 1, 1};
  own_quad(&o, gl.raster[0], gl.raster[1], gl.raster[0] + (float)w * gl.zoom_x, gl.raster[1] + (float)h * gl.zoom_y, gl.raster[2], white);
}
// the bytes from a row that OpenGL writes out to the next (GL_PACK_ROW_LENGTH, GL_PACK_ALIGNMENT): `w` pixels of `n` bytes
static u32 pack_row(u32 w, u32 n) { u32 a = gl.pack_alignment ? gl.pack_alignment : 1; return ((gl.pack_row_length ? gl.pack_row_length : w) * n + a - 1) / a * a; }
// glReadPixels: the window's pixels (BGRA on the GPU, rows from the top) as OpenGL gives them (rows from the bottom)
IMP(opengl32, glReadPixels) { // (x, y, width, height, format, type, pixels)
  s32 x = (s32)ARG(0), y = (s32)ARG(1); u32 w = (u32)ARG(2), h = (u32)ARG(3), format = (u32)ARG(4); u64 out = ARG(6);
  if (!gl.current || (u32)ARG(5) != GL_UNSIGNED_BYTE || (format != GL_RGB && format != GL_RGBA && format != GL_BGR && format != GL_BGRA)) { UNSURE_ONCE("OpenGL: glReadPixels of format 0x%x type 0x%x", format, (u32)ARG(5)); return; }
  u32 n = format == GL_RGB || format == GL_BGR ? 3 : 4, row = pack_row(w, n);
  if (!w || !h || !target()) return;
  out = pixels_at(gl.pack_buffer, out, (u64)(h - 1) * row + (u64)w * n); if (!out) return;
  u8 *all = calloc((size_t)gl.width * gl.height, 4);
  u32 wds[8] = {gl.color_tex, gl.level, 0, gl.width, gl.height, 4 * gl.width, (u32)(uptr)all, 0};
  rec(GPU_R_READ_TEXTURE, wds, 8); rt_gpu_drain();
  if (rt_gpu_lost()) { free(all); gl.error = 0x507; return; }   // GL_CONTEXT_LOST: once for each read, so that a loop on glGetError ends
  for (u32 j = 0; j < h; j++) for (u32 i = 0; i < w; i++) {
    s32 sx = x + (s32)i, sy = gl.fbo ? y + (s32)j : (s32)gl.height - 1 - (y + (s32)j);
    u8 px[4] = {0, 0, 0, 255};
    if (sx >= 0 && sy >= 0 && sx < (s32)gl.width && sy < (s32)gl.height) { const u8 *s = all + 4 * ((size_t)sy * gl.width + (size_t)sx); px[0] = s[2]; px[1] = s[1]; px[2] = s[0]; px[3] = gl.no_alpha ? 255 : s[3]; }
    u8 *d = (u8 *)GP(out + (u64)j * row + (u64)i * n);
    if (format == GL_BGR || format == GL_BGRA) { d[0] = px[2]; d[1] = px[1]; d[2] = px[0]; } else { d[0] = px[0]; d[1] = px[1]; d[2] = px[2]; }
    if (n == 4) d[3] = px[3];
  }
  free(all);
}

// (target, level, format, type, pixels): a level of a texture, its rows in the order OpenGL was given them. What is not
// kept as RGBA8 (S3TC's blocks) is drawn into a texture that is, and read from there
IMP(opengl32, glGetTexImage) {
  u32 target = (u32)ARG(0), level = (u32)ARG(1), format = (u32)ARG(2), face = target >= GL_CUBE_FACE0 && target < GL_CUBE_FACE0 + 6 ? target - GL_CUBE_FACE0 : 0; u64 out = ARG(4);
  const Tex *t = target == GL_TEXTURE_CUBE_MAP ? 0 : target_texture(target, 0);
  u32 n = format == GL_RGBA || format == GL_BGRA ? 4 : format == GL_RGB || format == GL_BGR ? 3 : format == GL_ALPHA || format == GL_LUMINANCE ? 1 : 0;
  if (!t) { gl.error = 0x500; return; }
  if (!n || (u32)ARG(3) != GL_UNSIGNED_BYTE) { UNSURE_ONCE("OpenGL: glGetTexImage of format 0x%x type 0x%x", format, (u32)ARG(3)); return; }
  if (!gl.current || !t->gpu || level >= t->levels || !(t->defined[face] >> level & 1)) return;   // (no image: nothing is written)
  if (t->depth) { UNSURE_ONCE("OpenGL: glGetTexImage of a depth texture"); return; }
  if (t->blocks && t->cube) { UNSURE_ONCE("OpenGL: glGetTexImage of a cube map of S3TC's blocks"); return; }
  u32 w = side_of(t->w, level), h = side_of(t->h, level), from = t->gpu, row = pack_row(w, n);
  out = pixels_at(gl.pack_buffer, out, (u64)(h - 1) * row + (u64)w * n); if (!out) return;
  u8 *all = calloc((size_t)w * h, 4); if (!all) { gl.error = 0x505; return; }   // GL_OUT_OF_MEMORY
  if (t->blocks) { from = resource(2, DXGI_BGRA8, w, h, 1, 1); copy_into(from, 0, 1, 0, 0, (s32)w, (s32)h, t->gpu, level, 0, 0, 1, 1, GL_BASE_RGBA); }
  int bgra = t->drawn || t->blocks;
  u32 wds[8] = {from, t->blocks ? 0 : level, t->blocks ? 0 : face, w, h, 4 * w, (u32)(uptr)all, 0};
  rec(GPU_R_READ_TEXTURE, wds, 8); rt_gpu_drain();
  if (t->blocks) destroy(from);
  if (rt_gpu_lost()) { free(all); gl.error = 0x507; return; }
  for (u32 j = 0; j < h; j++) for (u32 i = 0; i < w; i++) {
    const u8 *q = all + 4 * ((size_t)j * w + i); u8 *d = (u8 *)GP(out + (u64)j * row + (u64)i * n);
    // (OpenGL 1.1, table 6.1: a luminance or an intensity is the red, its green and blue are 0; what has no alpha has 1)
    u8 px[4] = {bgra ? q[2] : q[0], t->lum ? 0 : q[1], t->lum ? 0 : bgra ? q[0] : q[2], t->base == GL_BASE_RGB || t->lum == LUM_LUMINANCE || t->lum == LUM_INTENSITY ? 255 : q[3]};
    if (format == GL_ALPHA) { d[0] = px[3]; continue; }
    if (format == GL_LUMINANCE) { u32 sum = (u32)px[0] + px[1] + px[2]; d[0] = (u8)(sum > 255 ? 255 : sum); continue; }
    int turned = format == GL_BGR || format == GL_BGRA; d[0] = px[turned ? 2 : 0]; d[1] = px[1]; d[2] = px[turned ? 0 : 2];
    if (n == 4) d[3] = px[3];
  }
  free(all);
}

// ---- glPushAttrib, glPopAttrib ----
// The state each group of attributes has (OpenGL 1.1, tables 6.5 to 6.20), of what is kept here: the bits of the groups
// a field is in, and the field. A push keeps every field; a pop puts back those of the groups the push named
#define ATTRIB_FIELDS(KEEP) \
  KEEP(0x1, color) KEEP(0x1, tex) KEEP(0x1, normal) KEEP(0x1, raster) KEEP(0x1, raster_valid)                            /* GL_CURRENT_BIT */ \
  KEEP(0x2008, cull) KEEP(0x2008, offset_fill) KEEP(0x8, cull_face) KEEP(0x8, front_face) KEEP(0x8, offset_factor) KEEP(0x8, offset_units)   /* GL_POLYGON_BIT; 0x2000: GL_ENABLE_BIT */ \
  KEEP(0x20, zoom_x) KEEP(0x20, zoom_y)                                                                         /* GL_PIXEL_MODE_BIT */ \
  KEEP(0x2040, lighting)                                                                                     /* GL_LIGHTING_BIT */ \
  KEEP(0x2080, fog) KEEP(0x80, fog_mode) KEEP(0x80, fog_start) KEEP(0x80, fog_end) KEEP(0x80, fog_density) KEEP(0x80, fog_color)             /* GL_FOG_BIT */ \
  KEEP(0x2100, depth_test) KEEP(0x100, depth_func) KEEP(0x100, depth_mask) KEEP(0x100, clear_depth)                   /* GL_DEPTH_BUFFER_BIT */ \
  KEEP(0x2400, stencil) KEEP(0x2400, stencil_two_side) KEEP(0x400, stencil_face) KEEP(0x400, stencil_active) KEEP(0x400, clear_stencil)   /* GL_STENCIL_BUFFER_BIT */ \
  KEEP(0x800, vp) KEEP(0x800, depth_near) KEEP(0x800, depth_far)                                                   /* GL_VIEWPORT_BIT */ \
  KEEP(0x3000, clip0) KEEP(0x1000, clip_plane) KEEP(0x1000, matrix_mode)                                           /* GL_TRANSFORM_BIT */ \
  KEEP(0x6000, alpha_test) KEEP(0x6000, blend) KEEP(0x4000, alpha_func) KEEP(0x4000, alpha_ref) KEEP(0x4000, src) KEEP(0x4000, dst) KEEP(0x4000, src_a) KEEP(0x4000, dst_a) KEEP(0x4000, equation) KEEP(0x4000, equation_a) KEEP(0x4000, color_mask) KEEP(0x4000, clear_color)   /* GL_COLOR_BUFFER_BIT */ \
  KEEP(0x42000, tex2d) KEEP(0x42000, texcube) KEEP(0x40000, active) KEEP(0x40000, bound) KEEP(0x40000, bound_cube) KEEP(0x40000, env) KEEP(0x40000, env_color) KEEP(0x40000, combine)    /* GL_TEXTURE_BIT */ \
  KEEP(0x2000, vp_on) KEEP(0x2000, fp_on) \
  KEEP(0x82000, scissor) KEEP(0x80000, sc)                                                                      /* GL_SCISSOR_BIT */
// (GL_TEXTURE_BIT has the parameters of the textures bound, too: of the units' 2D textures and cube maps)
typedef struct { u32 name, min, mag, wrap_s, wrap_t, most; float aniso, min_lod, max_lod; } TexParams;
#define KEEP(bits, f) __typeof__(gl.f) f;
typedef struct { u32 mask; TexGen texgen[UNITS]; TexParams params[2][UNITS]; ATTRIB_FIELDS(KEEP) } Kept;
#undef KEEP
enum { KEPT = 16 };   // GL_MAX_ATTRIB_STACK_DEPTH
static Kept *kept; static u32 kept_count;
IMP(opengl32, glPushAttrib) { // (the groups)
  if (kept_count == KEPT) { gl.error = 0x503; return; }
  if (!kept && !(kept = calloc(KEPT, sizeof *kept))) { gl.error = 0x505; return; }   // GL_OUT_OF_MEMORY
  Kept *k = &kept[kept_count++]; k->mask = (u32)ARG(0);
#define KEEP(bits, f) memcpy(&k->f, &gl.f, sizeof k->f);
  ATTRIB_FIELDS(KEEP)
#undef KEEP
  memcpy(k->texgen, gl.texgen, sizeof k->texgen);
  if (k->mask & 0x40000) for (int cube = 0; cube < 2; cube++) for (u32 u = 0; u < UNITS; u++) {
    u32 name = cube ? gl.bound_cube[u] : gl.bound[u]; const Tex *t = name ? tex_of(name, 0) : &unnamed[cube];
    k->params[cube][u] = t ? (TexParams){name, t->min, t->mag, t->wrap_s, t->wrap_t, t->most, t->aniso, t->min_lod, t->max_lod} : (TexParams){0};
  }
}
IMP(opengl32, glPopAttrib) {
  if (!kept_count) { gl.error = 0x504; return; }
  const Kept *k = &kept[--kept_count];
#define KEEP(bits, f) if (k->mask & (bits)) memcpy(&gl.f, &k->f, sizeof gl.f);
  ATTRIB_FIELDS(KEEP)
#undef KEEP
  if (k->mask & 0x40000) memcpy(gl.texgen, k->texgen, sizeof gl.texgen);
  else if (k->mask & 0x2000) for (u32 u = 0; u < UNITS; u++) gl.texgen[u].on = k->texgen[u].on;
  if (k->mask & 0x40000) for (int cube = 0; cube < 2; cube++) for (u32 u = 0; u < UNITS; u++) {
    const TexParams *q = &k->params[cube][u];
    Tex *t = q->name ? tex_of(q->name, 1) : &unnamed[cube];   // (one deleted since is made again by its name, as binding it does)
    if (!t || !q->min) continue;
    if (!t->gpu) t->cube = (u8)cube;
    if (t->min == q->min && t->mag == q->mag && t->wrap_s == q->wrap_s && t->wrap_t == q->wrap_t && t->most == q->most && t->aniso == q->aniso && t->min_lod == q->min_lod && t->max_lod == q->max_lod) continue;
    t->min = q->min; t->mag = q->mag; t->wrap_s = q->wrap_s; t->wrap_t = q->wrap_t; t->most = q->most; t->aniso = q->aniso; t->min_lod = q->min_lod; t->max_lod = q->max_lod; t->samp = 0;
  }
}

// ---- queries ----
IMP(opengl32, glGetError) { RET(gl.error); gl.error = 0; }
static const char extensions[] = "GL_ARB_multitexture GL_EXT_compiled_vertex_array GL_EXT_texture_env_add GL_ARB_texture_env_add GL_EXT_bgra "
  "GL_ARB_texture_env_combine GL_EXT_texture_env_combine GL_ARB_texture_env_dot3 GL_ARB_texture_cube_map GL_ARB_texture_non_power_of_two "
  "GL_ARB_texture_compression GL_EXT_texture_compression_s3tc GL_EXT_texture_filter_anisotropic GL_ARB_vertex_buffer_object "
  "GL_ARB_vertex_program GL_ARB_fragment_program GL_EXT_stencil_wrap GL_EXT_stencil_two_side "
  "WGL_EXT_swap_control";
// (added for an app that is told 2.1)
static const char extensions_21[] = " GL_EXT_framebuffer_object GL_EXT_blend_func_separate GL_EXT_blend_minmax GL_EXT_blend_subtract GL_EXT_draw_range_elements";
IMP(opengl32, glGetString) {
  static u64 s[4];
  u32 n = (u32)ARG(0), k = n >= 0x1F00 && n <= 0x1F03 ? n - 0x1F00 : 4;
  if (n == 0x8874) { static u64 e; if (!e) e = (uptr)calloc(1, sizeof gl.program_error); memcpy((void *)(uptr)e, gl.program_error, sizeof gl.program_error); RET(e); return; }   // GL_PROGRAM_ERROR_STRING_ARB
  if (n == 0x8B8C && rt_opengl == 21) { static u64 v; if (!v) v = (uptr)strdup("1.20 PISCO"); RET(v); return; }   // GL_SHADING_LANGUAGE_VERSION
  if (k == 4) { gl.error = 0x500; RET(0); return; }
  if (!s[k]) {
    int new = rt_opengl == 21; const char *t[4] = {"PISCO", new ? "WebGPU (PISCO OpenGL 2.1)" : "WebGPU (PISCO OpenGL 1.1)", new ? "2.1.0 PISCO" : "1.1.0 PISCO", extensions};
    char *o = malloc(sizeof extensions + sizeof extensions_21 + 64); strcpy(o, t[k]); if (k == 3 && new) strcat(o, extensions_21); s[k] = (uptr)o;
  }
  RET(s[k]);
}
static int get_ints(u32 p, s32 *v) {   // the number of values, or 0 for one not answered
  switch (p) {
  case 0x0D33: v[0] = 2048; return 1;                          // GL_MAX_TEXTURE_SIZE
  case 0x84F8: if (rt_opengl != 21) return 0; v[0] = 2048; return 1;   // GL_MAX_RECTANGLE_TEXTURE_SIZE: each 2.1 driver has the extension, so an app asks without looking (SteamWorld Dig); the textures themselves are not here
  case 0x84E2: v[0] = GL_FFP_UNITS; return 1;                  // GL_MAX_TEXTURE_UNITS_ARB
  case 0x8871: case 0x8872: v[0] = UNITS; return 1;            // GL_MAX_TEXTURE_COORDS_ARB, GL_MAX_TEXTURE_IMAGE_UNITS_ARB (programs)
  case 0x8869: v[0] = ATTRIBS; return 1;                       // GL_MAX_VERTEX_ATTRIBS_ARB
  case 0x851C: v[0] = 2048; return 1;                          // GL_MAX_CUBE_MAP_TEXTURE_SIZE
  case 0x84FF: v[0] = 16; return 1;                            // GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT
  case 0x864B: v[0] = gl.program_error_at; return 1;           // GL_PROGRAM_ERROR_POSITION_ARB
  case 0x86A2: v[0] = 4; return 1;                             // GL_NUM_COMPRESSED_TEXTURE_FORMATS
  case 0x86A3: v[0] = 0x83F0; v[1] = 0x83F1; v[2] = 0x83F2; v[3] = 0x83F3; return 4;   // GL_COMPRESSED_TEXTURE_FORMATS
  case 0x0BA2: memcpy(v, gl.vp, 16); return 4;                 // GL_VIEWPORT
  case 0x0C10: memcpy(v, gl.sc, 16); return 4;                 // GL_SCISSOR_BOX
  case 0x0D52: case 0x0D53: case 0x0D54: case 0x0D55: v[0] = 8; return 1;   // red / green / blue / alpha bits
  case 0x0B74: v[0] = (s32)gl.depth_func; return 1; case 0x0B72: v[0] = gl.depth_mask; return 1;                         // GL_DEPTH_FUNC, GL_DEPTH_WRITEMASK
  case 0x0B45: v[0] = (s32)gl.cull_face; return 1; case 0x0B46: v[0] = (s32)gl.front_face; return 1;                     // GL_CULL_FACE_MODE, GL_FRONT_FACE
  case 0x0D56: v[0] = 24; return 1; case 0x0D57: v[0] = 8; return 1;        // depth, stencil bits
  case 0x0D36: v[0] = 32; return 1; case 0x0D38: v[0] = 4; return 1;        // modelview / projection stack depth
  case 0x0D32: v[0] = 1; return 1;                             // GL_MAX_CLIP_PLANES (one is drawn)
  case 0x0D31: v[0] = 0; return 1;                             // GL_MAX_LIGHTS: none are lit
  case 0x0D35: v[0] = KEPT; return 1; case 0x0BB0: v[0] = (s32)kept_count; return 1;   // GL_MAX_ATTRIB_STACK_DEPTH, GL_ATTRIB_STACK_DEPTH
  case 0x84E1: v[0] = (s32)(GL_TEXTURE0 + gl.active); return 1; // GL_ACTIVE_TEXTURE_ARB
  case 0x0BA0: v[0] = (s32)gl.matrix_mode; return 1;
  case 0x8069: v[0] = (s32)gl.bound[gl.active]; return 1; case 0x8514: v[0] = (s32)gl.bound_cube[gl.active]; return 1;   // GL_TEXTURE_BINDING_2D, _CUBE_MAP
  case 0x8894: v[0] = (s32)gl.array_buffer; return 1; case 0x8895: v[0] = (s32)gl.element_buffer; return 1;             // GL_ARRAY_BUFFER_BINDING, GL_ELEMENT_ARRAY_BUFFER_BINDING
  case 0x88ED: v[0] = (s32)gl.pack_buffer; return 1; case 0x88EF: v[0] = (s32)gl.unpack_buffer; return 1;                // GL_PIXEL_PACK_BUFFER_BINDING, GL_PIXEL_UNPACK_BUFFER_BINDING
  case 0x8CA6: v[0] = (s32)gl.fbo; return 1; case 0x8CA7: v[0] = (s32)gl.rbo; return 1; case 0x8B8D: v[0] = (s32)gl_program_in_use(); return 1;   // GL_FRAMEBUFFER_BINDING, GL_RENDERBUFFER_BINDING, GL_CURRENT_PROGRAM
  case 0x84E8: v[0] = 2048; return 1; case 0x8CDF: case 0x8824: v[0] = 1; return 1;                                     // GL_MAX_RENDERBUFFER_SIZE, GL_MAX_COLOR_ATTACHMENTS, GL_MAX_DRAW_BUFFERS
  case 0x8B49: case 0x8B4A: v[0] = 4 * (GL_GLSL_ROWS - 2); return 1; case 0x8B4B: v[0] = 4 * GL_GLSL_VARYINGS; return 1;   // GL_MAX_FRAGMENT_UNIFORM_COMPONENTS, _VERTEX_, GL_MAX_VARYING_FLOATS
  case 0x8B4C: v[0] = 0; return 1; case 0x8B4D: v[0] = UNITS; return 1;                                                 // GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS, _COMBINED_
  case 0x80C9: v[0] = (s32)gl.src; return 1; case 0x80C8: v[0] = (s32)gl.dst; return 1; case 0x80CB: v[0] = (s32)gl.src_a; return 1; case 0x80CA: v[0] = (s32)gl.dst_a; return 1;   // GL_BLEND_SRC_RGB ...
  case 0x8009: v[0] = (s32)gl.equation; return 1; case 0x883D: v[0] = (s32)gl.equation_a; return 1;                     // GL_BLEND_EQUATION, _ALPHA
  case 0x0CF5: v[0] = (s32)gl.unpack_alignment; return 1; case 0x0D05: v[0] = (s32)gl.pack_alignment; return 1;
  default: return 0;
  }
}
IMP(opengl32, glGetIntegerv) {
  u32 p = (u32)ARG(0); s32 v[16];
  if (p == 0x0BA6 || p == 0x0BA7) { const float *m = top(p == 0x0BA6 ? &gl.modelview : &gl.projection); for (int i = 0; i < 16; i++) M32(ARG(1) + 4 * i) = (u32)(s32)m[i]; return; }
  int n = get_ints(p, v); if (!n) { UNSURE_ONCE("OpenGL: glGetIntegerv 0x%x", p); M32(ARG(1)) = 0; return; }
  for (int i = 0; i < n; i++) M32(ARG(1) + 4 * i) = (u32)v[i];
}
IMP(opengl32, glGetFloatv) {
  u32 p = (u32)ARG(0); s32 v[16];
  if (p == 0x0BA6 || p == 0x0BA7 || p == 0x0BA8) { const float *m = top(p == 0x0BA6 ? &gl.modelview : p == 0x0BA7 ? &gl.projection : &gl.texture[gl.active]); memcpy((void *)GP(ARG(1)), m, 64); return; }
  if (p == 0x0B21) { M32(ARG(1)) = bits_of(1.0f); return; }    // GL_LINE_WIDTH
  int n = get_ints(p, v); if (!n) { UNSURE_ONCE("OpenGL: glGetFloatv 0x%x", p); M32(ARG(1)) = 0; return; }
  for (int i = 0; i < n; i++) M32(ARG(1) + 4 * i) = bits_of((float)v[i]);
}
IMP(opengl32, glGetBooleanv) { s32 v[16]; int n = get_ints((u32)ARG(0), v); if (!n) { UNSURE_ONCE("OpenGL: glGetBooleanv 0x%x", (u32)ARG(0)); M8(ARG(1)) = 0; return; } for (int i = 0; i < n; i++) M8(ARG(1) + i) = v[i] != 0; }
IMP(opengl32, glGetDoublev) {
  u32 p = (u32)ARG(0);
  if (p == 0x0BA6 || p == 0x0BA7) { const float *m = top(p == 0x0BA6 ? &gl.modelview : &gl.projection); for (int i = 0; i < 16; i++) { double d = m[i]; memcpy((void *)GP(ARG(1) + 8 * i), &d, 8); } return; }
  UNSURE_ONCE("OpenGL: glGetDoublev 0x%x", p);
}
// ---- buffer objects: (target GL_ARRAY_BUFFER_ARB or GL_ELEMENT_ARRAY_BUFFER_ARB, ...) ----
// (0x88EB, 0x88EC: GL_PIXEL_PACK_BUFFER and GL_PIXEL_UNPACK_BUFFER)
static u32 *bound_buffer(u32 target) {
  if (target == 0x88EB || target == 0x88EC) return target == 0x88EB ? &gl.pack_buffer : &gl.unpack_buffer;
  return target == 0x8892 ? &gl.array_buffer : target == 0x8893 ? &gl.element_buffer : 0;
}
IMP(opengl32, glBindBufferARB) { u32 *b = bound_buffer((u32)ARG(0)); if (!b) { gl.error = 0x500; return; } *b = (u32)ARG(1); if (ARG(1)) buf_of((u32)ARG(1), 1); }
IMP(opengl32, glGenBuffersARB) { if (gl_negative((u32)ARG(0))) return; static u32 next = 1; u32 n = (u32)ARG(0); for (u32 i = 0; i < n; i++) { while (buf_of(next, 0)) next++; buf_of(next, 1); M32(ARG(1) + 4ull * i) = next++; } }
IMP(opengl32, glDeleteBuffersARB) {
  if (gl_negative((u32)ARG(0))) return;
  u32 n = (u32)ARG(0);
  for (u32 i = 0; i < n; i++) { u32 name = M32(ARG(1) + 4ull * i); Buf *b = buf_of(name, 0); if (!b) continue; free(b->data); free(b); bufs[name] = 0; if (gl.array_buffer == name) gl.array_buffer = 0; if (gl.element_buffer == name) gl.element_buffer = 0; if (gl.pack_buffer == name) gl.pack_buffer = 0; if (gl.unpack_buffer == name) gl.unpack_buffer = 0; }
}
IMP(opengl32, glIsBufferARB) { RET(ARG(0) && buf_of((u32)ARG(0), 0) != 0); }
IMP(opengl32, glBufferDataARB) { // (target, bytes, data or 0, usage)
  u32 *n = bound_buffer((u32)ARG(0)), size = (u32)ARG(1); Buf *b = n && *n ? buf_of(*n, 1) : 0;
  if (!b) { gl.error = 0x502; return; }
  free(b->data); b->data = malloc(size + 64); b->size = b->data ? size : 0; b->mapped = 0;
  if (!b->data) { gl.error = 0x505; return; }
  if (ARG(2)) memcpy(b->data, (void *)GP(ARG(2)), size); else memset(b->data, 0, size);
}
IMP(opengl32, glBufferSubDataARB) { // (target, offset, bytes, data)
  u32 *n = bound_buffer((u32)ARG(0)), at = (u32)ARG(1), size = (u32)ARG(2); Buf *b = n && *n ? buf_of(*n, 0) : 0;
  if (!b || (u64)at + size > b->size) { gl.error = 0x501; return; }
  memcpy(b->data + at, (void *)GP(ARG(3)), size);
}
IMP(opengl32, glGetBufferSubDataARB) {
  u32 *n = bound_buffer((u32)ARG(0)), at = (u32)ARG(1), size = (u32)ARG(2); Buf *b = n && *n ? buf_of(*n, 0) : 0;
  if (!b || (u64)at + size > b->size) { gl.error = 0x501; return; }
  memcpy((void *)GP(ARG(3)), b->data + at, size);
}
IMP(opengl32, glGetBufferParameterivARB) { u32 *n = bound_buffer((u32)ARG(0)); Buf *b = n && *n ? buf_of(*n, 0) : 0; M32(ARG(2)) = (u32)ARG(1) == 0x8764 && b ? b->size : (u32)ARG(1) == 0x8765 ? 0x88E4 : (u32)ARG(1) == 0x88BC && b ? b->mapped : 0; }
// (target, access): the bytes themselves, which are in the app's memory as all of the runtime's are; a draw reads them
IMP(opengl32, glMapBufferARB) {
  u32 *n = bound_buffer((u32)ARG(0)); Buf *b = n && *n ? buf_of(*n, 0) : 0;
  if (!n || (u32)ARG(1) - 0x88B8 > 2) { gl.error = 0x500; RET(0); return; }   // GL_READ_ONLY_ARB, GL_WRITE_ONLY_ARB, GL_READ_WRITE_ARB
  if (!b || b->mapped) { gl.error = 0x502; RET(0); return; }
  if (!b->data) { gl.error = 0x505; RET(0); return; }
  b->mapped = 1; RET((uptr)b->data);
}
IMP(opengl32, glUnmapBufferARB) {
  u32 *n = bound_buffer((u32)ARG(0)); Buf *b = n && *n ? buf_of(*n, 0) : 0;
  if (!b || !b->mapped) { gl.error = n ? 0x502 : 0x500; RET(0); return; }
  b->mapped = 0; RET(1);
}

// ---- programs: (target GL_VERTEX_PROGRAM_ARB or GL_FRAGMENT_PROGRAM_ARB, ...) ----
static u32 *bound_program(u32 target) { return target == GL_VERTEX_PROGRAM ? &gl.vp_bound : target == GL_FRAGMENT_PROGRAM ? &gl.fp_bound : 0; }
IMP(opengl32, glBindProgramARB) { u32 *b = bound_program((u32)ARG(0)); if (!b) { gl.error = 0x500; return; } *b = (u32)ARG(1); if (ARG(1)) prog_of((u32)ARG(1), 1); }
IMP(opengl32, glGenProgramsARB) { // names past every one in use (an app may also bind names of its own)
  if (gl_negative((u32)ARG(0))) return;
  static u32 next = 0x10000; u32 n = (u32)ARG(0);
  for (u32 i = 0; i < n; i++) { while (prog_of(next, 0)) next++; prog_of(next, 1); M32(ARG(1) + 4ull * i) = next++; }
}
IMP(opengl32, glDeleteProgramsARB) {
  if (gl_negative((u32)ARG(0))) return;
  u32 n = (u32)ARG(0);
  for (u32 i = 0; i < n; i++) { u32 name = M32(ARG(1) + 4ull * i); Prog *p = prog_of(name, 0); if (!p) continue; drop_shaders(p); free(p->text); free(p); progs[name] = 0; }
}
IMP(opengl32, glIsProgramARB) { RET(ARG(0) && prog_of((u32)ARG(0), 0) != 0); }
// (target, GL_PROGRAM_FORMAT_ASCII_ARB, length, text): translated at once, so that the app learns of a text that is
// not translated the way OpenGL says (GL_INVALID_OPERATION, the place, a line about it)
IMP(opengl32, glProgramStringARB) {
  u32 *b = bound_program((u32)ARG(0)), len = (u32)ARG(2); Prog *p = b ? prog_of(*b, 1) : 0;
  if (!p) { gl.error = 0x500; return; }
  u32 stage = (u32)ARG(0) == GL_FRAGMENT_PROGRAM ? GL_ARB_FRAGMENT : GL_ARB_VERTEX;
  // the text it has (id Tech 4 gives every program again when its video restarts): its shaders stay
  if (p->ok && p->info.stage == stage && p->len == len && !memcmp(p->text, (void *)GP(ARG(3)), len)) { gl.program_error_at = -1; gl.program_error[0] = 0; return; }
  drop_shaders(p);
  free(p->text); p->text = malloc(len + 1); memcpy(p->text, (void *)GP(ARG(3)), len); p->text[len] = 0; p->len = len;
  size_t cap = 16 * (size_t)len + 16384; char *out = malloc(cap);
  size_t n = gl_arb_wgsl(p->text, len, 0, 0, &p->info, out, cap);
  p->ok = n && p->info.stage == stage;
  gl.program_error_at = p->ok ? -1 : p->info.error_at < 0 ? 0 : p->info.error_at;
  snprintf(gl.program_error, sizeof gl.program_error, "%s", p->ok ? "" : n ? "the text is a program of the other stage" : p->info.error);
  if (p->ok) p->shader[0][0] = shader_record(out, n);
  else { gl.error = 0x502; com_unsure("OpenGL: program %u is not translated, at %d: %s", *b, gl.program_error_at, gl.program_error); }
  if (gl_stats && p->ok) rt_log("OpenGL: program %u, a %s program: %u parameters, attributes 0x%x, textures 0x%x and cube maps 0x%x", *b, p->info.stage ? "fragment" : "vertex", p->info.slot_count, p->info.attribs, p->info.units_2d, p->info.units_cube);
  free(out);
}
static float *env_param(u32 target, u32 i) { return i < ENV_PARAMS && bound_program(target) ? gl.env_param[target == GL_FRAGMENT_PROGRAM][i] : 0; }
static float *local_param(u32 target, u32 i) { u32 *b = bound_program(target); Prog *p = b && i < LOCAL_PARAMS ? prog_of(*b, 1) : 0; return p ? p->local[i] : 0; }
IMP(opengl32, glProgramEnvParameter4fvARB) { float *v = env_param((u32)ARG(0), (u32)ARG(1)); if (v) memcpy(v, (void *)GP(ARG(2)), 16); else gl.error = 0x501; }
IMP(opengl32, glProgramEnvParameter4fARB) { float *v = env_param((u32)ARG(0), (u32)ARG(1)); if (v) for (int i = 0; i < 4; i++) v[i] = argf(c, 2 + i); else gl.error = 0x501; }
IMP(opengl32, glProgramLocalParameter4fvARB) { float *v = local_param((u32)ARG(0), (u32)ARG(1)); if (v) memcpy(v, (void *)GP(ARG(2)), 16); else gl.error = 0x501; }
IMP(opengl32, glProgramLocalParameter4fARB) { float *v = local_param((u32)ARG(0), (u32)ARG(1)); if (v) for (int i = 0; i < 4; i++) v[i] = argf(c, 2 + i); else gl.error = 0x501; }
IMP(opengl32, glGetProgramivARB) { // (target, name, out)
  static const GlArbProgram none; u32 n = (u32)ARG(1), *b = bound_program((u32)ARG(0)), v = 1024;   // (1024: a most that nothing here limits)
  if (!b) { gl.error = 0x500; return; }
  const Prog *p = prog_of(*b, 0); const GlArbProgram *i = p && p->ok ? &p->info : &none; int fragment = b == &gl.fp_bound;
  // from GL_PROGRAM_INSTRUCTIONS_ARB, four names a kind: how many the program has, the most, and both again as the hardware's own
  u32 has[5] = {i->instructions, i->temporaries, i->slot_count, (u32)__builtin_popcount(i->attribs), i->addresses};
  u32 most[5] = {1024, 128, fragment ? GL_ARB_FRAGMENT_SLOTS : GL_ARB_VERTEX_SLOTS, ATTRIBS, !fragment};
  if (n >= 0x88A0 && n <= 0x88B3) v = (n & 1 ? most : has)[(n - 0x88A0) / 4];
  else if (n == 0x8677) v = *b;                                // GL_PROGRAM_BINDING_ARB
  else if (n == 0x8627) v = p ? p->len : 0;                    // GL_PROGRAM_LENGTH_ARB
  else if (n == 0x8876) v = 0x8875;                            // GL_PROGRAM_FORMAT_ARB: GL_PROGRAM_FORMAT_ASCII_ARB
  else if (n == 0x88B6) v = 1;                                 // GL_PROGRAM_UNDER_NATIVE_LIMITS_ARB
  else if (n == 0x88B4) v = LOCAL_PARAMS;                      // GL_MAX_PROGRAM_LOCAL_PARAMETERS_ARB
  else if (n == 0x88B5) v = ENV_PARAMS;                        // GL_MAX_PROGRAM_ENV_PARAMETERS_ARB
  M32(ARG(2)) = v;
}
IMP(opengl32, glFinish) {}
IMP(opengl32, glFlush) {}

// ---- GL_EXT_framebuffer_object: textures and renderbuffers drawn into. A framebuffer object has one colour buffer, a
// texture's level or a renderbuffer, and a depth and stencil buffer, a renderbuffer or a depth texture, whatever its
// format names (each is D24S8 on the GPU; two of them, one for depth and one for stencil, are the depth's) ----
typedef struct { u32 texture, level, color_rb, depth_rb, stencil_rb, depth_tx, stencil_tx; u32 refused; } Fbo;   // refused: the attachment points that have what is not done, a bit each (point)
typedef struct { u32 format, w, h, gpu; } Rbo;
static Fbo **fbos; static u32 fbo_cap; static Rbo **rbos; static u32 rbo_cap;
static void *named(void ***table, u32 *cap, u32 name, size_t make) {
  if (name >= *cap) {
    if (!make || name >= (1u << 20)) return 0;
    u32 n = *cap ? *cap : 64; while (n <= name) n *= 2;
    *table = realloc(*table, n * sizeof **table); memset(*table + *cap, 0, (n - *cap) * sizeof **table); *cap = n;
  }
  if (!(*table)[name] && make) (*table)[name] = calloc(1, make);
  return (*table)[name];
}
static Fbo *fbo_of(u32 name, int make) { return named((void ***)&fbos, &fbo_cap, name, make ? sizeof(Fbo) : 0); }
static Rbo *rbo_of(u32 name, int make) { return named((void ***)&rbos, &rbo_cap, name, make ? sizeof(Rbo) : 0); }
// A renderbuffer's GPU texture. The host may draw a target larger only when its colour and depth both can be
// (GPU_RESOURCE_SCALABLE): a texture with several levels cannot, so its depth buffer is made as one that cannot either
// (a depth buffer is one the host may draw larger, also beside a texture of more levels, which it does not: it keeps one
// of each size then, web/gpu/explicit.js depthAt. Made anew here, it would lose what was drawn)
static u32 rbo_texture(Rbo *r) {
  if (!r->gpu) { int depth = is_depth(r->format); r->gpu = resource_as(2, depth ? DXGI_D24S8 : DXGI_BGRA8, r->w, r->h, 1, 1, (depth ? 2 : 1) | GPU_RESOURCE_SCALABLE); }
  return r->gpu;
}
// The framebuffer object bound becomes what is drawn into: what glCheckFramebufferStatusEXT says of it. Looked at again
// before each draw: its texture may have been given again since, with another size
static u32 framebuffer_status(void) {
  enum { COMPLETE = 0x8CD5, INCOMPLETE_ATTACHMENT = 0x8CD6, MISSING_ATTACHMENT = 0x8CD7, DIMENSIONS = 0x8CD9, UNSUPPORTED = 0x8CDD };
  if (!gl.fbo) { draw_into_window(); return COMPLETE; }
  Fbo *f = fbo_of(gl.fbo, 0); if (!f) return UNSUPPORTED;
  if (f->refused) return UNSUPPORTED;
  u32 color, w, h, level = 0; int no_alpha = 0;
  if (f->texture) {
    Tex *t = tex_of(f->texture, 0);
    if (!t || !t->gpu || t->cube || t->depth || f->level > 31 || !(t->defined[0] >> f->level & 1)) return INCOMPLETE_ATTACHMENT;
    if (t->lum || t->base == GL_BASE_ALPHA) return UNSUPPORTED;
    if (!t->drawn) drawable(t, t->defined[0] > 1);
    level = f->level; color = t->gpu; w = side_of(t->w, level); h = side_of(t->h, level); no_alpha = t->base == GL_BASE_RGB;
  } else if (f->color_rb) {
    Rbo *r = rbo_of(f->color_rb, 0); if (!r || !r->w || !r->h || is_depth(r->format)) return INCOMPLETE_ATTACHMENT;
    color = rbo_texture(r); w = r->w; h = r->h; no_alpha = base_of(r->format) == GL_BASE_RGB;
  } else return f->depth_rb || f->stencil_rb || f->depth_tx || f->stencil_tx ? UNSUPPORTED : MISSING_ATTACHMENT;   // (depth alone: a pass has a colour texture here)
  u32 depth = 0, tx = f->depth_tx ? f->depth_tx : f->depth_rb ? 0 : f->stencil_tx, rb = f->depth_rb ? f->depth_rb : f->stencil_rb;
  if (tx) {
    Tex *d = tex_of(tx, 0); if (!d || !d->gpu || !d->depth) return INCOMPLETE_ATTACHMENT;
    if (d->w != w || d->h != h) return DIMENSIONS;
    depth = d->gpu;
  } else if (rb) {
    Rbo *d = rbo_of(rb, 0); if (!d || !d->w || !d->h || !is_depth(d->format)) return INCOMPLETE_ATTACHMENT;
    if (d->w != w || d->h != h) return DIMENSIONS;
    depth = rbo_texture(d);
  }
  gl.no_depth = depth && !f->depth_tx && !f->depth_rb; gl.no_stencil = depth && !f->stencil_tx && !f->stencil_rb;
  draw_into(color, level, depth, w, h, no_alpha);
  return COMPLETE;
}
static int target(void) {
  frame_start();
  if (!gl.fbo) return 1;
  u32 status = framebuffer_status(); if (status == 0x8CD5) return 1;
  gl.error = 0x506; UNSURE_ONCE("OpenGL: a draw into framebuffer object %u, which is not complete (0x%x)", gl.fbo, status); return 0;   // GL_INVALID_FRAMEBUFFER_OPERATION_EXT
}
IMP(opengl32, glBindFramebufferEXT) {
  if ((u32)ARG(0) - 0x8CA8 > 1 && (u32)ARG(0) != 0x8D40) { gl.error = 0x500; return; }   // GL_READ_FRAMEBUFFER, GL_DRAW_FRAMEBUFFER, GL_FRAMEBUFFER_EXT
  u32 name = (u32)ARG(1); if (name) fbo_of(name, 1);
  if (gl.fbo == name) return;
  gl.fbo = name; gl.pass_open = 0; view.sent = 0; if (!name) draw_into_window();
}
IMP(opengl32, glGenFramebuffersEXT) { if (gl_negative((u32)ARG(0))) return; static u32 next = 1; for (u32 i = 0; i < (u32)ARG(0); i++) { while (fbo_of(next, 0)) next++; fbo_of(next, 1); M32(ARG(1) + 4 * i) = next++; } }
IMP(opengl32, glDeleteFramebuffersEXT) {
  if (gl_negative((u32)ARG(0))) return;
  for (u32 i = 0; i < (u32)ARG(0); i++) {
    u32 name = M32(ARG(1) + 4 * i); if (!name || !fbo_of(name, 0)) continue;
    free(fbos[name]); fbos[name] = 0; if (gl.fbo == name) { gl.fbo = 0; view.sent = 0; draw_into_window(); }
  }
}
IMP(opengl32, glIsFramebufferEXT) { RET(ARG(0) && fbo_of((u32)ARG(0), 0) != 0); }
IMP(opengl32, glCheckFramebufferStatusEXT) { RET(gl.current ? framebuffer_status() : 0); }
// an attachment point's bits: GL_COLOR_ATTACHMENT0 to 15, GL_DEPTH_ATTACHMENT, GL_STENCIL_ATTACHMENT, both of them, any other
static u32 point(u32 at) { return at - 0x8CE0 < 16 ? 1u << (at - 0x8CE0) : at == 0x8D00 ? 1u << 16 : at == 0x8D20 ? 2u << 16 : at == 0x821A ? 3u << 16 : 4u << 16; }
// The framebuffer object bound, with nothing at the point any more; or 0 with GL_INVALID_OPERATION
static Fbo *attaching(u32 at) {
  Fbo *f = gl.fbo ? fbo_of(gl.fbo, 0) : 0; u32 bits = point(at); if (!f) { gl.error = 0x502; return 0; }
  f->refused &= ~bits; if (bits & 1) f->texture = f->level = f->color_rb = 0; if (bits & 1u << 16) f->depth_tx = f->depth_rb = 0; if (bits & 2u << 16) f->stencil_tx = f->stencil_rb = 0;
  return f;
}
static void not_attached(Fbo *f, u32 at, const char *what) { f->refused |= point(at); UNSURE_ONCE("OpenGL: a framebuffer object with %s at 0x%x", what, at); }
IMP(opengl32, glFramebufferTexture2DEXT) { // (target, attachment, texture target, texture, level)
  u32 at = (u32)ARG(1), name = (u32)ARG(3), level = (u32)ARG(4), bits = point(at); Fbo *f = attaching(at); if (!f || !name) return;
  if ((u32)ARG(2) != GL_TEXTURE_2D) { not_attached(f, at, "a texture of another target than GL_TEXTURE_2D"); return; }
  if (bits & 1) { f->texture = name; f->level = level; return; }
  if (!(bits & 3u << 16)) { not_attached(f, at, "a texture"); return; }
  if (level) { not_attached(f, at, "a depth texture's smaller level"); return; }
  if (bits & 1u << 16) f->depth_tx = name;
  if (bits & 2u << 16) f->stencil_tx = name;
}
IMP(opengl32, glFramebufferTexture1DEXT) { Fbo *f = attaching((u32)ARG(1)); if (f && ARG(3)) not_attached(f, (u32)ARG(1), "a 1D texture"); }
IMP(opengl32, glFramebufferTexture3DEXT) { Fbo *f = attaching((u32)ARG(1)); if (f && ARG(3)) not_attached(f, (u32)ARG(1), "a 3D texture"); }
IMP(opengl32, glFramebufferRenderbufferEXT) { // (target, attachment, GL_RENDERBUFFER_EXT, renderbuffer)
  u32 at = (u32)ARG(1), name = (u32)ARG(3), bits = point(at); Fbo *f = attaching(at); if (!f || !name) return;
  if (bits & 1) f->color_rb = name; else if (!(bits & 3u << 16)) not_attached(f, at, "a renderbuffer");
  if (bits & 1u << 16) f->depth_rb = name;
  if (bits & 2u << 16) f->stencil_rb = name;
}
// what is deleted leaves the framebuffer object bound (and no other one, as OpenGL has it)
static void let_go(u32 texture, u32 renderbuffer) {
  Fbo *f = gl.fbo ? fbo_of(gl.fbo, 0) : 0; if (!f) return;
  if (texture) { if (f->texture == texture) f->texture = 0; if (f->depth_tx == texture) f->depth_tx = 0; if (f->stencil_tx == texture) f->stencil_tx = 0; }
  if (renderbuffer) { if (f->color_rb == renderbuffer) f->color_rb = 0; if (f->depth_rb == renderbuffer) f->depth_rb = 0; if (f->stencil_rb == renderbuffer) f->stencil_rb = 0; }
}
IMP(opengl32, glGetFramebufferAttachmentParameterivEXT) { // (target, attachment, name, out)
  Fbo *f = gl.fbo ? fbo_of(gl.fbo, 0) : 0; u32 at = (u32)ARG(1), p = (u32)ARG(2); if (!f) { gl.error = 0x502; return; }
  u32 rb = at == 0x8CE0 ? f->color_rb : at == 0x8D00 ? f->depth_rb : at == 0x8D20 ? f->stencil_rb : 0, tx = at == 0x8CE0 ? f->texture : at == 0x8D00 ? f->depth_tx : at == 0x8D20 ? f->stencil_tx : 0;
  M32(ARG(3)) = p == 0x8CD0 ? (tx ? 0x1702 : rb ? 0x8D41 : 0) : p == 0x8CD1 ? (tx ? tx : rb) : p == 0x8CD2 && tx && at == 0x8CE0 ? f->level : 0;   // the kind (GL_TEXTURE, GL_RENDERBUFFER_EXT), the name, the level
}
IMP(opengl32, glBindRenderbufferEXT) { gl.rbo = (u32)ARG(1); if (gl.rbo) rbo_of(gl.rbo, 1); }
IMP(opengl32, glGenRenderbuffersEXT) { if (gl_negative((u32)ARG(0))) return; static u32 next = 1; for (u32 i = 0; i < (u32)ARG(0); i++) { while (rbo_of(next, 0)) next++; rbo_of(next, 1); M32(ARG(1) + 4 * i) = next++; } }
IMP(opengl32, glDeleteRenderbuffersEXT) {
  if (gl_negative((u32)ARG(0))) return;
  for (u32 i = 0; i < (u32)ARG(0); i++) { u32 name = M32(ARG(1) + 4 * i); Rbo *r = name ? rbo_of(name, 0) : 0; if (!r) continue; let_go(0, name); destroy(r->gpu); free(r); rbos[name] = 0; if (gl.rbo == name) gl.rbo = 0; }
}
IMP(opengl32, glIsRenderbufferEXT) { RET(ARG(0) && rbo_of((u32)ARG(0), 0) != 0); }
IMP(opengl32, glRenderbufferStorageEXT) { // (target, format, width, height)
  Rbo *r = gl.rbo ? rbo_of(gl.rbo, 0) : 0; u32 format = (u32)ARG(1), w = (u32)ARG(2), h = (u32)ARG(3);
  if (!r) { gl.error = 0x502; return; } if (too_large(w, h)) return;
  if (!is_depth(format) && (base_of(format) < 0 || base_of(format) == GL_BASE_ALPHA || lum_of(format))) { gl.error = 0x500; return; }
  destroy(r->gpu); *r = (Rbo){format, w, h, 0};
}
IMP(opengl32, glGetRenderbufferParameterivEXT) { // (target, name, out)
  Rbo *r = gl.rbo ? rbo_of(gl.rbo, 0) : 0; u32 p = (u32)ARG(1); if (!r) { gl.error = 0x502; return; } int depth = is_depth(r->format);
  M32(ARG(2)) = p == 0x8D42 ? r->w : p == 0x8D43 ? r->h : p == 0x8D44 ? r->format : p == 0x8D54 ? (depth ? 24 : 0) : p == 0x8D55 ? (depth ? 8 : 0) : p >= 0x8D50 && p <= 0x8D53 && !depth ? 8 : 0;   // the size, the format, the bits of each kind
}
IMP(opengl32, glGenerateMipmapEXT) {   // the same, asked for once
  Tex *t = target_texture((u32)ARG(0), 0);
  if (!t || !t->gpu || t->cube || t->depth || !(t->defined[0] & 1)) { if (t && t->cube) UNSURE_ONCE("OpenGL: glGenerateMipmap of a cube map"); gl.error = 0x502; return; }
  make_levels(t);
}

// ---- for opengl21.c (opengl32.h) ----
void gl_fail(u32 error) { gl.error = error; }
int gl_negative(u32 count) { if ((s32)count >= 0) return 0; gl.error = 0x501; return 1; }
int gl_logs(void) { return gl_stats; }
u32 gl_stage_record(const char *wgsl, size_t len) { return shader_record(wgsl, len); }
void gl_drop(u32 id) { destroy(id); }
void gl_not_done(const char *name) { com_unsure("OpenGL: %s is not done", name); }
void gl_attrib_value(u32 i, float x, float y, float z, float w) { if (i >= ATTRIBS) { gl.error = 0x501; return; } gl.attrib_now[i][0] = x; gl.attrib_now[i][1] = y; gl.attrib_now[i][2] = z; gl.attrib_now[i][3] = w; if (!i) vertex4(x, y, z, w); }   // (attribute 0 inside glBegin is a vertex)
const float *gl_attrib_current(u32 i) { return gl.attrib_now[i]; }
void gl_attrib_info(u32 i, u32 name, u32 *out) {
  const Array *a = &gl.attrib[i];
  switch (name) { case 0x8622: *out = a->on != 0; break; case 0x8623: *out = a->size; break; case 0x8624: *out = a->stride; break; case 0x8625: *out = a->type; break; case 0x886A: *out = a->normalized != 0; break;   // GL_VERTEX_ATTRIB_ARRAY_ENABLED, _SIZE, _STRIDE, _TYPE, _NORMALIZED
                  case 0x8645: *out = a->ptr; break; case 0x889F: *out = a->buffer; break; default: gl.error = 0x500; }   // _POINTER, _BUFFER_BINDING
}
void gl_texcoord(u32 unit, float s, float t, float r, float q) { if (unit < UNITS) { gl.tex[unit][0] = s; gl.tex[unit][1] = t; gl.tex[unit][2] = r; gl.tex[unit][3] = q; } }
void gl_matrix(const float *m, int multiply) { if (multiply) mult(m); else memcpy(top(stack()), m, 64); }

// ---- wgl: one context, made current with a window's DC; SwapBuffers presents ----
IMP(opengl32, wglCreateContext) { RET(ARG(0) ? 0x00010001u : 0); }
IMP(opengl32, wglDeleteContext) { if ((u32)ARG(0) == 0x00010001u) gl.current = 0; RET(1); }
IMP(opengl32, wglMakeCurrent) {
  if (!ARG(1)) { gl.current = 0; RET(1); return; }
  static int first = 1;
  if (first) { first = 0; reset_state(); const char *e = getenv("SW_GL_STATS"); gl_stats = e ? atoi(e) : 0; rt_gpu_open(); rt_session_shot_hook = gl_session_shot; }
  gl.hdc = (u32)ARG(0); gl.hwnd = gl.hdc & 0xFFFFFF; gl.current = 1;
  make_buffers();
  RET(1);
}
IMP(opengl32, wglGetCurrentContext) { RET(gl.current ? 0x00010001u : 0); }
IMP(opengl32, wglGetCurrentDC) { RET(gl.current ? gl.hdc : 0); }
IMP(opengl32, wglShareLists) { RET(1); }
IMP(opengl32, wglSwapIntervalEXT) { RET(1); }
IMP(opengl32, wglGetSwapIntervalEXT) { RET(1); }
IMP(opengl32, wglGetExtensionsStringARB) { static u64 s; if (!s) s = (uptr)strdup("WGL_EXT_swap_control"); RET(s); }
IMP(opengl32, wglGetExtensionsStringEXT) { static u64 s; if (!s) s = (uptr)strdup("WGL_EXT_swap_control"); RET(s); }
IMP(opengl32, wglGetProcAddress) { u64 f = rt_dynamic_import("opengl32", GSTR(ARG(0))); if (!f && gl_stats) rt_log("OpenGL: wglGetProcAddress: no %s", GSTR(ARG(0))); RET(f); }
// the end of a frame: what was drawn is presented; the clock and the session move on
void gl_swap_buffers(u32 hdc) {
  (void)hdc;
  if (!gl.current) return;
  frame_start();   // (nothing was drawn: the buffers' size is still the window's)
  u32 bound = gl.fbo; if (bound) { gl.fbo = 0; draw_into_window(); }   // (a framebuffer object may be bound: the window is shown)
  if (!gl.pass_open) begin_pass(0);
  gl.frames++; stat.frames++;
  rt_gpu_present(gl.color_tex, gl.frames, 1);
  gl.pass_open = 0; view.sent = 0; gl.fbo = bound; gl.new_frame = 1;
  if (gl_stats && gl.frames % 100 == 0) rt_log("OpenGL frame %u: %llu draws (%llu left out), %llu vertices, %u pipelines, %u fragment stages, %llu texture bytes, %llu clears drawn, %llu copies of the window",
                                              gl.frames, stat.draws, stat.skipped, stat.vertices, pipeline_count, fragment_shader_count, stat.texture_bytes, stat.clears_drawn, stat.copies);
  if (gl_stats) {   // a frame that took long on the wall's clock: what it did (a hitch to look for)
    static double last; static u64 was[4]; static u32 was_pipes, was_fs;
    double now = host_now_us(); u64 is[4] = {stat.draws, stat.texture_bytes, stat.vertices, stat.copies};
    if (last && now - last > 100000) rt_log("OpenGL: frame %u took %.0f ms: %llu draws, %llu texture bytes, %llu vertices, %llu copies, %u pipelines and %u fragment stages made",
                                            gl.frames, (now - last) / 1000, is[0] - was[0], is[1] - was[1], is[2] - was[2], is[3] - was[3], pipeline_count - was_pipes, fragment_shader_count - was_fs);
    last = now; memcpy(was, is, sizeof was); was_pipes = pipeline_count; was_fs = fragment_shader_count;
  }
  rt_clock_advance_frame();
  session_frame(gl.frames);
}
IMP(opengl32, wglSwapBuffers) { gl_swap_buffers((u32)ARG(0)); RET(1); }
// a session's `shot` step (rt/input.c's hook, set when the context is first made current): the checkpoint line,
// and the frame just presented saved by the host
static void gl_session_shot(const char *name, u32 frame) {
  rt_log("checkpoint %s frame %u: %llu draws, %u pipelines", name, frame, stat.draws, pipeline_count);
  if (!rt_gpu_ring) return;
  char text[64]; int n = snprintf(text, sizeof text, "shot %s", name);
  u8 *p = rt_gpu_rec_begin(GPU_R_MARK, (u32)n); memcpy(p, text, (size_t)n); rt_gpu_rec_end();
}

// ---- the rest of OpenGL 1.1 and wgl: an app looks every function up; these say so once if called, and do nothing ----
// (each is the same: an app that calls one learns once, in the log, that it was not done)
static void stub(const char *name) { com_unsure("OpenGL: %s is not done", name); }
IMP(opengl32, glAccum) { static int t; if (!t++) stub("glAccum"); RET(0); }
IMP(opengl32, glBitmap) { static int t; if (!t++) stub("glBitmap"); RET(0); }
IMP(opengl32, glCallList) { static int t; if (!t++) stub("glCallList"); RET(0); }
IMP(opengl32, glCallLists) { static int t; if (!t++) stub("glCallLists"); RET(0); }
IMP(opengl32, glClearAccum) { static int t; if (!t++) stub("glClearAccum"); RET(0); }
IMP(opengl32, glClearIndex) { static int t; if (!t++) stub("glClearIndex"); RET(0); }
IMP(opengl32, glColor3b) { static int t; if (!t++) stub("glColor3b"); RET(0); }
IMP(opengl32, glColor3bv) { static int t; if (!t++) stub("glColor3bv"); RET(0); }
IMP(opengl32, glColor3dv) { static int t; if (!t++) stub("glColor3dv"); RET(0); }
IMP(opengl32, glColor3i) { static int t; if (!t++) stub("glColor3i"); RET(0); }
IMP(opengl32, glColor3iv) { static int t; if (!t++) stub("glColor3iv"); RET(0); }
IMP(opengl32, glColor3s) { static int t; if (!t++) stub("glColor3s"); RET(0); }
IMP(opengl32, glColor3sv) { static int t; if (!t++) stub("glColor3sv"); RET(0); }
IMP(opengl32, glColor3ui) { static int t; if (!t++) stub("glColor3ui"); RET(0); }
IMP(opengl32, glColor3uiv) { static int t; if (!t++) stub("glColor3uiv"); RET(0); }
IMP(opengl32, glColor3us) { static int t; if (!t++) stub("glColor3us"); RET(0); }
IMP(opengl32, glColor3usv) { static int t; if (!t++) stub("glColor3usv"); RET(0); }
IMP(opengl32, glColor4b) { static int t; if (!t++) stub("glColor4b"); RET(0); }
IMP(opengl32, glColor4bv) { static int t; if (!t++) stub("glColor4bv"); RET(0); }
IMP(opengl32, glColor4dv) { static int t; if (!t++) stub("glColor4dv"); RET(0); }
IMP(opengl32, glColor4i) { static int t; if (!t++) stub("glColor4i"); RET(0); }
IMP(opengl32, glColor4iv) { static int t; if (!t++) stub("glColor4iv"); RET(0); }
IMP(opengl32, glColor4s) { static int t; if (!t++) stub("glColor4s"); RET(0); }
IMP(opengl32, glColor4sv) { static int t; if (!t++) stub("glColor4sv"); RET(0); }
IMP(opengl32, glColor4ui) { static int t; if (!t++) stub("glColor4ui"); RET(0); }
IMP(opengl32, glColor4uiv) { static int t; if (!t++) stub("glColor4uiv"); RET(0); }
IMP(opengl32, glColor4us) { static int t; if (!t++) stub("glColor4us"); RET(0); }
IMP(opengl32, glColor4usv) { static int t; if (!t++) stub("glColor4usv"); RET(0); }
IMP(opengl32, glColorMaterial) { static int t; if (!t++) stub("glColorMaterial"); RET(0); }
IMP(opengl32, glCopyPixels) { static int t; if (!t++) stub("glCopyPixels"); RET(0); }
IMP(opengl32, glCopyTexImage1D) { static int t; if (!t++) stub("glCopyTexImage1D"); RET(0); }
IMP(opengl32, glCopyTexSubImage1D) { static int t; if (!t++) stub("glCopyTexSubImage1D"); RET(0); }
IMP(opengl32, glDeleteLists) { static int t; if (!t++) stub("glDeleteLists"); RET(0); }
IMP(opengl32, glEdgeFlag) { static int t; if (!t++) stub("glEdgeFlag"); RET(0); }
IMP(opengl32, glEdgeFlagPointer) { static int t; if (!t++) stub("glEdgeFlagPointer"); RET(0); }
IMP(opengl32, glEdgeFlagv) { static int t; if (!t++) stub("glEdgeFlagv"); RET(0); }
IMP(opengl32, glEndList) { static int t; if (!t++) stub("glEndList"); RET(0); }
IMP(opengl32, glEvalCoord1d) { static int t; if (!t++) stub("glEvalCoord1d"); RET(0); }
IMP(opengl32, glEvalCoord1dv) { static int t; if (!t++) stub("glEvalCoord1dv"); RET(0); }
IMP(opengl32, glEvalCoord1f) { static int t; if (!t++) stub("glEvalCoord1f"); RET(0); }
IMP(opengl32, glEvalCoord1fv) { static int t; if (!t++) stub("glEvalCoord1fv"); RET(0); }
IMP(opengl32, glEvalCoord2d) { static int t; if (!t++) stub("glEvalCoord2d"); RET(0); }
IMP(opengl32, glEvalCoord2dv) { static int t; if (!t++) stub("glEvalCoord2dv"); RET(0); }
IMP(opengl32, glEvalCoord2f) { static int t; if (!t++) stub("glEvalCoord2f"); RET(0); }
IMP(opengl32, glEvalCoord2fv) { static int t; if (!t++) stub("glEvalCoord2fv"); RET(0); }
IMP(opengl32, glEvalMesh1) { static int t; if (!t++) stub("glEvalMesh1"); RET(0); }
IMP(opengl32, glEvalMesh2) { static int t; if (!t++) stub("glEvalMesh2"); RET(0); }
IMP(opengl32, glEvalPoint1) { static int t; if (!t++) stub("glEvalPoint1"); RET(0); }
IMP(opengl32, glEvalPoint2) { static int t; if (!t++) stub("glEvalPoint2"); RET(0); }
IMP(opengl32, glFeedbackBuffer) { static int t; if (!t++) stub("glFeedbackBuffer"); RET(0); }
IMP(opengl32, glGenLists) { static int t; if (!t++) stub("glGenLists"); RET(0); }
IMP(opengl32, glGetClipPlane) { static int t; if (!t++) stub("glGetClipPlane"); RET(0); }
IMP(opengl32, glGetLightfv) { static int t; if (!t++) stub("glGetLightfv"); RET(0); }
IMP(opengl32, glGetLightiv) { static int t; if (!t++) stub("glGetLightiv"); RET(0); }
IMP(opengl32, glGetMapdv) { static int t; if (!t++) stub("glGetMapdv"); RET(0); }
IMP(opengl32, glGetMapfv) { static int t; if (!t++) stub("glGetMapfv"); RET(0); }
IMP(opengl32, glGetMapiv) { static int t; if (!t++) stub("glGetMapiv"); RET(0); }
IMP(opengl32, glGetMaterialfv) { static int t; if (!t++) stub("glGetMaterialfv"); RET(0); }
IMP(opengl32, glGetMaterialiv) { static int t; if (!t++) stub("glGetMaterialiv"); RET(0); }
IMP(opengl32, glGetPixelMapfv) { static int t; if (!t++) stub("glGetPixelMapfv"); RET(0); }
IMP(opengl32, glGetPixelMapuiv) { static int t; if (!t++) stub("glGetPixelMapuiv"); RET(0); }
IMP(opengl32, glGetPixelMapusv) { static int t; if (!t++) stub("glGetPixelMapusv"); RET(0); }
IMP(opengl32, glGetPointerv) { static int t; if (!t++) stub("glGetPointerv"); RET(0); }
IMP(opengl32, glGetPolygonStipple) { static int t; if (!t++) stub("glGetPolygonStipple"); RET(0); }
IMP(opengl32, glGetTexEnvfv) { static int t; if (!t++) stub("glGetTexEnvfv"); RET(0); }
IMP(opengl32, glGetTexEnviv) { static int t; if (!t++) stub("glGetTexEnviv"); RET(0); }
IMP(opengl32, glGetTexGendv) { static int t; if (!t++) stub("glGetTexGendv"); RET(0); }
IMP(opengl32, glGetTexGenfv) { static int t; if (!t++) stub("glGetTexGenfv"); RET(0); }
IMP(opengl32, glGetTexGeniv) { static int t; if (!t++) stub("glGetTexGeniv"); RET(0); }
IMP(opengl32, glIndexMask) { static int t; if (!t++) stub("glIndexMask"); RET(0); }
IMP(opengl32, glIndexPointer) { static int t; if (!t++) stub("glIndexPointer"); RET(0); }
IMP(opengl32, glIndexd) { static int t; if (!t++) stub("glIndexd"); RET(0); }
IMP(opengl32, glIndexdv) { static int t; if (!t++) stub("glIndexdv"); RET(0); }
IMP(opengl32, glIndexf) { static int t; if (!t++) stub("glIndexf"); RET(0); }
IMP(opengl32, glIndexfv) { static int t; if (!t++) stub("glIndexfv"); RET(0); }
IMP(opengl32, glIndexi) { static int t; if (!t++) stub("glIndexi"); RET(0); }
IMP(opengl32, glIndexiv) { static int t; if (!t++) stub("glIndexiv"); RET(0); }
IMP(opengl32, glIndexs) { static int t; if (!t++) stub("glIndexs"); RET(0); }
IMP(opengl32, glIndexsv) { static int t; if (!t++) stub("glIndexsv"); RET(0); }
IMP(opengl32, glIndexub) { static int t; if (!t++) stub("glIndexub"); RET(0); }
IMP(opengl32, glIndexubv) { static int t; if (!t++) stub("glIndexubv"); RET(0); }
IMP(opengl32, glInitNames) { static int t; if (!t++) stub("glInitNames"); RET(0); }
IMP(opengl32, glInterleavedArrays) { static int t; if (!t++) stub("glInterleavedArrays"); RET(0); }
IMP(opengl32, glIsList) { static int t; if (!t++) stub("glIsList"); RET(0); }
IMP(opengl32, glLightModelf) { static int t; if (!t++) stub("glLightModelf"); RET(0); }
IMP(opengl32, glLightModelfv) { static int t; if (!t++) stub("glLightModelfv"); RET(0); }
IMP(opengl32, glLightModeli) { static int t; if (!t++) stub("glLightModeli"); RET(0); }
IMP(opengl32, glLightModeliv) { static int t; if (!t++) stub("glLightModeliv"); RET(0); }
IMP(opengl32, glLightf) { static int t; if (!t++) stub("glLightf"); RET(0); }
IMP(opengl32, glLightfv) { static int t; if (!t++) stub("glLightfv"); RET(0); }
IMP(opengl32, glLighti) { static int t; if (!t++) stub("glLighti"); RET(0); }
IMP(opengl32, glLightiv) { static int t; if (!t++) stub("glLightiv"); RET(0); }
IMP(opengl32, glLineStipple) { static int t; if (!t++) stub("glLineStipple"); RET(0); }
IMP(opengl32, glListBase) { static int t; if (!t++) stub("glListBase"); RET(0); }
IMP(opengl32, glLoadName) { static int t; if (!t++) stub("glLoadName"); RET(0); }
IMP(opengl32, glLogicOp) { static int t; if (!t++) stub("glLogicOp"); RET(0); }
IMP(opengl32, glMap1d) { static int t; if (!t++) stub("glMap1d"); RET(0); }
IMP(opengl32, glMap1f) { static int t; if (!t++) stub("glMap1f"); RET(0); }
IMP(opengl32, glMap2d) { static int t; if (!t++) stub("glMap2d"); RET(0); }
IMP(opengl32, glMap2f) { static int t; if (!t++) stub("glMap2f"); RET(0); }
IMP(opengl32, glMapGrid1d) { static int t; if (!t++) stub("glMapGrid1d"); RET(0); }
IMP(opengl32, glMapGrid1f) { static int t; if (!t++) stub("glMapGrid1f"); RET(0); }
IMP(opengl32, glMapGrid2d) { static int t; if (!t++) stub("glMapGrid2d"); RET(0); }
IMP(opengl32, glMapGrid2f) { static int t; if (!t++) stub("glMapGrid2f"); RET(0); }
IMP(opengl32, glMaterialf) { static int t; if (!t++) stub("glMaterialf"); RET(0); }
IMP(opengl32, glMaterialfv) { static int t; if (!t++) stub("glMaterialfv"); RET(0); }
IMP(opengl32, glMateriali) { static int t; if (!t++) stub("glMateriali"); RET(0); }
IMP(opengl32, glMaterialiv) { static int t; if (!t++) stub("glMaterialiv"); RET(0); }
IMP(opengl32, glNewList) { static int t; if (!t++) stub("glNewList"); RET(0); }
IMP(opengl32, glNormal3b) { static int t; if (!t++) stub("glNormal3b"); RET(0); }
IMP(opengl32, glNormal3bv) { static int t; if (!t++) stub("glNormal3bv"); RET(0); }
IMP(opengl32, glNormal3d) { static int t; if (!t++) stub("glNormal3d"); RET(0); }
IMP(opengl32, glNormal3dv) { static int t; if (!t++) stub("glNormal3dv"); RET(0); }
IMP(opengl32, glNormal3i) { static int t; if (!t++) stub("glNormal3i"); RET(0); }
IMP(opengl32, glNormal3iv) { static int t; if (!t++) stub("glNormal3iv"); RET(0); }
IMP(opengl32, glNormal3s) { static int t; if (!t++) stub("glNormal3s"); RET(0); }
IMP(opengl32, glNormal3sv) { static int t; if (!t++) stub("glNormal3sv"); RET(0); }
IMP(opengl32, glPassThrough) { static int t; if (!t++) stub("glPassThrough"); RET(0); }
IMP(opengl32, glPixelMapfv) { static int t; if (!t++) stub("glPixelMapfv"); RET(0); }
IMP(opengl32, glPixelMapuiv) { static int t; if (!t++) stub("glPixelMapuiv"); RET(0); }
IMP(opengl32, glPixelMapusv) { static int t; if (!t++) stub("glPixelMapusv"); RET(0); }
IMP(opengl32, glPolygonStipple) { static int t; if (!t++) stub("glPolygonStipple"); RET(0); }
IMP(opengl32, glPopClientAttrib) { static int t; if (!t++) stub("glPopClientAttrib"); RET(0); }
IMP(opengl32, glPopName) { static int t; if (!t++) stub("glPopName"); RET(0); }
IMP(opengl32, glPushClientAttrib) { static int t; if (!t++) stub("glPushClientAttrib"); RET(0); }
IMP(opengl32, glPushName) { static int t; if (!t++) stub("glPushName"); RET(0); }
IMP(opengl32, glRasterPos2dv) { static int t; if (!t++) stub("glRasterPos2dv"); RET(0); }
IMP(opengl32, glRasterPos2fv) { static int t; if (!t++) stub("glRasterPos2fv"); RET(0); }
IMP(opengl32, glRasterPos2iv) { static int t; if (!t++) stub("glRasterPos2iv"); RET(0); }
IMP(opengl32, glRasterPos2s) { static int t; if (!t++) stub("glRasterPos2s"); RET(0); }
IMP(opengl32, glRasterPos2sv) { static int t; if (!t++) stub("glRasterPos2sv"); RET(0); }
IMP(opengl32, glRasterPos3d) { static int t; if (!t++) stub("glRasterPos3d"); RET(0); }
IMP(opengl32, glRasterPos3dv) { static int t; if (!t++) stub("glRasterPos3dv"); RET(0); }
IMP(opengl32, glRasterPos3fv) { static int t; if (!t++) stub("glRasterPos3fv"); RET(0); }
IMP(opengl32, glRasterPos3i) { static int t; if (!t++) stub("glRasterPos3i"); RET(0); }
IMP(opengl32, glRasterPos3iv) { static int t; if (!t++) stub("glRasterPos3iv"); RET(0); }
IMP(opengl32, glRasterPos3s) { static int t; if (!t++) stub("glRasterPos3s"); RET(0); }
IMP(opengl32, glRasterPos3sv) { static int t; if (!t++) stub("glRasterPos3sv"); RET(0); }
IMP(opengl32, glRasterPos4d) { static int t; if (!t++) stub("glRasterPos4d"); RET(0); }
IMP(opengl32, glRasterPos4dv) { static int t; if (!t++) stub("glRasterPos4dv"); RET(0); }
IMP(opengl32, glRasterPos4f) { static int t; if (!t++) stub("glRasterPos4f"); RET(0); }
IMP(opengl32, glRasterPos4fv) { static int t; if (!t++) stub("glRasterPos4fv"); RET(0); }
IMP(opengl32, glRasterPos4i) { static int t; if (!t++) stub("glRasterPos4i"); RET(0); }
IMP(opengl32, glRasterPos4iv) { static int t; if (!t++) stub("glRasterPos4iv"); RET(0); }
IMP(opengl32, glRasterPos4s) { static int t; if (!t++) stub("glRasterPos4s"); RET(0); }
IMP(opengl32, glRasterPos4sv) { static int t; if (!t++) stub("glRasterPos4sv"); RET(0); }
IMP(opengl32, glRectd) { static int t; if (!t++) stub("glRectd"); RET(0); }
IMP(opengl32, glRectdv) { static int t; if (!t++) stub("glRectdv"); RET(0); }
IMP(opengl32, glRectf) { static int t; if (!t++) stub("glRectf"); RET(0); }
IMP(opengl32, glRectfv) { static int t; if (!t++) stub("glRectfv"); RET(0); }
IMP(opengl32, glRecti) { static int t; if (!t++) stub("glRecti"); RET(0); }
IMP(opengl32, glRectiv) { static int t; if (!t++) stub("glRectiv"); RET(0); }
IMP(opengl32, glRects) { static int t; if (!t++) stub("glRects"); RET(0); }
IMP(opengl32, glRectsv) { static int t; if (!t++) stub("glRectsv"); RET(0); }
IMP(opengl32, glRenderMode) { static int t; if (!t++) stub("glRenderMode"); RET(0); }
IMP(opengl32, glSelectBuffer) { static int t; if (!t++) stub("glSelectBuffer"); RET(0); }
IMP(opengl32, glTexCoord1d) { static int t; if (!t++) stub("glTexCoord1d"); RET(0); }
IMP(opengl32, glTexCoord1dv) { static int t; if (!t++) stub("glTexCoord1dv"); RET(0); }
IMP(opengl32, glTexCoord1f) { static int t; if (!t++) stub("glTexCoord1f"); RET(0); }
IMP(opengl32, glTexCoord1fv) { static int t; if (!t++) stub("glTexCoord1fv"); RET(0); }
IMP(opengl32, glTexCoord1i) { static int t; if (!t++) stub("glTexCoord1i"); RET(0); }
IMP(opengl32, glTexCoord1iv) { static int t; if (!t++) stub("glTexCoord1iv"); RET(0); }
IMP(opengl32, glTexCoord1s) { static int t; if (!t++) stub("glTexCoord1s"); RET(0); }
IMP(opengl32, glTexCoord1sv) { static int t; if (!t++) stub("glTexCoord1sv"); RET(0); }
IMP(opengl32, glTexCoord2dv) { static int t; if (!t++) stub("glTexCoord2dv"); RET(0); }
IMP(opengl32, glTexCoord2iv) { static int t; if (!t++) stub("glTexCoord2iv"); RET(0); }
IMP(opengl32, glTexCoord2s) { static int t; if (!t++) stub("glTexCoord2s"); RET(0); }
IMP(opengl32, glTexCoord2sv) { static int t; if (!t++) stub("glTexCoord2sv"); RET(0); }
IMP(opengl32, glTexCoord3d) { static int t; if (!t++) stub("glTexCoord3d"); RET(0); }
IMP(opengl32, glTexCoord3dv) { static int t; if (!t++) stub("glTexCoord3dv"); RET(0); }
IMP(opengl32, glTexCoord3i) { static int t; if (!t++) stub("glTexCoord3i"); RET(0); }
IMP(opengl32, glTexCoord3iv) { static int t; if (!t++) stub("glTexCoord3iv"); RET(0); }
IMP(opengl32, glTexCoord3s) { static int t; if (!t++) stub("glTexCoord3s"); RET(0); }
IMP(opengl32, glTexCoord3sv) { static int t; if (!t++) stub("glTexCoord3sv"); RET(0); }
IMP(opengl32, glTexCoord4d) { static int t; if (!t++) stub("glTexCoord4d"); RET(0); }
IMP(opengl32, glTexCoord4dv) { static int t; if (!t++) stub("glTexCoord4dv"); RET(0); }
IMP(opengl32, glTexCoord4f) { static int t; if (!t++) stub("glTexCoord4f"); RET(0); }
IMP(opengl32, glTexCoord4fv) { static int t; if (!t++) stub("glTexCoord4fv"); RET(0); }
IMP(opengl32, glTexCoord4i) { static int t; if (!t++) stub("glTexCoord4i"); RET(0); }
IMP(opengl32, glTexCoord4iv) { static int t; if (!t++) stub("glTexCoord4iv"); RET(0); }
IMP(opengl32, glTexCoord4s) { static int t; if (!t++) stub("glTexCoord4s"); RET(0); }
IMP(opengl32, glTexCoord4sv) { static int t; if (!t++) stub("glTexCoord4sv"); RET(0); }
IMP(opengl32, glTexImage1D) { static int t; if (!t++) stub("glTexImage1D"); RET(0); }
IMP(opengl32, glTexSubImage1D) { static int t; if (!t++) stub("glTexSubImage1D"); RET(0); }
IMP(opengl32, glVertex2dv) { static int t; if (!t++) stub("glVertex2dv"); RET(0); }
IMP(opengl32, glVertex2sv) { static int t; if (!t++) stub("glVertex2sv"); RET(0); }
IMP(opengl32, glVertex3iv) { static int t; if (!t++) stub("glVertex3iv"); RET(0); }
IMP(opengl32, glVertex3s) { static int t; if (!t++) stub("glVertex3s"); RET(0); }
IMP(opengl32, glVertex3sv) { static int t; if (!t++) stub("glVertex3sv"); RET(0); }
IMP(opengl32, glVertex4d) { static int t; if (!t++) stub("glVertex4d"); RET(0); }
IMP(opengl32, glVertex4dv) { static int t; if (!t++) stub("glVertex4dv"); RET(0); }
IMP(opengl32, glVertex4i) { static int t; if (!t++) stub("glVertex4i"); RET(0); }
IMP(opengl32, glVertex4iv) { static int t; if (!t++) stub("glVertex4iv"); RET(0); }
IMP(opengl32, glVertex4s) { static int t; if (!t++) stub("glVertex4s"); RET(0); }
IMP(opengl32, glVertex4sv) { static int t; if (!t++) stub("glVertex4sv"); RET(0); }
IMP(opengl32, wglChoosePixelFormat) { static int t; if (!t++) stub("wglChoosePixelFormat"); RET(0); }
IMP(opengl32, wglCopyContext) { static int t; if (!t++) stub("wglCopyContext"); RET(0); }
IMP(opengl32, wglCreateLayerContext) { static int t; if (!t++) stub("wglCreateLayerContext"); RET(0); }
IMP(opengl32, wglDescribeLayerPlane) { static int t; if (!t++) stub("wglDescribeLayerPlane"); RET(0); }
IMP(opengl32, wglDescribePixelFormat) { static int t; if (!t++) stub("wglDescribePixelFormat"); RET(0); }
IMP(opengl32, wglGetLayerPaletteEntries) { static int t; if (!t++) stub("wglGetLayerPaletteEntries"); RET(0); }
IMP(opengl32, wglGetPixelFormat) { static int t; if (!t++) stub("wglGetPixelFormat"); RET(0); }
IMP(opengl32, wglRealizeLayerPalette) { static int t; if (!t++) stub("wglRealizeLayerPalette"); RET(0); }
IMP(opengl32, wglSetLayerPaletteEntries) { static int t; if (!t++) stub("wglSetLayerPaletteEntries"); RET(0); }
IMP(opengl32, wglSetPixelFormat) { static int t; if (!t++) stub("wglSetPixelFormat"); RET(0); }
IMP(opengl32, wglSwapLayerBuffers) { static int t; if (!t++) stub("wglSwapLayerBuffers"); RET(0); }
IMP(opengl32, wglUseFontBitmapsA) { static int t; if (!t++) stub("wglUseFontBitmapsA"); RET(0); }
IMP(opengl32, wglUseFontOutlinesA) { static int t; if (!t++) stub("wglUseFontOutlinesA"); RET(0); }
