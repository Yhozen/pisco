// SPDX-License-Identifier: GPL-2.0-or-later
// OpenGL 2.1 for 64-bit Windows programs (opengl32.dll), as a program that draws with GLSL shaders uses it: on the GPU
// ring's explicit records (rt/d3d12_cmd.h), as the 32-bit runtime's OpenGL is (rt/windows-x86/opengl32.c). No OpenGL is
// underneath. Shaders are translated to WGSL when the program is linked (gl_glsl.c).
//
// Here: shaders and programs, vertex attributes from the program's memory or buffer objects, 2D textures of 8-bit formats with
// mipmaps, framebuffer objects with a texture's first level and a depth buffer, blending, the depth test, the scissor, clears,
// glReadPixels. A line and a point are a pixel wide, and glGet's ranges of their widths say so.
// Not here: the fixed-function pipeline (glBegin, matrices, lights, texture environments: a draw without a program),
// the stencil test, other targets than GL_TEXTURE_2D, glBlitFramebuffer. GetProcAddress answers 0 for a function that is not
// here, and a call here with something that is not done says so once (in strict mode the run stops there).
//
// ---- where OpenGL and WebGPU differ ----
//  Window y       OpenGL's rows count from the bottom, WebGPU's from the top. The window is drawn upright, as WebGPU has it:
//                 the viewport, the scissor and glReadPixels' rows are turned over. A texture's first row is the one OpenGL was
//                 given first, at t = 0; what is drawn into a texture has to have its bottom there, so a pass on one is drawn
//                 upside down (view.fix, the front face with it).
//  Clip space     z from -w to w is made 0 to w by the vertex stage (gl_glsl.c). A viewport that reaches past its target is cut
//                 to it, and view.fix keeps OpenGL's mapping. glDepthRange may put the far end first; WebGPU's viewport may not:
//                 the vertex stage turns z over then (view.fix[4], [5]).
//  A texture      WebGPU draws into one only when it was made for that, with all its levels. One the app gives pixels becomes such
//                 a one when it is first drawn into or its mipmaps are made: a new texture, the old one's levels drawn into it (remake).
//  No alpha       WebGPU has no format of three 8-bit components. A GL_RGB texture is RGBA with alpha 1, and no draw writes its alpha.
//  Contexts       each has objects and state of its own (wglShareLists of two is not done). They go with the context. The ring's
//                 pass and viewport are one for all of them: a context whose turn it is again begins its own anew (turn).
//  A frame        what was drawn stays in the window's buffers after SwapBuffers.
#include <math.h>
#include "gl_glsl.h"
#include "../windows/com.h"
#include "../gpu_ring.h"

#define UNSURE_ONCE(...) do { static int told_; if (!told_++) com_unsure(__VA_ARGS__); } while (0)
void rt_window_size(u64 h, u32 *w, u32 *ht);                          // rt/gdk/window.c
void rt_desktop_present(u32 resource, u64 frame, u32 interval);       // rt/windows/dxgi_swapchain.c
Object *rt_thread_object(u32 id);                                     // rt/process.c
u64 gdi_dc_window(u64 dc);                                            // gdi32.c: the window a GetDC gave it for, or 0
static u32 bits_of(float f) { u32 v; memcpy(&v, &f, 4); return v; }

enum {
  GL_POINTS = 0, GL_LINES, GL_LINE_LOOP, GL_LINE_STRIP, GL_TRIANGLES, GL_TRIANGLE_STRIP, GL_TRIANGLE_FAN, GL_QUADS, GL_QUAD_STRIP, GL_POLYGON,
  GL_INVALID_ENUM = 0x500, GL_INVALID_VALUE, GL_INVALID_OPERATION, GL_OUT_OF_MEMORY = 0x505, GL_INVALID_FRAMEBUFFER_OPERATION,
  GL_NEVER = 0x200, GL_FRONT = 0x404, GL_BACK, GL_FRONT_AND_BACK = 0x408, GL_CW = 0x900, GL_CCW,
  GL_CULL_FACE = 0xB44, GL_DEPTH_TEST = 0xB71, GL_DITHER = 0xBD0, GL_BLEND = 0xBE2, GL_SCISSOR_TEST = 0xC11, GL_TEXTURE_2D = 0xDE1, GL_POLYGON_OFFSET_FILL = 0x8037, GL_MULTISAMPLE = 0x809D,
  GL_BYTE = 0x1400, GL_UNSIGNED_BYTE, GL_SHORT, GL_UNSIGNED_SHORT, GL_INT, GL_UNSIGNED_INT, GL_FLOAT,
  GL_ALPHA = 0x1906, GL_RGB, GL_RGBA, GL_LUMINANCE, GL_LUMINANCE_ALPHA, GL_BGR = 0x80E0, GL_BGRA,
  GL_NEAREST = 0x2600, GL_LINEAR, GL_NEAREST_MIPMAP_NEAREST = 0x2700, GL_NEAREST_MIPMAP_LINEAR = 0x2702, GL_LINEAR_MIPMAP_LINEAR, GL_REPEAT = 0x2901, GL_MIRRORED_REPEAT = 0x8370,
  GL_DEPTH_BUFFER_BIT = 0x100, GL_STENCIL_BUFFER_BIT = 0x400, GL_COLOR_BUFFER_BIT = 0x4000,
  GL_ARRAY_BUFFER = 0x8892, GL_ELEMENT_ARRAY_BUFFER, GL_FRAGMENT_SHADER = 0x8B30, GL_VERTEX_SHADER,
  GL_FRAMEBUFFER = 0x8D40, GL_RENDERBUFFER, GL_COLOR_ATTACHMENT0 = 0x8CE0, GL_DEPTH_ATTACHMENT = 0x8D00, GL_STENCIL_ATTACHMENT = 0x8D20, GL_DEPTH_STENCIL_ATTACHMENT = 0x821A,
};
enum { UNITS = 16, ATTRIBS = GL_GLSL_ATTRIBS, TEXTURE_MOST = 8192, LOG = 256, ATTACHED = 4 };
enum { DXGI_RGBA32F = 2, DXGI_RGBA8 = 28, DXGI_D24S8 = 45, DXGI_BGRA8 = 87 };

// ---- the GPU side: ids and records ----
static u32 next_id = 0x50000000u;   // apart from the other front ends' ids
static u32 new_id(void) { return __atomic_fetch_add(&next_id, 1, __ATOMIC_RELAXED); }
static void rec(u32 op, const u32 *w, u32 n) { u8 *p = rt_gpu_rec_begin(op, 4 * n); memcpy(p, w, 4 * n); rt_gpu_rec_end_quiet(); }
enum { IS_TARGET = 1, IS_DEPTH = 2 };
enum { TARGET_ALONE = IS_TARGET | GPU_RESOURCE_SCALABLE };   // a target with one level: the host may draw it larger (docs/rendering.md)
static u32 resource(u32 dim, u32 format, u32 width, u32 height, u32 levels, u32 flags) {
  u32 w[14] = {new_id(), dim, format, width, 0, height, 1, levels, 1, flags, 1, 0, 0, 0};
  rec(GPU_R_RESOURCE, w, 14); return w[0];
}
static void destroy(u32 *id) { if (*id) rec(GPU_R_DESTROY, id, 1); *id = 0; }
static void write_buffer(u32 id, u32 offset, const void *src, u32 bytes, u32 mode) {   // in pieces the ring takes
  for (u32 at = 0, n; at < bytes; at += n) {
    n = bytes - at < (4u << 20) ? bytes - at : 4u << 20; u32 padded = (n + 3) & ~3u;
    u8 *p = rt_gpu_rec_begin(GPU_R_WRITE_BUFFER, 16 + padded); u32 *w = (u32 *)p;
    w[0] = id; w[1] = offset + at; w[2] = padded; w[3] = at ? GPU_WRITE_APPEND : mode; memcpy(p + 16, (const u8 *)src + at, n); rt_gpu_rec_end_quiet();
  }
}
static u32 shader_record(const char *text, size_t len) {
  u8 *p = rt_gpu_rec_begin(GPU_R_SHADER, 8 + (u32)len); u32 *w = (u32 *)p, id = new_id();
  w[0] = id; w[1] = (u32)len; memcpy(p + 8, text, len); rt_gpu_rec_end_quiet(); return id;
}

// ---- a context: its objects, by name, and its state ----
typedef struct { void **at; u32 cap; } Table;
// levels: the GPU's texture has; defined, pixels: a bit for each level the app gave a size, and each with something in it;
// most: GL_TEXTURE_MAX_LEVEL; most_lod: GL_TEXTURE_MAX_LOD; own: GL_GENERATE_MIPMAP; keep: what its format keeps (kept)
typedef struct { u32 gpu, w, h, flags, levels, defined, pixels, min, mag, wrap_s, wrap_t, most, samp; float most_lod; int own, keep; } Tex;
typedef struct { u8 *data; u64 size; u32 usage; int mapped; } Buf;
typedef struct { u32 gpu, w, h; u8 bound; } Rbuf;   // bound: it was once. A name only generated is no object yet (glIsRenderbuffer)
typedef struct { u32 tex, rb; u8 bound; } Fbo;   // names of a texture (its colour) and a renderbuffer (its depth)
typedef struct { u8 kind, compiled, gone; int refs; char *text, *log, *taken; } Shader;    // kind: 1; gone: deleted while a program has it; taken: the text of its last compilation, which a link takes
typedef struct { GlslProgram info; u32 vs, fs; float slots[GL_GLSL_SLOTS][4]; } Exe;   // what a link made
typedef struct {
  u8 kind, linked, gone; char log[LOG];                                             // kind: 2; linked: the last link succeeded; gone: deleted while in use
  u32 attached[ATTACHED]; GlslProgram bound; Exe *exe;                              // exe: of the last link that did. The program in use goes on with it
} Program;
typedef struct { int on, normalized; u32 size, type, stride, buffer; u64 ptr; float value[4]; } Attrib;   // value: what every vertex has while the array is off
typedef struct { u32 vs, fs, color; u8 depth, topology, cull, front, mask, blend, src, dst, op, src_a, dst_a, op_a, compare, write, samplers, pad; u16 attribs, block; s32 bias; u32 slope; } PipelineKey;
_Static_assert(sizeof(PipelineKey) == 40, "PipelineKey has no hidden padding");
typedef struct { PipelineKey key; u32 id; } Pipeline;
typedef struct { u32 key, most, id; } Sampler;
typedef struct {
  u64 handle, dc, window; int threads; u32 thread;   // threads: 1 while it is current; thread: whose
  u32 color, depth, width, height;        // the window's buffers (window_buffers)
  Table textures, buffers, rbufs, fbos, shaders;   // (shaders: programs too, as OpenGL numbers them together)
  Tex unnamed;
  u32 error, active, bound[UNITS], array_buffer, element_buffer, fbo, rbuf, program;
  int blend, depth_test, cull, scissor, offset, depth_mask; u8 mask;
  u32 src, dst, src_a, dst_a, eq, eq_a, depth_func, cull_face, front_face; float offset_factor, offset_units;
  s32 vp[4], sc[4]; int vp_set; double near, far, clear_depth; float clear[4]; u32 clear_stencil;
  Attrib attrib[ATTRIBS]; u32 unpack_alignment, pack_alignment, unpack_row;
  u32 pass_color, pass_depth;             // the pass that is open is on these; 0: none
  struct { int sent, flip; s32 v[4], s[4]; u32 w, h; double n, f; float fix[8]; } view;   // fix: the vertex stage's `view` and `depth` (gl_glsl.h)
  Pipeline *pipelines; u32 pipeline_count; Sampler *samplers; u32 sampler_count;
  u32 vb, vb_at, vb_size, ib, ib_at, ib_size, black;
  u64 frames, draws, skipped, vertices, texture_bytes;
} Gl;
static _Thread_local Gl *gl;   // the thread's current context
static int gl_stats;
static void error_is(u32 e) { if (!gl->error) gl->error = e; }
// The ring's pass and viewport belong to the context that recorded last. A context takes its turn to record a pass, a viewport and
// what is drawn there, so nothing of another's comes between them
static pthread_mutex_t ring_turn = PTHREAD_MUTEX_INITIALIZER; static Gl *ring_owner;
static void turn_taken(Gl *by) { pthread_mutex_lock(&ring_turn); if (ring_owner != by) { ring_owner = by; if (by) { by->pass_color = by->pass_depth = 0; by->view.sent = 0; } } }   // (by: 0 for a thread with no context)
static void turn(void) { turn_taken(gl); }
static void turn_over(void) { pthread_mutex_unlock(&ring_turn); }
#define CURRENT if (!gl) return
#define CURRENT_OR(v) if (!gl) { RET(v); return; }

static void *named(const Table *t, u32 name) { return name && name < t->cap ? t->at[name] : 0; }
static void **slot_of(Table *t, u32 name) {
  if (name >= (1u << 22)) { UNSURE_ONCE("OpenGL: an object's name %u", name); return 0; }
  if (name >= t->cap) { u32 n = t->cap ? t->cap : 256; while (n <= name) n *= 2; void **a = realloc(t->at, n * sizeof *a); if (!a) return 0; memset(a + t->cap, 0, (n - t->cap) * sizeof *a); t->at = a; t->cap = n; }
  return &t->at[name];
}
static void *object(Table *t, u32 name, size_t size) { void **s = slot_of(t, name); if (s && !*s) *s = calloc(1, size); return s ? *s : 0; }
static u32 free_name(const Table *t) { u32 n = 1; while (n < t->cap && t->at[n]) n++; return n; }
static void generate(Cpu *c, Table *t, size_t size) {
  s32 n = (s32)ARG(0); u64 out = ARG(1); if (n < 0) { error_is(GL_INVALID_VALUE); return; }
  u32 name = 0; for (s32 i = 0; i < n; i++) { if (!name || (name < t->cap && t->at[name])) name = free_name(t); object(t, name, size); M32(out + 4 * (u64)i) = name++; }
}
static Tex *tex_make(u32 name) { Tex *t = object(&gl->textures, name, sizeof *t); if (t && !t->min) { t->min = GL_NEAREST_MIPMAP_LINEAR; t->mag = GL_LINEAR; t->wrap_s = t->wrap_t = GL_REPEAT; t->most = 1000; t->most_lod = 1000; } return t; }
static Tex *bound_texture(void) { u32 n = gl->bound[gl->active]; return n ? tex_make(n) : &gl->unnamed; }

// ---- what is drawn into ----
typedef struct { u32 color, depth, format, w, h; int flip; Tex *tex; u8 all; } Target;   // flip: a texture, drawn upside down (above); all: the components it has, as a write mask
// The window's buffers are the window's: every context that draws into it finds what is there, and they go with it
typedef struct Surface { struct Surface *next; u64 window; u32 color, depth, width, height; } Surface;
static Surface *surfaces; static pthread_mutex_t surfaces_lock = PTHREAD_MUTEX_INITIALIZER;
static void window_buffers(void) {   // the context's window's, as large as the window is now
  pthread_mutex_lock(&surfaces_lock); Surface *s = surfaces; while (s && s->window != gl->window) s = s->next;
  if (!s) { s = calloc(1, sizeof *s); if (!s) rt_fatal("OpenGL: no memory for a window"); s->window = gl->window; s->next = surfaces; surfaces = s; }
  u32 w = 0, h = 0; rt_window_size(s->window, &w, &h); if (!w || !h) { w = s->width ? s->width : 1; h = s->height ? s->height : 1; }
  if (!s->color || w != s->width || h != s->height) {
    destroy(&s->color); destroy(&s->depth); s->width = w; s->height = h;
    s->color = resource(2, DXGI_BGRA8, w, h, 1, TARGET_ALONE); s->depth = resource(2, DXGI_D24S8, w, h, 1, IS_DEPTH | GPU_RESOURCE_SCALABLE);
    if (rt_trace) rt_log("OpenGL: the window's buffers are %ux%u", w, h);
  }
  gl->color = s->color; gl->depth = s->depth; gl->width = w; gl->height = h; pthread_mutex_unlock(&surfaces_lock);
  if (!gl->vp_set) { gl->vp_set = 1; gl->vp[2] = gl->sc[2] = (s32)w; gl->vp[3] = gl->sc[3] = (s32)h; }   // (OpenGL: the window's size when the context is first made current)
}
enum { KEEPS_ALL = 0, KEEPS_ALPHA, KEEPS_RGB, KEEPS_LUMINANCE, KEEPS_LUMINANCE_ALPHA };
static void drawable(Tex *t);
static u32 fbo_status(void) {
  if (!gl->fbo) return 0x8CD5;   // GL_FRAMEBUFFER_COMPLETE
  Fbo *f = named(&gl->fbos, gl->fbo); Tex *t = f ? named(&gl->textures, f->tex) : 0; Rbuf *r = f ? named(&gl->rbufs, f->rb) : 0;
  if (!f || (!f->tex && !f->rb)) return 0x8CD7;                                         // no attachment
  if (!t || !t->gpu || (f->rb && (!r || !r->gpu))) return 0x8CD6;                      // an incomplete one (a depth buffer alone is not done)
  if (t->keep != KEEPS_ALL && t->keep != KEEPS_RGB) return 0x8CDD;                     // GL_FRAMEBUFFER_UNSUPPORTED: OpenGL leaves these formats to the implementation
  if (r && (r->w != t->w || r->h != t->h)) return 0x8CDD;                              // (OpenGL draws into the part they share; not done)
  return 0x8CD5;
}
static int target(Target *o) {
  if (!gl->fbo) { window_buffers(); *o = (Target){gl->color, gl->depth, DXGI_BGRA8, gl->width, gl->height, 0, 0, 15}; return 1; }
  if (fbo_status() != 0x8CD5) { error_is(GL_INVALID_FRAMEBUFFER_OPERATION); return 0; }
  Fbo *f = named(&gl->fbos, gl->fbo); Tex *t = named(&gl->textures, f->tex); Rbuf *r = named(&gl->rbufs, f->rb); drawable(t);
  *o = (Target){t->gpu, r ? r->gpu : 0, DXGI_RGBA8, t->w, t->h, 1, t, t->keep == KEEPS_RGB ? 7 : 15}; return 1;
}
static void pass_on(const Target *t, u32 flags) {   // (in its turn)
  if (!flags && gl->pass_color == t->color && gl->pass_depth == t->depth) return;
  u32 w[10] = {t->color, 0, t->depth, flags, bits_of(gl->clear[0]), bits_of(gl->clear[1]), bits_of(gl->clear[2]), bits_of(t->all & 8 ? gl->clear[3] : 1), bits_of((float)gl->clear_depth), gl->clear_stencil & 255};
  rec(GPU_R_PASS, w, 10); gl->pass_color = t->color; gl->pass_depth = t->depth;
}
static s32 clamped(s64 v, s32 lo, s32 hi) { return v < lo ? lo : v > hi ? hi : (s32)v; }
static float clampedf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static void set_view(const Target *t) {   // (in its turn)
  s32 all[4] = {0, 0, (s32)t->w, (s32)t->h}; const s32 *vp = gl->vp, *sc = gl->scissor ? gl->sc : all; double n = gl->near, f = gl->far;
  if (gl->view.sent && gl->view.flip == t->flip && gl->view.w == t->w && gl->view.h == t->h && !memcmp(gl->view.v, vp, 16) && !memcmp(gl->view.s, sc, 16) && gl->view.n == n && gl->view.f == f) return;
  gl->view.sent = 1; gl->view.flip = t->flip; gl->view.w = t->w; gl->view.h = t->h; memcpy(gl->view.v, vp, 16); memcpy(gl->view.s, sc, 16); gl->view.n = n; gl->view.f = f;
  s32 x0 = clamped(sc[0], 0, all[2]), x1 = clamped((s64)sc[0] + sc[2], x0, all[2]), y0 = clamped(sc[1], 0, all[3]), y1 = clamped((s64)sc[1] + sc[3], y0, all[3]);
  // the viewport in the target's rows from the first, `vt` its least; then its part inside the target
  float W = (float)t->w, H = (float)t->h, vw = (float)vp[2], vh = (float)vp[3], vx = (float)vp[0], vt = t->flip ? (float)vp[1] : H - (float)vp[1] - vh;
  float cx = clampedf(vx, 0, W), cy = clampedf(vt, 0, H), cw = clampedf(vx + vw, 0, W) - cx, ch = clampedf(vt + vh, 0, H) - cy;
  if (cw < 1 || ch < 1) { cx = cy = 0; cw = W; ch = H; vx = vt = 0; vw = W; vh = H; x1 = x0; y1 = y0; }   // nothing of it is inside: an empty scissor draws nothing
  gl->view.fix[0] = vw / cw; gl->view.fix[1] = (2 * (vx - cx) + vw) / cw - 1;
  gl->view.fix[2] = (t->flip ? -vh : vh) / ch; gl->view.fix[3] = 1 - (2 * (vt - cy) + vh) / ch;
  float zn = clampedf((float)n, 0, 1), zf = clampedf((float)f, 0, 1); gl->view.fix[4] = zn > zf ? -0.5f : 0.5f; gl->view.fix[5] = 0.5f;
  u32 w[10] = {bits_of(cx), bits_of(cy), bits_of(cw), bits_of(ch), bits_of(zn > zf ? zf : zn), bits_of(zn > zf ? zn : zf),
               (u32)x0, (u32)(t->flip ? y0 : all[3] - y1), (u32)(x1 - x0), (u32)(y1 - y0)};
  rec(GPU_R_VIEWPORT, w, 10);
}

// ---- samplers, pipelines ----
static u32 sampler_of(u32 u, u32 v, u32 mag, u32 min, u32 mip, float most) {   // most: the largest level of detail
  u32 key = u | v << 4 | mag << 8 | min << 9 | mip << 10;
  for (u32 i = 0; i < gl->sampler_count; i++) if (gl->samplers[i].key == key && gl->samplers[i].most == bits_of(most)) return gl->samplers[i].id;
  u32 w[9] = {new_id(), u, v, 3, mag, min, mip, 1, bits_of(most)}; rec(GPU_R_SAMPLER, w, 9);
  gl->samplers = realloc(gl->samplers, (gl->sampler_count + 1) * sizeof *gl->samplers); gl->samplers[gl->sampler_count++] = (Sampler){key, bits_of(most), w[0]}; return w[0];
}
static int mipmapped(const Tex *t) { return t->min >= GL_NEAREST_MIPMAP_NEAREST; }
static u32 side_of(u32 v, u32 level) { v >>= level; return v ? v : 1; }
static u32 last_of(u32 w, u32 h) { u32 l = 0; while ((w | h) >> (l + 1)) l++; return l; }   // the number of the level of one texel
static u32 last_level(const Tex *t) { u32 l = last_of(t->w, t->h); return l < t->most ? l : t->most; }   // the last one a mipmapped texture has to have
static u32 address(u32 wrap) { return wrap == GL_REPEAT ? 1 : wrap == GL_MIRRORED_REPEAT ? 2 : 3; }   // (GL_CLAMP and GL_CLAMP_TO_BORDER as GL_CLAMP_TO_EDGE)
// A filter without mipmaps reads level 0 alone. WebGPU chooses between the two filters by the level of detail after it is cut to
// `most`: 0 would be the magnification filter always, and 1/4 is still level 0
static u32 sampler(Tex *t) {
  if (t->samp) return t->samp;
  u32 mag = t->mag == GL_LINEAR, min = t->min & 1, mips = mipmapped(t) ? last_level(t) : 0; float most = mag == min ? 0 : 0.25f;
  if (mips) most = clampedf(t->most_lod, 0, (float)mips);
  return t->samp = sampler_of(address(t->wrap_s), address(t->wrap_t), mag, min, mips && t->min >= GL_NEAREST_MIPMAP_LINEAR, most);
}
// OpenGL's blend factors as the ring's (Direct3D's numbers): an alpha factor reads alpha alone
static u8 factor(u32 f, int alpha) {
  switch (f) {
  case 0: return 1; case 1: return 2; case 0x300: return alpha ? 5 : 3; case 0x301: return alpha ? 6 : 4; case 0x302: return 5; case 0x303: return 6;
  case 0x304: return 7; case 0x305: return 8; case 0x306: return alpha ? 7 : 9; case 0x307: return alpha ? 8 : 10; case 0x308: return alpha ? 2 : 11;   // (GL_SRC_ALPHA_SATURATE: 1 for alpha)
  default: UNSURE_ONCE("OpenGL: blend factor 0x%x", f); return 2;
  }
}
static u8 equation(u32 e) { switch (e) { case 0x8006: return 1; case 0x800A: return 2; case 0x800B: return 3; case 0x8007: return 4; case 0x8008: return 5; default: return 0; } }   // add, subtract, reverse subtract, min, max
static u32 pipeline(const PipelineKey *k) {
  for (u32 i = 0; i < gl->pipeline_count; i++) if (!memcmp(&gl->pipelines[i].key, k, sizeof *k)) return gl->pipelines[i].id;
  u32 w[GPU_PIPELINE_WORDS + 3 + 6 * GL_GLSL_SAMPLERS + 2 + 4 * ATTRIBS], n = GPU_PIPELINE_WORDS, id = new_id(), attribs = (u32)__builtin_popcount(k->attribs);
  u32 head[GPU_PIPELINE_WORDS] = {id, k->vs, k->fs, k->topology, k->cull, k->front, k->color, k->mask, k->blend, k->src, k->dst, k->op, k->src_a, k->dst_a, k->op_a,
    k->depth ? DXGI_D24S8 : 0, k->compare, k->write, (u32)k->bias, k->slope, 1 + 2u * k->samplers, attribs ? 1 : 0, attribs, 0};
  memcpy(w, head, sizeof head);
  w[n++] = 0; w[n++] = GPU_BIND_UNIFORM; w[n++] = k->block;
  for (u32 i = 0; i < k->samplers; i++) { w[n++] = 1 + 2 * i; w[n++] = GPU_BIND_TEXTURE_2D; w[n++] = 0; w[n++] = 2 + 2 * i; w[n++] = GPU_BIND_SAMPLER; w[n++] = 0; }
  if (attribs) { w[n++] = 16 * attribs; w[n++] = 0; for (u32 i = 0, at = 0; i < ATTRIBS; i++) if (k->attribs >> i & 1) { w[n++] = i; w[n++] = 0; w[n++] = at; w[n++] = DXGI_RGBA32F; at += 16; } }
  rec(GPU_R_PIPELINE, w, n);
  gl->pipelines = realloc(gl->pipelines, (gl->pipeline_count + 1) * sizeof *gl->pipelines); gl->pipelines[gl->pipeline_count++] = (Pipeline){*k, id}; return id;
}

static void pipelines_drop(u32 vs) { for (u32 i = 0; i < gl->pipeline_count; ) if (gl->pipelines[i].key.vs == vs) gl->pipelines[i] = gl->pipelines[--gl->pipeline_count]; else i++; }   // of a stage that goes

// ---- draws of this file's own ----
// A triangle over the pass's target with shaders no name of the app's reaches: a colour and a depth (a clear that the scissor or a
// mask cuts), or a level of a texture. In the context's turn, after the pass and the viewport
static void plain(PipelineKey *key, const float u[8], u32 tex, u32 samp) {
  static const char vs_text[] = "struct U { color: vec4f, more: vec4f }\n@group(0) @binding(0) var<uniform> u: U;\nstruct V { @builtin(position) at: vec4f, @location(0) uv: vec2f }\n"
                                "@vertex fn main(@builtin(vertex_index) i: u32) -> V {\n  let p = vec2f(f32(i & 1u), f32(i >> 1u)) * 2.0;\n"
                                "  return V(vec4f(p * 2.0 - 1.0, u.more.x, 1.0), vec2f(p.x, 1.0 - p.y));\n}\n";
  static const char color_text[] = "struct U { color: vec4f, more: vec4f }\n@group(0) @binding(0) var<uniform> u: U;\n@fragment fn main() -> @location(0) vec4f { return u.color; }\n";
  static const char copy_text[] = "struct U { color: vec4f, more: vec4f }\n@group(0) @binding(0) var<uniform> u: U;\n@group(0) @binding(1) var t: texture_2d<f32>;\n@group(0) @binding(2) var s: sampler;\n"
                                  "@fragment fn main(@location(0) uv: vec2f) -> @location(0) vec4f { return textureSampleLevel(t, s, uv, u.more.y); }\n";
  static u32 vs, color, copy;
  if (!vs) { vs = shader_record(vs_text, sizeof vs_text - 1); color = shader_record(color_text, sizeof color_text - 1); copy = shader_record(copy_text, sizeof copy_text - 1); }
  key->vs = vs; key->fs = tex ? copy : color; key->topology = 4; key->compare = 8; key->samplers = tex != 0; key->block = 32;
  u32 pid = pipeline(key), n = tex ? 3 : 1, head[GPU_DRAW_WORDS + 3] = {pid, 0, 3, 1, 0, 0, 0, 0, 0, 0, n, 32, 0, tex, samp}, bytes = 4 * (GPU_DRAW_WORDS + n);
  u8 *r = rt_gpu_rec_begin(GPU_R_DRAW, bytes + 32); memcpy(r, head, bytes); memcpy(r + bytes, u, 32); rt_gpu_rec_end_quiet();
}
// Level `from_level` of a texture over all of level `level` (w x h) of another, or (from: 0) nothing: a texture without alpha has 1 there
static void level_drawn(u32 to, u32 level, u32 w, u32 h, int opaque, u32 from, u32 from_level, int linear) {
  turn();
  u32 pass[10] = {to, level, 0, GPU_PASS_CLEAR_COLOR, 0, 0, 0, bits_of(opaque ? 1 : 0), 0, 0}, view[10] = {0, 0, bits_of((float)w), bits_of((float)h), 0, bits_of(1), 0, 0, w, h};
  rec(GPU_R_PASS, pass, 10); rec(GPU_R_VIEWPORT, view, 10);
  if (from) { PipelineKey key; memset(&key, 0, sizeof key); key.color = DXGI_RGBA8; key.mask = opaque ? 7 : 15; plain(&key, (float[8]){0, 0, 0, 0, 0, (float)from_level}, from, sampler_of(3, 3, (u32)linear, (u32)linear, 0, 32)); }
  gl->pass_color = gl->pass_depth = 0; gl->view.sent = 0; turn_over();
}
static int opaque(const Tex *t) { return t->keep == KEEPS_RGB || t->keep == KEEPS_LUMINANCE; }
static void leave(u32 gpu) { if (gpu && gl->pass_color == gpu) gl->pass_color = 0; }
// The texture made again with `levels` levels, as a target when something has to be drawn into it; the levels that were there stay.
// (Linear from a target the host draws larger: its pixels are averages)
static void remake(Tex *t, u32 levels, int target_) {
  u32 old = t->gpu, flags = target_ || t->pixels ? levels == 1 ? TARGET_ALONE : IS_TARGET : 0; int larger = (t->flags & GPU_RESOURCE_SCALABLE) != 0;
  t->defined &= (2u << (levels - 1)) - 1; t->pixels &= t->defined; t->gpu = resource(2, DXGI_RGBA8, t->w, t->h, levels, flags); t->flags = flags; t->levels = levels;
  for (u32 l = 0; flags && l < levels; l++) if (t->pixels >> l & 1 || (opaque(t) && t->defined >> l & 1)) level_drawn(t->gpu, l, side_of(t->w, l), side_of(t->h, l), opaque(t), t->pixels >> l & 1 ? old : 0, l, larger);
  leave(old); destroy(&old);
}
static void drawable(Tex *t) { if (!(t->flags & IS_TARGET)) remake(t, t->defined > 1 ? t->levels : 1, 1); t->pixels |= 1; }
// Each level from the one before, a texel the average of four. A draw cannot read the texture it draws into, so a level goes through
// a texture beside it: its level l - 1 has the size of the texture's level l
static void mipmaps(Tex *t) {
  u32 last = last_level(t), all = last_of(t->w, t->h) + 1; if (!t->gpu || !(t->defined & 1) || !last) return;
  if (!(t->flags & IS_TARGET) || t->levels < all) { t->defined &= 1; t->pixels &= 1; remake(t, all, 1); }
  u32 beside = resource(2, DXGI_RGBA8, side_of(t->w, 1), side_of(t->h, 1), last, IS_TARGET);
  for (u32 l = 1; l <= last; l++) {
    u32 w = side_of(t->w, l), h = side_of(t->h, l);
    level_drawn(beside, l - 1, w, h, 0, t->gpu, l - 1, 1); level_drawn(t->gpu, l, w, h, opaque(t), beside, l - 1, 0); t->defined |= 1u << l; t->pixels |= 1u << l;
  }
  destroy(&beside);
}

// ---- vertices ----
static u32 type_size(u32 t) { switch (t) { case GL_BYTE: case GL_UNSIGNED_BYTE: return 1; case GL_SHORT: case GL_UNSIGNED_SHORT: return 2; case GL_INT: case GL_UNSIGNED_INT: case GL_FLOAT: return 4; case 0x140A: return 8; default: return 0; } }
static float component(u32 type, const u8 *p, int norm) {
  switch (type) {
  case GL_FLOAT: { float f; memcpy(&f, p, 4); return f; }
  case 0x140A: { double d; memcpy(&d, p, 8); return (float)d; }
  case GL_UNSIGNED_BYTE: return norm ? (float)*p / 255.0f : (float)*p;
  case GL_BYTE: return norm ? (2 * (float)(s8)*p + 1) / 255.0f : (float)(s8)*p;   // (OpenGL 2.1, table 2.9)
  case GL_SHORT: { s16 v; memcpy(&v, p, 2); return norm ? (2 * (float)v + 1) / 65535.0f : (float)v; }
  case GL_UNSIGNED_SHORT: { u16 v; memcpy(&v, p, 2); return norm ? (float)v / 65535.0f : (float)v; }
  case GL_INT: { s32 v; memcpy(&v, p, 4); return norm ? (float)((2 * (double)v + 1) / 4294967295.0) : (float)v; }
  default: { u32 v; memcpy(&v, p, 4); return norm ? (float)((double)v / 4294967295.0) : (float)v; }
  }
}
// `n` elements of an attribute from `lo`, a vec4f each, `step` floats apart; 0 when they reach past their buffer
static int load(float *o, u32 step, const Attrib *a, u32 lo, u32 n) {
  if (!a->on) { for (u32 i = 0; i < n; i++, o += step) memcpy(o, a->value, 16); return 1; }
  u32 ts = type_size(a->type), bytes = ts * a->size, stride = a->stride ? a->stride : bytes; u64 at = a->ptr + (u64)stride * lo; const u8 *q;
  if (a->buffer) { Buf *b = named(&gl->buffers, a->buffer); if (!b || !b->data || a->ptr > b->size || (u64)stride * ((u64)lo + n - 1) + bytes > b->size - a->ptr) return 0; q = b->data + at; }
  else if (!a->ptr) return 0;
  else q = (const u8 *)GP(at);
  if (a->type == GL_FLOAT && a->size == 2) for (; n; n--, o += step, q += stride) { memcpy(o, q, 8); o[2] = 0; o[3] = 1; }
  else if (a->type == GL_FLOAT && a->size == 3) for (; n; n--, o += step, q += stride) { memcpy(o, q, 12); o[3] = 1; }
  else if (a->type == GL_FLOAT && a->size == 4) for (; n; n--, o += step, q += stride) memcpy(o, q, 16);
  else for (; n; n--, o += step, q += stride) { o[0] = o[1] = o[2] = 0; o[3] = 1; for (u32 k = 0; k < a->size; k++) o[k] = component(a->type, q + k * ts, a->normalized); }
  return 1;
}
// Buffers a draw's vertices and indices are appended to; when the end is reached the buffer starts again with new storage. One draw
// may bring MOST bytes of each (the largest buffer every WebGPU device makes); a buffer grows for one that brings more than it has
enum { VB_SIZE = 8u << 20, IB_SIZE = 4u << 20, MOST = 256u << 20 };
static u32 append(u32 *buf, u32 *at, u32 *size, u32 least, const void *src, u32 bytes) {
  u32 mode = GPU_WRITE_APPEND;
  if (!*buf || bytes > *size) { destroy(buf); if (*size < least) *size = least; while (*size < bytes) *size *= 2; *buf = resource(0, 0, *size, 1, 1, 0); *at = *size; }
  if (bytes > *size - *at) { *at = 0; mode = GPU_WRITE_DISCARD; }
  u32 where = *at; write_buffer(*buf, where, src, bytes, mode); *at += (bytes + 15) & ~15u; if (*at > *size) *at = *size; return where;
}

// ---- a draw ----
static int sampled(const Tex *t) { u32 need = mipmapped(t) ? (2u << last_level(t)) - 1 : 1; return t->gpu && (t->defined & need) == need; }   // complete: the levels its filter reads are there
static u32 black(void) {   // what an incomplete texture gives
  if (!gl->black) { gl->black = resource(2, DXGI_RGBA8, 1, 1, 1, 0); u8 *p = rt_gpu_rec_begin(GPU_R_WRITE_TEXTURE, 40); u32 w[10] = {gl->black, 0, 0, 0, 0, 1, 1, 1, 4, 0xFF000000u}; memcpy(p, w, 40); rt_gpu_rec_end_quiet(); }
  return gl->black;
}
static void too_large(u32 nv) { UNSURE_ONCE("OpenGL: a draw of %u vertices is too large (GL_OUT_OF_MEMORY)", nv); error_is(GL_OUT_OF_MEMORY); gl->skipped++; }
// `idx`: positions among the `nv` vertices from `lo`, or 0: all of them in order
static void draw(u32 mode, u32 lo, u32 nv, const u32 *idx, u32 n) {
  Program *p = named(&gl->shaders, gl->program); Target t;
  if (mode > GL_POLYGON) { error_is(GL_INVALID_ENUM); return; }
  Exe *x = p ? p->exe : 0; if (!x) { UNSURE_ONCE("OpenGL: a draw without a program (the fixed-function pipeline is not done)"); gl->skipped++; return; }
  if (!nv || !n || !target(&t)) return;
  if (gl->cull && gl->cull_face == GL_FRONT_AND_BACK && mode >= GL_TRIANGLES) return;
  // the primitives WebGPU has are drawn as they are, the others as lists
  static const u8 native[] = {1, 2, 0, 3, 4, 5, 0, 0, 0, 0}; u8 topology = native[mode]; u32 *list = 0, k = 0;
  if (!topology || (idx && (topology == 3 || topology == 5))) {
#define I(i) (idx ? idx[i] : (i))
    list = (u64)n * 12 + 24 > MOST ? 0 : malloc(12 * (size_t)n + 24); if (!list) { too_large(nv); return; } topology = mode < GL_TRIANGLES ? 2 : 4;
    if (mode == GL_LINE_LOOP || mode == GL_LINE_STRIP) { for (u32 i = 0; i + 1 < n; i++) { list[k++] = I(i); list[k++] = I(i + 1); } if (mode == GL_LINE_LOOP && n > 1) { list[k++] = I(n - 1); list[k++] = I(0); } }
    else if (mode == GL_TRIANGLE_STRIP) for (u32 i = 0; i + 2 < n; i++) { list[k++] = I(i + (i & 1)); list[k++] = I(i + 1 - (i & 1)); list[k++] = I(i + 2); }
    else if (mode == GL_QUADS || mode == GL_QUAD_STRIP) {
      u32 step = mode == GL_QUADS ? 4 : 2, c = mode == GL_QUADS ? 2 : 3, d = 5 - c;   // a quad's corners in order: 0, 1, c, d
      for (u32 i = 0; i + 3 < n; i += step) { list[k++] = I(i); list[k++] = I(i + 1); list[k++] = I(i + c); list[k++] = I(i); list[k++] = I(i + c); list[k++] = I(i + d); }
    } else for (u32 i = 1; i + 1 < n; i++) { list[k++] = I(0); list[k++] = I(i); list[k++] = I(i + 1); }
#undef I
    if (!k) { free(list); return; }
    idx = list; n = k;
  }
  PipelineKey key; memset(&key, 0, sizeof key);
  key.vs = x->vs; key.fs = x->fs; key.color = t.format; key.depth = t.depth != 0; key.topology = topology; key.samplers = (u8)x->info.sampler_count; key.mask = gl->mask & t.all;
  for (int i = 0; i < x->info.attrib_count; i++) key.attribs |= (u16)(1u << x->info.attribs[i].place);
  u32 slots = x->info.slot_count ? (u32)x->info.slot_count : 1; key.block = (u16)(16 * (2 + slots));
  if (topology >= 4) {
    if (gl->cull) { key.cull = gl->cull_face == GL_FRONT ? 1 : 2; key.front = (gl->front_face == GL_CW) != t.flip; }
    if (gl->offset && key.depth) { float b = gl->offset_units; key.bias = (s32)clampedf(b < 0 ? floorf(b) : ceilf(b), -1e9f, 1e9f);   // (WebGPU takes whole units: a part of one is one)
      key.slope = bits_of(gl->offset_factor); }
  }
  if (gl->blend && key.mask) {
    key.blend = 1; key.src = factor(gl->src, 0); key.dst = factor(gl->dst, 0); key.op = equation(gl->eq); key.src_a = factor(gl->src_a, 1); key.dst_a = factor(gl->dst_a, 1); key.op_a = equation(gl->eq_a);
  }
  if (gl->depth_test && key.depth) { key.compare = (u8)(gl->depth_func - GL_NEVER + 1); key.write = gl->depth_mask != 0; } else key.compare = 8;
  u32 count = (u32)__builtin_popcount(key.attribs), bytes = nv * count * 16, at = 0, iat = 0, nb = 0, bind[2 * GL_GLSL_SAMPLERS];
  if ((u64)nv * count * 16 > MOST || (idx && (u64)n * 4 > MOST)) { too_large(nv); free(list); return; }
  if (count) {
    float *v = malloc(bytes); int ok = 1; if (!v) { too_large(nv); free(list); return; }
    for (u32 i = 0, a = 0; ok && i < ATTRIBS; i++) if (key.attribs >> i & 1) ok = load(v + 4 * a++, 4 * count, &gl->attrib[i], lo, nv);
    if (!ok) { UNSURE_ONCE("OpenGL: a draw reads vertices where there are none"); gl->skipped++; free(v); free(list); return; }
    at = append(&gl->vb, &gl->vb_at, &gl->vb_size, VB_SIZE, v, bytes); free(v);
  }
  if (idx) iat = append(&gl->ib, &gl->ib_at, &gl->ib_size, IB_SIZE, idx, 4 * n);
  free(list);
  for (int i = 0; i < x->info.sampler_count; i++) {
    u32 unit = (u32)x->slots[x->info.uniforms[x->info.samplers[i]].place][0]; Tex *s = unit < UNITS ? gl->bound[unit] ? named(&gl->textures, gl->bound[unit]) : &gl->unnamed : 0;
    if (s && s == t.tex) { UNSURE_ONCE("OpenGL: a draw samples the texture it draws into"); s = 0; }
    if (s && sampled(s)) { bind[nb++] = s->gpu; bind[nb++] = sampler(s); } else { bind[nb++] = black(); bind[nb++] = sampler_of(3, 3, 0, 0, 0, 0); }
  }
  u32 pid = pipeline(&key); turn(); pass_on(&t, 0); set_view(&t);
  u32 head[GPU_DRAW_WORDS] = {pid, idx ? GPU_DRAW_INDEXED | GPU_DRAW_INDEX32 : 0, n, 1, 0, 0, 0, idx ? gl->ib : 0, iat, count ? 1 : 0, 1 + nb, key.block};
  u8 *r = rt_gpu_rec_begin(GPU_R_DRAW, 4 * (GPU_DRAW_WORDS + (count ? 2 : 0) + 1 + nb) + key.block); u32 *w = (u32 *)r, m = GPU_DRAW_WORDS;
  memcpy(w, head, sizeof head); if (count) { w[m++] = gl->vb; w[m++] = at; } w[m++] = 0; for (u32 i = 0; i < nb; i++) w[m++] = bind[i];
  memcpy(w + m, gl->view.fix, 32); memcpy(w + m + 8, x->slots, 16 * slots); rt_gpu_rec_end_quiet(); turn_over();
  gl->draws++; gl->vertices += nv;
}
IMP(opengl32, glDrawArrays) {   // (mode, first, count)
  CURRENT; s32 first = (s32)ARG(1), n = (s32)ARG(2); if (first < 0 || n < 0) { error_is(GL_INVALID_VALUE); return; }
  draw((u32)ARG(0), (u32)first, (u32)n, 0, (u32)n);
}
static void elements(u32 mode, s32 count, u32 type, u64 at) {
  u32 size = type_size(type), n = (u32)count; const u8 *q;
  if (count < 0) { error_is(GL_INVALID_VALUE); return; }
  if (type != GL_UNSIGNED_BYTE && type != GL_UNSIGNED_SHORT && type != GL_UNSIGNED_INT) { error_is(GL_INVALID_ENUM); return; }
  if (!n) return;
  if (gl->element_buffer) { Buf *b = named(&gl->buffers, gl->element_buffer); if (!b || !b->data || at > b->size || (u64)n * size > b->size - at) { UNSURE_ONCE("OpenGL: a draw's indices reach past their buffer"); return; } q = b->data + at; }
  else q = (const u8 *)GP(at);
  u32 *ix = (u64)n * 4 > MOST ? 0 : malloc(4 * (size_t)n), lo = ~0u, hi = 0; if (!ix) { too_large(n); return; }
#define READ_INDICES(T) for (u32 i = 0; i < n; i++) { T v; memcpy(&v, q + sizeof v * i, sizeof v); ix[i] = v; if (v < lo) lo = v; if (v > hi) hi = v; }
  if (size == 2) READ_INDICES(u16) else if (size == 1) READ_INDICES(u8) else READ_INDICES(u32)
  for (u32 i = 0; i < n; i++) ix[i] -= lo;
  if (hi - lo == ~0u) too_large(n); else draw(mode, lo, hi - lo + 1, ix, n);
  free(ix);
}
IMP(opengl32, glDrawElements) { CURRENT; elements((u32)ARG(0), (s32)ARG(1), (u32)ARG(2), ARG(3)); }   // (mode, count, type, indices)
IMP(opengl32, glDrawRangeElements) { CURRENT; if ((u32)ARG(2) < (u32)ARG(1)) { error_is(GL_INVALID_VALUE); return; } elements((u32)ARG(0), (s32)ARG(3), (u32)ARG(4), ARG(5)); }   // (mode, least, greatest index, count, type, indices)
// A clear of the whole target begins a pass. One the scissor or a mask cuts is a triangle over the target (plain)
IMP(opengl32, glClear) {
  CURRENT; u32 bits = (u32)ARG(0); Target t;
  if (bits & ~(u32)(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT)) { error_is(GL_INVALID_VALUE); return; }
  if (!target(&t)) return;
  u8 mask = gl->mask & t.all; int color = bits & GL_COLOR_BUFFER_BIT && mask, depth = bits & GL_DEPTH_BUFFER_BIT && gl->depth_mask && t.depth, stencil = bits & GL_STENCIL_BUFFER_BIT && t.depth;
  int whole = !gl->scissor || (gl->sc[0] <= 0 && gl->sc[1] <= 0 && (s64)gl->sc[0] + gl->sc[2] >= t.w && (s64)gl->sc[1] + gl->sc[3] >= t.h);
  if (!color && !depth && !stencil) return;
  if (whole && (!color || mask == t.all)) { turn(); pass_on(&t, (color ? GPU_PASS_CLEAR_COLOR : 0) | (depth ? GPU_PASS_CLEAR_DEPTH : 0) | (stencil ? GPU_PASS_CLEAR_STENCIL : 0)); turn_over(); return; }
  PipelineKey key; memset(&key, 0, sizeof key); key.color = t.format; key.depth = t.depth != 0; key.mask = color ? mask : 0; key.write = depth != 0;
  s32 vp[4]; double n = gl->near, f = gl->far; memcpy(vp, gl->vp, 16); float u[8] = {gl->clear[0], gl->clear[1], gl->clear[2], gl->clear[3], (float)gl->clear_depth};
  turn(); gl->vp[0] = gl->vp[1] = 0; gl->vp[2] = (s32)t.w; gl->vp[3] = (s32)t.h; gl->near = 0; gl->far = 1; pass_on(&t, 0); set_view(&t); memcpy(gl->vp, vp, 16); gl->near = n; gl->far = f;
  plain(&key, u, 0, 0); turn_over();
}
IMP(opengl32, glClearColor) { CURRENT; for (int i = 0; i < 4; i++) gl->clear[i] = clampedf(FA(i), 0, 1); }
IMP(opengl32, glClearDepth) { CURRENT; double d = DA(0); gl->clear_depth = d < 0 ? 0 : d > 1 ? 1 : d; }
IMP(opengl32, glClearStencil) { CURRENT; gl->clear_stencil = (u32)ARG(0); }

// ---- state ----
static void enable(u32 cap, int on) {
  switch (cap) {
  case GL_BLEND: gl->blend = on; return; case GL_DEPTH_TEST: gl->depth_test = on; return; case GL_CULL_FACE: gl->cull = on; return;
  case GL_SCISSOR_TEST: gl->scissor = on; return; case GL_POLYGON_OFFSET_FILL: gl->offset = on; return;
  case GL_DITHER: case GL_MULTISAMPLE: case GL_TEXTURE_2D: case 0xB20: case 0xB41: case 0x92E0: case 0x8242: case 0x8642: return;   // of no consequence here: smooth lines and polygons, the debug output, a program's point size; textures are on by the program
  default: if (on) UNSURE_ONCE("OpenGL: glEnable 0x%x", cap);
  }
}
IMP(opengl32, glEnable) { CURRENT; enable((u32)ARG(0), 1); }
IMP(opengl32, glDisable) { CURRENT; enable((u32)ARG(0), 0); }
IMP(opengl32, glIsEnabled) { CURRENT_OR(0); u32 v = (u32)ARG(0); RET(v == GL_BLEND ? gl->blend : v == GL_DEPTH_TEST ? gl->depth_test : v == GL_CULL_FACE ? gl->cull : v == GL_SCISSOR_TEST ? gl->scissor : v == GL_POLYGON_OFFSET_FILL ? gl->offset : 0); }
IMP(opengl32, glBlendFunc) { CURRENT; gl->src = gl->src_a = (u32)ARG(0); gl->dst = gl->dst_a = (u32)ARG(1); }
IMP(opengl32, glBlendFuncSeparate) { CURRENT; gl->src = (u32)ARG(0); gl->dst = (u32)ARG(1); gl->src_a = (u32)ARG(2); gl->dst_a = (u32)ARG(3); }
IMP(opengl32, glBlendEquation) { CURRENT; if (!equation((u32)ARG(0))) { error_is(GL_INVALID_ENUM); return; } gl->eq = gl->eq_a = (u32)ARG(0); }
IMP(opengl32, glBlendEquationSeparate) { CURRENT; if (!equation((u32)ARG(0)) || !equation((u32)ARG(1))) { error_is(GL_INVALID_ENUM); return; } gl->eq = (u32)ARG(0); gl->eq_a = (u32)ARG(1); }
IMP(opengl32, glColorMask) { CURRENT; gl->mask = (u8)(((u8)ARG(0) != 0) | ((u8)ARG(1) != 0) << 1 | ((u8)ARG(2) != 0) << 2 | ((u8)ARG(3) != 0) << 3); }
IMP(opengl32, glDepthFunc) { CURRENT; if ((u32)ARG(0) - GL_NEVER > 7) { error_is(GL_INVALID_ENUM); return; } gl->depth_func = (u32)ARG(0); }
IMP(opengl32, glDepthMask) { CURRENT; gl->depth_mask = (u8)ARG(0) != 0; }
IMP(opengl32, glDepthRange) { CURRENT; gl->near = DA(0); gl->far = DA(1); }
IMP(opengl32, glCullFace) { CURRENT; gl->cull_face = (u32)ARG(0); }
IMP(opengl32, glFrontFace) { CURRENT; gl->front_face = (u32)ARG(0); }
IMP(opengl32, glPolygonOffset) { CURRENT; gl->offset_factor = FA(0); gl->offset_units = FA(1); }
static void rectangle(Cpu *c, s32 *o) { if ((s32)ARG(2) < 0 || (s32)ARG(3) < 0) { error_is(GL_INVALID_VALUE); return; } for (int i = 0; i < 4; i++) o[i] = (s32)ARG(i); }
IMP(opengl32, glViewport) { CURRENT; rectangle(c, gl->vp); }
IMP(opengl32, glScissor) { CURRENT; rectangle(c, gl->sc); }
IMP(opengl32, glLineWidth) { CURRENT; if (!(FA(0) > 0)) error_is(GL_INVALID_VALUE); }   // a line is a pixel wide: the one width there is (glGet)
IMP(opengl32, glPointSize) { CURRENT; if (!(FA(0) > 0)) error_is(GL_INVALID_VALUE); }   // as wide as a line
IMP(opengl32, glHint) {}
static void one_buffer(u32 b) { if (b != (gl->fbo ? GL_COLOR_ATTACHMENT0 : GL_BACK)) UNSURE_ONCE("OpenGL: another buffer than the back one, or a framebuffer's one colour: 0x%x", b); }
IMP(opengl32, glDrawBuffer) { CURRENT; one_buffer((u32)ARG(0)); }
IMP(opengl32, glReadBuffer) { CURRENT; one_buffer((u32)ARG(0)); }
IMP(opengl32, glFlush) { rt_gpu_kick(); }
IMP(opengl32, glFinish) { rt_gpu_drain(); }
IMP(opengl32, glGetError) { CURRENT_OR(GL_INVALID_OPERATION); RET(gl->error); gl->error = 0; }
IMP(opengl32, glGetString) {
  CURRENT_OR(0); const char *s = 0;
  switch ((u32)ARG(0)) {
  case 0x1F00: s = "PISCO"; break; case 0x1F01: s = "PISCO OpenGL on WebGPU"; break; case 0x1F02: s = "2.1 PISCO"; break; case 0x8B8C: s = "1.20 PISCO"; break;
  case 0x1F03: s = "GL_ARB_framebuffer_object"; break;
  default: error_is(GL_INVALID_ENUM);
  }
  RET((uptr)s);
}
static int get(u32 p, double *v) {   // how many values; 0: not known
  switch (p) {
  case 0xB12: case 0xB22: case 0x846D: case 0x846E: v[0] = v[1] = 1; return 2;            // the widths of points and lines there are, smooth or not
  case 0x80A8: case 0x80A9: *v = 0; return 1;                                             // GL_SAMPLE_BUFFERS, GL_SAMPLES
  case 0x80E8: case 0x80E9: *v = 1 << 20; return 1;                                       // the vertices and indices glDrawRangeElements is best given
  case 0xD33: case 0x84E8: *v = TEXTURE_MOST; return 1;                                  // GL_MAX_TEXTURE_SIZE, GL_MAX_RENDERBUFFER_SIZE
  case 0xBA2: for (int i = 0; i < 4; i++) v[i] = gl->vp[i]; return 4;
  case 0xC10: for (int i = 0; i < 4; i++) v[i] = gl->sc[i]; return 4;
  case 0xC22: for (int i = 0; i < 4; i++) v[i] = gl->clear[i]; return 4;
  case 0xD3A: v[0] = v[1] = TEXTURE_MOST; return 2;                                       // GL_MAX_VIEWPORT_DIMS
  case 0x8069: *v = gl->bound[gl->active]; return 1; case 0x84E0: *v = 0x84C0 + gl->active; return 1;
  case 0x8894: *v = gl->array_buffer; return 1; case 0x8895: *v = gl->element_buffer; return 1; case 0x8B8D: *v = gl->program; return 1;
  case 0x8CA6: *v = gl->fbo; return 1; case 0x8CA7: *v = gl->rbuf; return 1;
  case 0x8869: *v = ATTRIBS; return 1; case 0x8872: case 0x8B4D: *v = GL_GLSL_SAMPLERS; return 1; case 0x8B4C: *v = 0; return 1;   // attributes; image units; a vertex shader's
  case 0x8B4A: case 0x8B49: *v = 4 * GL_GLSL_SLOTS; return 1; case 0x8B4B: *v = 4 * GL_GLSL_VARYINGS; return 1; case 0x8CDF: *v = 1; return 1; case 0x8D57: *v = 0; return 1;
  case 0xCF5: *v = gl->unpack_alignment; return 1; case 0xD05: *v = gl->pack_alignment; return 1;
  case 0xD52: case 0xD53: case 0xD54: case 0xD55: *v = 8; return 1; case 0xD56: *v = 24; return 1; case 0xD57: *v = 8; return 1; case 0xC32: *v = 1; return 1;   // the window's bits; two buffers
  case 0xBE2: case 0xB71: case 0xB44: case 0xC11: *v = p == 0xBE2 ? gl->blend : p == 0xB71 ? gl->depth_test : p == 0xB44 ? gl->cull : gl->scissor; return 1;
  default: UNSURE_ONCE("OpenGL: glGet of 0x%x", p); error_is(GL_INVALID_ENUM); return 0;
  }
}
IMP(opengl32, glGetIntegerv) { CURRENT; double v[4]; int n = get((u32)ARG(0), v); for (int i = 0; i < n; i++) M32(ARG(1) + 4 * (u64)i) = (u32)(s32)v[i]; }
IMP(opengl32, glGetFloatv) { CURRENT; double v[4]; int n = get((u32)ARG(0), v); for (int i = 0; i < n; i++) M32(ARG(1) + 4 * (u64)i) = bits_of((float)v[i]); }
IMP(opengl32, glGetBooleanv) { CURRENT; double v[4]; int n = get((u32)ARG(0), v); for (int i = 0; i < n; i++) M8(ARG(1) + (u64)i) = v[i] != 0; }

// ---- textures ----
IMP(opengl32, glGenTextures) { CURRENT; generate(c, &gl->textures, sizeof(Tex)); }
IMP(opengl32, glBindTexture) { CURRENT; if ((u32)ARG(0) != GL_TEXTURE_2D) { if (ARG(1)) UNSURE_ONCE("OpenGL: texture target 0x%x", (u32)ARG(0)); return; } gl->bound[gl->active] = (u32)ARG(1); if (ARG(1)) tex_make((u32)ARG(1)); }
IMP(opengl32, glActiveTexture) { CURRENT; u32 u = (u32)ARG(0) - 0x84C0; if (u >= UNITS) { error_is(GL_INVALID_ENUM); return; } gl->active = u; }
IMP(opengl32, glIsTexture) { CURRENT_OR(0); Tex *t = named(&gl->textures, (u32)ARG(0)); RET(t && t->min); }   // (its filter is set when it is first bound: tex_make)
IMP(opengl32, glDeleteTextures) {
  CURRENT;
  for (s32 i = 0; i < (s32)ARG(0); i++) {
    u32 name = M32(ARG(1) + 4 * (u64)i); Tex *t = named(&gl->textures, name); if (!t) continue;
    leave(t->gpu); destroy(&t->gpu); free(t); gl->textures.at[name] = 0;
    for (u32 u = 0; u < UNITS; u++) if (gl->bound[u] == name) gl->bound[u] = 0;
    for (u32 k = 0; k < gl->fbos.cap; k++) { Fbo *f = gl->fbos.at[k]; if (f && f->tex == name) f->tex = 0; }   // (every framebuffer: the name may be given again)
  }
}
static void parameter(u32 target_, u32 p, u32 v, float f) {
  if (target_ != GL_TEXTURE_2D) { UNSURE_ONCE("OpenGL: texture target 0x%x", target_); return; }
  Tex *t = bound_texture(); if (!t) return; t->samp = 0;
  switch (p) {
  case 0x2800: t->mag = v; break; case 0x2801: t->min = v; break; 
  case 0x2802: case 0x2803: if (v == 0x812D) UNSURE_ONCE("OpenGL: GL_CLAMP_TO_BORDER (the edge is repeated)"); if (p == 0x2802) t->wrap_s = v; else t->wrap_t = v; break;
  case 0x813D: t->most = v; break; case 0x813B: t->most_lod = f; break; case 0x8191: t->own = v != 0; break;
  case 0x813C: if (v) UNSURE_ONCE("OpenGL: a texture whose first level is %u", v); break;
  case 0x813A: if (f > 0) UNSURE_ONCE("OpenGL: a texture's least level of detail"); break;
  case 0x8066: case 0x8072: break;   // its priority, its third coordinate
  default: UNSURE_ONCE("OpenGL: texture parameter 0x%x", p);
  }
}
IMP(opengl32, glTexParameteri) { CURRENT; parameter((u32)ARG(0), (u32)ARG(1), (u32)ARG(2), (float)(s32)ARG(2)); }
IMP(opengl32, glTexParameterf) { CURRENT; float f = FA(2); parameter((u32)ARG(0), (u32)ARG(1), f > 0 && f < 1e9f ? (u32)f : 0, f); }
IMP(opengl32, glTexParameteriv) { CURRENT; u32 p = (u32)ARG(1), v = M32(ARG(2)); if (p == 0x1004) UNSURE_ONCE("OpenGL: a texture's border colour"); else parameter((u32)ARG(0), p, v, (float)(s32)v); }
IMP(opengl32, glTexParameterfv) { CURRENT; u32 p = (u32)ARG(1); float f; memcpy(&f, (void *)GP(ARG(2)), 4); if (p == 0x1004) UNSURE_ONCE("OpenGL: a texture's border colour"); else parameter((u32)ARG(0), p, f > 0 && f < 1e9f ? (u32)f : 0, f); }
IMP(opengl32, glPixelStorei) {
  CURRENT; u32 v = (u32)ARG(1);
  switch ((u32)ARG(0)) {
  case 0xCF5: case 0xD05: if (v != 1 && v != 2 && v != 4 && v != 8) { error_is(GL_INVALID_VALUE); return; } if ((u32)ARG(0) == 0xCF5) gl->unpack_alignment = v; else gl->pack_alignment = v; break;
  case 0xCF2: gl->unpack_row = v; break;
  default: if (v) UNSURE_ONCE("OpenGL: pixel store 0x%x = %u", (u32)ARG(0), v);
  }
}
static u32 channels(u32 format) { switch (format) { case GL_RGBA: case GL_BGRA: return 4; case GL_RGB: case GL_BGR: return 3; case GL_LUMINANCE_ALPHA: return 2; case GL_LUMINANCE: case GL_ALPHA: return 1; default: return 0; } }
// A pixel's components are read as OpenGL reads them (red, green, blue, alpha), and of those a texture has what its format keeps:
// a luminance is the red
static void texel(u8 *o, const u8 *s, u32 format, int keep) {
  switch (format) {
  case GL_RGBA: memcpy(o, s, 4); break; case GL_BGRA: o[0] = s[2]; o[1] = s[1]; o[2] = s[0]; o[3] = s[3]; break; case GL_RGB: memcpy(o, s, 3); o[3] = 255; break; case GL_BGR: o[0] = s[2]; o[1] = s[1]; o[2] = s[0]; o[3] = 255; break;
  case GL_LUMINANCE_ALPHA: o[0] = o[1] = o[2] = s[0]; o[3] = s[1]; break; case GL_LUMINANCE: o[0] = o[1] = o[2] = s[0]; o[3] = 255; break; default: o[0] = o[1] = o[2] = 0; o[3] = s[0];
  }
  if (keep == KEEPS_ALPHA) o[0] = o[1] = o[2] = 0;
  if (keep == KEEPS_LUMINANCE || keep == KEEPS_LUMINANCE_ALPHA) o[1] = o[2] = o[0];
  if (keep == KEEPS_RGB || keep == KEEPS_LUMINANCE) o[3] = 255;
}
// GL_UNSIGNED_INT_8_8_8_8_REV: the first component in the lowest byte, so four bytes in order
static int bytes_each(u32 format, u32 type) { return type == GL_UNSIGNED_BYTE || (type == 0x8367 && channels(format) == 4); }
// (x, y, w, h) of a texture's level from pixels in the app's memory, as RGBA8
static void upload(Tex *t, u32 level, u32 x, u32 y, u32 w, u32 h, u32 format, u32 type, u64 src) {
  u32 n = channels(format), row = ((gl->unpack_row ? gl->unpack_row : w) * n + gl->unpack_alignment - 1) / gl->unpack_alignment * gl->unpack_alignment;
  if (!n || !bytes_each(format, type)) { UNSURE_ONCE("OpenGL: pixels of format 0x%x, type 0x%x", format, type); return; }
  u32 most = (4u << 20) / (4 * w); if (!most) most = 1;
  for (u32 r = 0; r < h; r += most) {
    u32 k = h - r < most ? h - r : most; u8 *p = rt_gpu_rec_begin(GPU_R_WRITE_TEXTURE, 36 + 4 * w * k); u32 head[9] = {t->gpu, level, x, y + r, 0, w, k, 1, 4 * w}; memcpy(p, head, 36); p += 36;
    for (u32 j = 0; j < k; j++, p += 4 * (size_t)w) {
      const u8 *s = (const u8 *)GP(src + (u64)(r + j) * row); if (format == GL_RGBA && t->keep == KEEPS_ALL) { memcpy(p, s, 4 * (size_t)w); continue; }
      for (u32 i = 0; i < w; i++, s += n) texel(p + 4 * i, s, format, t->keep);
    }
    rt_gpu_rec_end_quiet();
  }
  t->pixels |= 1u << level; gl->texture_bytes += 4ull * w * h;
}
static int kept(u32 internal) {   // -1: not done
  switch (internal) {
  case 4: case GL_RGBA: case 0x8058: return KEEPS_ALL; case GL_ALPHA: case 0x803C: return KEEPS_ALPHA; case 3: case GL_RGB: case 0x8051: return KEEPS_RGB;
  case 1: case GL_LUMINANCE: case 0x8040: return KEEPS_LUMINANCE; case 2: case GL_LUMINANCE_ALPHA: case 0x8045: return KEEPS_LUMINANCE_ALPHA; default: return -1;
  }
}
IMP(opengl32, glTexImage2D) {   // (target, level, internal format, width, height, border, format, type, pixels or 0)
  CURRENT; s32 level = (s32)ARG(1), w = (s32)ARG(3), h = (s32)ARG(4); int keep = kept((u32)ARG(2)); u64 src = ARG(8);
  if ((u32)ARG(0) != GL_TEXTURE_2D || ARG(5) & 1) { UNSURE_ONCE("OpenGL: glTexImage2D of target 0x%x, border %d", (u32)ARG(0), (s32)ARG(5)); return; }
  if (w < 0 || h < 0 || w > TEXTURE_MOST || h > TEXTURE_MOST || level < 0 || level > (s32)last_of(TEXTURE_MOST, 1)) { error_is(GL_INVALID_VALUE); return; }
  if (keep < 0) { UNSURE_ONCE("OpenGL: a texture of internal format 0x%x", (u32)ARG(2)); keep = KEEPS_ALL; }
  Tex *t = bound_texture(); if (!t) return; t->samp = 0; u32 l = (u32)level;
  if (l) {   // a level beside level 0, whose size says this one's
    if (!t->gpu || l > last_of(t->w, t->h) || (u32)w != side_of(t->w, l) || (u32)h != side_of(t->h, l)) { t->defined &= ~(1u << l); if (w && h) UNSURE_ONCE("OpenGL: a texture's level %d of %dx%d, which is not level 0's size halved", level, w, h); return; }
    if (l >= t->levels) remake(t, last_of(t->w, t->h) + 1, 0);
  } else if (!t->gpu || t->w != (u32)w || t->h != (u32)h) {
    leave(t->gpu); destroy(&t->gpu); t->w = (u32)w; t->h = (u32)h; t->flags = 0; t->defined = t->pixels = 0; t->levels = w && h && mipmapped(t) ? last_level(t) ? last_of(t->w, t->h) + 1 : 1 : 1;
    if (!w || !h) return;
    t->gpu = resource(2, DXGI_RGBA8, t->w, t->h, t->levels, 0);
  }
  if (!l) t->keep = keep;
  t->defined |= 1u << l;
  if (src) upload(t, l, 0, 0, (u32)w, (u32)h, (u32)ARG(6), (u32)ARG(7), src);
  else if (opaque(t) && t->flags & IS_TARGET) level_drawn(t->gpu, l, (u32)w, (u32)h, 1, 0, 0, 0);
  if (!l && src && t->own) mipmaps(t);
}
IMP(opengl32, glTexSubImage2D) {   // (target, level, x, y, width, height, format, type, pixels)
  CURRENT; s32 x = (s32)ARG(2), y = (s32)ARG(3), w = (s32)ARG(4), h = (s32)ARG(5); u32 l = (u32)ARG(1); Tex *t = bound_texture();
  if ((u32)ARG(0) != GL_TEXTURE_2D) { UNSURE_ONCE("OpenGL: glTexSubImage2D of target 0x%x", (u32)ARG(0)); return; }
  if (l > last_of(TEXTURE_MOST, 1)) { error_is(GL_INVALID_VALUE); return; }
  if (!t || !t->gpu || !(t->defined >> l & 1)) { error_is(GL_INVALID_OPERATION); return; }
  if (x < 0 || y < 0 || w < 0 || h < 0 || (s64)x + w > side_of(t->w, l) || (s64)y + h > side_of(t->h, l)) { error_is(GL_INVALID_VALUE); return; }
  if (w && h) { upload(t, l, (u32)x, (u32)y, (u32)w, (u32)h, (u32)ARG(6), (u32)ARG(7), ARG(8)); if (!l && t->own) mipmaps(t); }
}
IMP(opengl32, glReadPixels) {   // (x, y, width, height, format, type, pixels)
  CURRENT; s32 x = (s32)ARG(0), y = (s32)ARG(1), w = (s32)ARG(2), h = (s32)ARG(3); u32 format = (u32)ARG(4), n = channels(format); u64 out = ARG(6); Target t;
  if (w < 0 || h < 0) { error_is(GL_INVALID_VALUE); return; }
  if (n < 3 || !bytes_each(format, (u32)ARG(5))) { UNSURE_ONCE("OpenGL: glReadPixels of format 0x%x, type 0x%x", format, (u32)ARG(5)); return; }
  if (!target(&t)) return;
  u8 *all = calloc((size_t)t.w * t.h, 4); if (!all) return; u32 r[8] = {t.color, 0, 0, t.w, t.h, 4 * t.w, (u32)(uptr)all, (u32)((u64)(uptr)all >> 32)};
  rec(GPU_R_READ_TEXTURE, r, 8); rt_gpu_drain();   // (the pass goes on after it: web/gpu/explicit.js)
  if (rt_gpu_lost()) { free(all); gl->error = 0x507; return; }   // GL_CONTEXT_LOST: once for each read, as for a 32-bit program
  u32 row = ((u32)w * n + gl->pack_alignment - 1) / gl->pack_alignment * gl->pack_alignment; int window_ = !t.flip, bgr = format == GL_BGR || format == GL_BGRA;   // (the window's texture is BGRA)
  for (s32 j = 0; j < h; j++) for (s32 i = 0; i < w; i++) {
    s64 sx = (s64)x + i, sy = window_ ? (s64)t.h - 1 - y - j : (s64)y + j; if (sx < 0 || sy < 0 || sx >= t.w || sy >= t.h) continue;   // (outside the target: not defined)
    const u8 *s = all + 4 * ((size_t)sy * t.w + (size_t)sx); u8 *d = (u8 *)GP(out + (u64)j * row + (u64)i * n); int turn = window_ != bgr;
    d[0] = s[turn ? 2 : 0]; d[1] = s[1]; d[2] = s[turn ? 0 : 2]; if (n == 4) d[3] = s[3];
  }
  free(all);
}
IMP(opengl32, glGenerateMipmap) { CURRENT; if ((u32)ARG(0) != GL_TEXTURE_2D) { UNSURE_ONCE("OpenGL: glGenerateMipmap of target 0x%x", (u32)ARG(0)); return; } Tex *t = bound_texture(); if (!t || !(t->defined & 1)) { error_is(GL_INVALID_OPERATION); return; } t->samp = 0; mipmaps(t); }

// ---- buffer objects: their bytes are kept here, and a draw reads from them as from the app's memory ----
IMP(opengl32, glGenBuffers) { CURRENT; generate(c, &gl->buffers, sizeof(Buf)); }
static u32 *binding(u32 t) { if (t == GL_ARRAY_BUFFER) return &gl->array_buffer; if (t == GL_ELEMENT_ARRAY_BUFFER) return &gl->element_buffer; error_is(GL_INVALID_ENUM); return 0; }
IMP(opengl32, glBindBuffer) { CURRENT; if ((u32)ARG(0) == 0x88EB || (u32)ARG(0) == 0x88EC) { if (ARG(1)) UNSURE_ONCE("OpenGL: a buffer that pixels are read from or written to (GL_PIXEL_PACK_BUFFER, GL_PIXEL_UNPACK_BUFFER)"); return; } u32 *b = binding((u32)ARG(0)); if (!b) return; *b = (u32)ARG(1); if (*b) object(&gl->buffers, *b, sizeof(Buf)); }
IMP(opengl32, glDeleteBuffers) {
  CURRENT;
  for (s32 i = 0; i < (s32)ARG(0); i++) {
    u32 name = M32(ARG(1) + 4 * (u64)i); Buf *b = named(&gl->buffers, name); if (!b) continue;
    free(b->data); free(b); gl->buffers.at[name] = 0; if (gl->array_buffer == name) gl->array_buffer = 0; if (gl->element_buffer == name) gl->element_buffer = 0;
    for (u32 k = 0; k < ATTRIBS; k++) if (gl->attrib[k].buffer == name) { gl->attrib[k].buffer = 0; gl->attrib[k].ptr = 0; }
  }
}
IMP(opengl32, glBufferData) {   // (target, size, bytes or 0, usage)
  CURRENT; u32 *n = binding((u32)ARG(0)); if (!n) return; Buf *b = named(&gl->buffers, *n); s64 size = (s64)ARG(1);
  if (!b) { error_is(GL_INVALID_OPERATION); return; } if (size < 0) { error_is(GL_INVALID_VALUE); return; }
  u8 *d = size > (s64)1 << 31 ? 0 : calloc(1, (size_t)size + 1); if (!d) { error_is(GL_OUT_OF_MEMORY); return; } if (ARG(2)) memcpy(d, (void *)GP(ARG(2)), (size_t)size);
  free(b->data); b->data = d; b->size = (u64)size; b->usage = (u32)ARG(3); b->mapped = 0;
}
IMP(opengl32, glBufferSubData) {   // (target, offset, size, bytes)
  CURRENT; u32 *n = binding((u32)ARG(0)); if (!n) return; Buf *b = named(&gl->buffers, *n); u64 at = ARG(1), size = ARG(2);
  if (!b || !b->data) { error_is(GL_INVALID_OPERATION); return; } if (at > b->size || size > b->size - at) { error_is(GL_INVALID_VALUE); return; }
  memcpy(b->data + at, (void *)GP(ARG(3)), (size_t)size);
}
static Buf *bound_buffer(u32 t) { u32 *n = binding(t); if (!n) return 0; Buf *b = named(&gl->buffers, *n); if (!b) error_is(GL_INVALID_OPERATION); return b; }
IMP(opengl32, glMapBuffer) {   // (target, access): the bytes themselves
  CURRENT_OR(0); Buf *b = bound_buffer((u32)ARG(0)); if (!b) { RET(0); return; } if (b->mapped || !b->data) { error_is(GL_INVALID_OPERATION); RET(0); return; }
  b->mapped = 1; RET((uptr)b->data);
}
IMP(opengl32, glUnmapBuffer) { CURRENT_OR(0); Buf *b = bound_buffer((u32)ARG(0)); if (b && !b->mapped) error_is(GL_INVALID_OPERATION); RET(b && b->mapped); if (b) b->mapped = 0; }
IMP(opengl32, glGetBufferParameteriv) {
  CURRENT; Buf *b = bound_buffer((u32)ARG(0)); if (!b) return;
  switch ((u32)ARG(1)) { case 0x8764: M32(ARG(2)) = (u32)b->size; break; case 0x8765: M32(ARG(2)) = b->usage ? b->usage : 0x88E4; break; case 0x88BB: M32(ARG(2)) = 0x88BA; break; case 0x88BC: M32(ARG(2)) = (u32)b->mapped; break; default: error_is(GL_INVALID_ENUM); }
}

// ---- vertex attributes ----
IMP(opengl32, glVertexAttribPointer) {   // (index, size, type, normalized, stride, pointer)
  CURRENT; u32 i = (u32)ARG(0), size = (u32)ARG(1), type = (u32)ARG(2); s32 stride = (s32)ARG(4);
  if (i >= ATTRIBS || size < 1 || size > 4 || stride < 0) { error_is(GL_INVALID_VALUE); return; } if (!type_size(type)) { error_is(GL_INVALID_ENUM); return; }
  Attrib *a = &gl->attrib[i]; a->size = size; a->type = type; a->normalized = (u8)ARG(3) != 0; a->stride = (u32)stride; a->ptr = ARG(5); a->buffer = gl->array_buffer;
}
static void array_on(u32 i, int on) { if (i < ATTRIBS) gl->attrib[i].on = on; else error_is(GL_INVALID_VALUE); }
IMP(opengl32, glEnableVertexAttribArray) { CURRENT; array_on((u32)ARG(0), 1); }
IMP(opengl32, glDisableVertexAttribArray) { CURRENT; array_on((u32)ARG(0), 0); }
static float stack_float(Cpu *c, int n) { u32 b = (u32)ARG(n); float f; memcpy(&f, &b, 4); return f; }   // (an argument past the fourth)
static void attrib_value(u32 i, float x, float y, float z, float w) { if (i >= ATTRIBS) error_is(GL_INVALID_VALUE); else { float v[4] = {x, y, z, w}; memcpy(gl->attrib[i].value, v, 16); } }
IMP(opengl32, glVertexAttrib1f) { CURRENT; attrib_value((u32)ARG(0), FA(1), 0, 0, 1); }
IMP(opengl32, glVertexAttrib2f) { CURRENT; attrib_value((u32)ARG(0), FA(1), FA(2), 0, 1); }
IMP(opengl32, glVertexAttrib3f) { CURRENT; attrib_value((u32)ARG(0), FA(1), FA(2), FA(3), 1); }
IMP(opengl32, glVertexAttrib4f) { CURRENT; attrib_value((u32)ARG(0), FA(1), FA(2), FA(3), stack_float(c, 4)); }
static void attrib_values(Cpu *c, u32 n) { CURRENT; float v[4] = {0, 0, 0, 1}; memcpy(v, (void *)GP(ARG(1)), 4 * n); attrib_value((u32)ARG(0), v[0], v[1], v[2], v[3]); }
IMP(opengl32, glVertexAttrib1fv) { attrib_values(c, 1); }
IMP(opengl32, glVertexAttrib2fv) { attrib_values(c, 2); }
IMP(opengl32, glVertexAttrib3fv) { attrib_values(c, 3); }
IMP(opengl32, glVertexAttrib4fv) { attrib_values(c, 4); }

// ---- shaders and programs ----
static Shader *shader_of(u32 name) { Shader *s = named(&gl->shaders, name); if (s && s->kind == 1) return s; error_is(s ? GL_INVALID_OPERATION : GL_INVALID_VALUE); return 0; }
static Program *program_of(u32 name) { Program *p = named(&gl->shaders, name); if (p && p->kind == 2) return p; error_is(p ? GL_INVALID_OPERATION : GL_INVALID_VALUE); return 0; }
// `compiled` holds the stage a shader is of in its high half, and in bit 0 whether its text was taken
static u8 stage_of(const Shader *s) { return s->compiled >> 4; }
IMP(opengl32, glCreateShader) {
  CURRENT_OR(0); u32 type = (u32)ARG(0); if (type != GL_VERTEX_SHADER && type != GL_FRAGMENT_SHADER) { error_is(GL_INVALID_ENUM); RET(0); return; }
  u32 n = free_name(&gl->shaders); Shader *s = object(&gl->shaders, n, sizeof *s); if (!s) { RET(0); return; } s->kind = 1; s->compiled = (u8)((type == GL_FRAGMENT_SHADER ? GL_GLSL_FRAGMENT : GL_GLSL_VERTEX) << 4); RET(n);
}
IMP(opengl32, glCreateProgram) { CURRENT_OR(0); u32 n = free_name(&gl->shaders); Program *p = object(&gl->shaders, n, sizeof *p); if (p) p->kind = 2; RET(p ? n : 0); }
static void shader_free(u32 name) { Shader *s = named(&gl->shaders, name); if (!s || s->refs || !s->gone) return; free(s->text); free(s->log); free(s->taken); free(s); gl->shaders.at[name] = 0; }   // once deleted and in no program
IMP(opengl32, glDeleteShader) { CURRENT; if (!ARG(0)) return; Shader *s = shader_of((u32)ARG(0)); if (!s) return; s->gone = 1; shader_free((u32)ARG(0)); }
static void exe_free(Exe *x) { if (!x) return; pipelines_drop(x->vs); destroy(&x->vs); destroy(&x->fs); free(x); }
static void program_free(u32 name) {
  Program *p = named(&gl->shaders, name); exe_free(p->exe);
  for (int i = 0; i < ATTACHED; i++) { Shader *s = named(&gl->shaders, p->attached[i]); if (s) { s->refs--; shader_free(p->attached[i]); } }
  free(p); gl->shaders.at[name] = 0;
}
IMP(opengl32, glDeleteProgram) { CURRENT; u32 n = (u32)ARG(0); if (!n || !program_of(n)) return; if (gl->program == n) ((Program *)named(&gl->shaders, n))->gone = 1; else program_free(n); }   // (the one in use goes when it is no longer)
IMP(opengl32, glShaderSource) {   // (shader, count, strings, their lengths or 0)
  CURRENT; Shader *s = shader_of((u32)ARG(0)); s32 n = (s32)ARG(1); u64 at = ARG(2), lens = ARG(3); if (!s) return; if (n < 0) { error_is(GL_INVALID_VALUE); return; }
  size_t total = 0; char *t = calloc(1, 1);
  for (s32 i = 0; t && i < n; i++) { const char *q = GSTR(M64(at + 8 * (u64)i)); s32 l = lens ? (s32)M32(lens + 4 * (u64)i) : -1; size_t k = l < 0 ? strlen(q) : (size_t)l; char *m = realloc(t, total + k + 1); if (!m) break; t = m; memcpy(t + total, q, k); t[total += k] = 0; }
  free(s->text); s->text = t;
}
IMP(opengl32, glCompileShader) {   // the text is translated once for its mistakes; the program's stages are made when it is linked
  CURRENT; Shader *s = shader_of((u32)ARG(0)); if (!s) return; u8 stage = stage_of(s); const char *text = s->text ? s->text : "";
  GlslProgram *p = calloc(1, sizeof *p); size_t len = strlen(text), cap = 32 * len + 8192; char *out = malloc(cap); p->alone = 1;
  size_t n = gl_glsl_wgsl(text, len, stage, p, out, cap); free(s->log); s->log = calloc(1, LOG); free(s->taken); s->taken = n ? strdup(text) : 0; s->compiled = (u8)(stage << 4 | (s->taken != 0));
  if (!n) { snprintf(s->log, LOG, "0:%d: error: %s\n", p->error_line, p->error); com_unsure("OpenGL: a %s shader is not translated: line %d: %s", stage ? "fragment" : "vertex", p->error_line, p->error); }
  free(out); free(p);
}
IMP(opengl32, glAttachShader) {
  CURRENT; Program *p = program_of((u32)ARG(0)); Shader *s = p ? shader_of((u32)ARG(1)) : 0; if (!s) return; int at = -1;
  for (int i = 0; i < ATTACHED; i++) { if (p->attached[i] == (u32)ARG(1)) { error_is(GL_INVALID_OPERATION); return; } if (!p->attached[i] && at < 0) at = i; }
  if (at < 0) { UNSURE_ONCE("OpenGL: more than %d shaders in a program", ATTACHED); return; }
  p->attached[at] = (u32)ARG(1); s->refs++;
}
IMP(opengl32, glDetachShader) {
  CURRENT; Program *p = program_of((u32)ARG(0)); if (!p || !ARG(1)) return;
  for (int i = 0; i < ATTACHED; i++) if (p->attached[i] == (u32)ARG(1)) { p->attached[i] = 0; Shader *s = named(&gl->shaders, (u32)ARG(1)); if (s) { s->refs--; shader_free((u32)ARG(1)); } return; }
  error_is(GL_INVALID_OPERATION);
}
IMP(opengl32, glBindAttribLocation) {   // (program, location, name): for its next link
  CURRENT; Program *p = program_of((u32)ARG(0)); u32 at = (u32)ARG(1); const char *n = GSTR(ARG(2)); if (!p) return; if (at >= ATTRIBS) { error_is(GL_INVALID_VALUE); return; }
  if (!strncmp(n, "gl_", 3)) { error_is(GL_INVALID_OPERATION); return; } if (strlen(n) >= GL_GLSL_NAME) return;   // (a name longer than any this translates)
  int i = 0; while (i < p->bound.bound_count && strcmp(p->bound.bound[i].name, n)) i++;
  if (i == ATTRIBS) { UNSURE_ONCE("OpenGL: more than %d attribute locations bound", ATTRIBS); return; }
  strcpy(p->bound.bound[i].name, n); p->bound.bound[i].place = (int)at; if (i == p->bound.bound_count) p->bound.bound_count++;
}
IMP(opengl32, glLinkProgram) {
  CURRENT; Program *p = program_of((u32)ARG(0)); if (!p) return; Shader *st[2] = {0, 0}; int twice = 0;
  for (int i = 0; i < ATTACHED; i++) { Shader *s = named(&gl->shaders, p->attached[i]); if (!s) continue; if (st[stage_of(s)]) twice = 1; st[stage_of(s)] = s; }
  p->linked = 0; p->log[0] = 0;
  if (!st[0] || !st[1] || twice) { snprintf(p->log, LOG, "error: a program takes one vertex and one fragment shader here\n"); UNSURE_ONCE("OpenGL: a program without one shader of each kind"); return; }
  Exe *x = calloc(1, sizeof *x); char *out[2] = {0, 0}; size_t len[2] = {0, 0}; int ok = x != 0; if (x) x->info = p->bound;
  for (int k = 0; ok && k < 2; k++) {
    if (!(st[k]->compiled & 1)) { snprintf(p->log, LOG, "error: the %s shader is not compiled\n", k ? "fragment" : "vertex"); ok = 0; break; }
    size_t n = strlen(st[k]->taken), cap = 32 * n + 8192; out[k] = malloc(cap); len[k] = out[k] ? gl_glsl_wgsl(st[k]->taken, n, k, &x->info, out[k], cap) : 0;
    if (!len[k]) { snprintf(p->log, LOG, "%s shader, line %d: error: %s\n", k ? "fragment" : "vertex", x->info.error_line, x->info.error); ok = 0; }
  }
  for (int i = 0; ok && i < x->info.attrib_count; i++) for (int j = 0; j < i; j++) if (x->info.attribs[i].place == x->info.attribs[j].place) { snprintf(p->log, LOG, "error: two attributes at location %d\n", x->info.attribs[i].place); ok = 0; }
  if (ok) { x->vs = shader_record(out[0], len[0]); x->fs = shader_record(out[1], len[1]); exe_free(p->exe); p->exe = x; p->linked = 1; } else free(x);   // (a link that fails leaves what was: a program in use goes on drawing)
  free(out[0]); free(out[1]);
}
IMP(opengl32, glUseProgram) {
  CURRENT; u32 n = (u32)ARG(0), was = gl->program; if (n) { Program *p = program_of(n); if (!p) return; if (!p->linked) { error_is(GL_INVALID_OPERATION); return; } }
  gl->program = n; Program *w = named(&gl->shaders, was); if (w && was != n && w->gone) program_free(was);
}
IMP(opengl32, glValidateProgram) { CURRENT; program_of((u32)ARG(0)); }
IMP(opengl32, glIsProgram) { CURRENT_OR(0); Program *p = named(&gl->shaders, (u32)ARG(0)); RET(p && p->kind == 2); }
IMP(opengl32, glIsShader) { CURRENT_OR(0); Shader *s = named(&gl->shaders, (u32)ARG(0)); RET(s && s->kind == 1); }
IMP(opengl32, glGetShaderiv) {
  CURRENT; Shader *s = shader_of((u32)ARG(0)); if (!s) return; u32 v = 0;
  switch ((u32)ARG(1)) { case 0x8B4F: v = stage_of(s) ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER; break; case 0x8B80: v = s->gone; break; case 0x8B81: v = s->compiled & 1; break;
  case 0x8B84: v = s->log && s->log[0] ? (u32)strlen(s->log) + 1 : 0; break; case 0x8B88: v = s->text ? (u32)strlen(s->text) + 1 : 0; break; default: error_is(GL_INVALID_ENUM); return; }
  M32(ARG(2)) = v;
}
static u32 longest(const GlslVar *v, int n) { size_t m = 0; for (int i = 0; i < n; i++) if (strlen(v[i].name) + 1 > m) m = strlen(v[i].name) + 1; return (u32)m; }   // of the names, the 0 after it counted
IMP(opengl32, glGetProgramiv) {
  CURRENT; Program *p = program_of((u32)ARG(0)); if (!p) return; u32 v = 0;
  switch ((u32)ARG(1)) { case 0x8B80: v = p->gone; break; case 0x8B82: case 0x8B83: v = p->linked; break; case 0x8B84: v = p->log[0] ? (u32)strlen(p->log) + 1 : 0; break;
  case 0x8B85: for (int i = 0; i < ATTACHED; i++) v += p->attached[i] != 0; break; case 0x8B86: if (p->linked) v = (u32)p->exe->info.uniform_count; break; case 0x8B89: if (p->linked) v = (u32)p->exe->info.attrib_count; break;
  case 0x8B87: if (p->linked) v = longest(p->exe->info.uniforms, p->exe->info.uniform_count); break; case 0x8B8A: if (p->linked) v = longest(p->exe->info.attribs, p->exe->info.attrib_count); break; default: error_is(GL_INVALID_ENUM); return; }
  M32(ARG(2)) = v;
}
static void give_log(Cpu *c, const char *s) {   // (object, room, length or 0, text)
  s32 room = (s32)ARG(1); if (room < 0) { error_is(GL_INVALID_VALUE); return; } u32 n = s ? (u32)strlen(s) : 0; if (room && n > (u32)room - 1) n = (u32)room - 1; if (!room) n = 0;
  if (room) { memcpy(GSTR(ARG(3)), s ? s : "", n); GSTR(ARG(3))[n] = 0; } if (ARG(2)) M32(ARG(2)) = n;
}
IMP(opengl32, glGetShaderInfoLog) { CURRENT; Shader *s = shader_of((u32)ARG(0)); if (s) give_log(c, s->log); }
IMP(opengl32, glGetProgramInfoLog) { CURRENT; Program *p = program_of((u32)ARG(0)); if (p) give_log(c, p->log); }
IMP(opengl32, glGetAttribLocation) {
  CURRENT_OR(~0ull); Program *p = program_of((u32)ARG(0)); if (p && !p->linked) error_is(GL_INVALID_OPERATION); s32 at = -1;
  if (p && p->linked) for (int i = 0; i < p->exe->info.attrib_count; i++) if (!strcmp(p->exe->info.attribs[i].name, GSTR(ARG(1)))) at = p->exe->info.attribs[i].place;
  RET((u64)(s64)at);
}
IMP(opengl32, glGetUniformLocation) {   // a uniform's location is its number
  CURRENT_OR(~0ull); Program *p = program_of((u32)ARG(0)); if (p && !p->linked) error_is(GL_INVALID_OPERATION); s32 at = -1;
  if (p && p->linked) for (int i = 0; i < p->exe->info.uniform_count; i++) if (!strcmp(p->exe->info.uniforms[i].name, GSTR(ARG(1)))) at = i;
  RET((u64)(s64)at);
}
static void active(Cpu *c, int attribs) {   // (program, number, room, length or 0, size, type, name)
  CURRENT; Program *p = program_of((u32)ARG(0)); if (!p) return; u32 i = (u32)ARG(1), n = !p->linked ? 0 : (u32)(attribs ? p->exe->info.attrib_count : p->exe->info.uniform_count); s32 room = (s32)ARG(2);
  if (i >= n || room < 0) { error_is(GL_INVALID_VALUE); return; } const GlslVar *v = attribs ? &p->exe->info.attribs[i] : &p->exe->info.uniforms[i];
  static const u16 types[] = {0, GL_FLOAT, 0x8B50, 0x8B51, 0x8B52, GL_INT, 0x8B56, 0x8B5A, 0x8B5B, 0x8B5C, 0x8B5E}; u32 k = (u32)strlen(v->name); if (room && k > (u32)room - 1) k = (u32)room - 1; if (!room) k = 0;
  if (room) { memcpy(GSTR(ARG(6)), v->name, k); GSTR(ARG(6))[k] = 0; } if (ARG(3)) M32(ARG(3)) = k; M32(ARG(4)) = 1; M32(ARG(5)) = types[v->type];
}
IMP(opengl32, glGetActiveUniform) { active(c, 0); }
IMP(opengl32, glGetActiveAttrib) { active(c, 1); }
static Exe *in_use(void) { Program *p = named(&gl->shaders, gl->program); return p ? p->exe : 0; }
// `n` components for the uniform at a location of the program in use; whole: ints were given (OpenGL 2.1, 2.15.3: a bool takes
// either, a sampler and an int take ints, a float floats)
static void uniform(s32 at, u32 n, const float *v, int whole) {
  Exe *p = in_use(); if (!p) { error_is(GL_INVALID_OPERATION); return; } if (at == -1) return;
  if (at < 0 || at >= p->info.uniform_count) { error_is(GL_INVALID_OPERATION); return; } int t = p->info.uniforms[at].type; float *o = p->slots[p->info.uniforms[at].place];
  if (t == GLSL_BOOL ? n != 1 : t == GLSL_INT || t == GLSL_SAMPLER2D ? n != 1 || !whole : t < GLSL_FLOAT || t > GLSL_VEC4 || n != (u32)(t - GLSL_FLOAT + 1) || whole) { error_is(GL_INVALID_OPERATION); return; }
  if (t == GLSL_SAMPLER2D && (v[0] < 0 || v[0] >= UNITS)) { error_is(GL_INVALID_VALUE); return; }
  if (t == GLSL_BOOL) o[0] = v[0] != 0; else memcpy(o, v, 4 * n);
}
static void uniform_v(Cpu *c, u32 n, int whole) {   // (location, count, values): an array of one, as there are no others
  CURRENT; s32 count = (s32)ARG(1); float v[4]; if (count < 0) { error_is(GL_INVALID_VALUE); return; } if (!count) return; if (count > 1) { error_is(GL_INVALID_OPERATION); return; }
  for (u32 i = 0; i < n; i++) { u32 b = M32(ARG(2) + 4 * i); if (whole) v[i] = (float)(s32)b; else memcpy(&v[i], &b, 4); }
  uniform((s32)ARG(0), n, v, whole);
}
IMP(opengl32, glUniform1f) { CURRENT; uniform((s32)ARG(0), 1, (float[]){FA(1)}, 0); }
IMP(opengl32, glUniform2f) { CURRENT; uniform((s32)ARG(0), 2, (float[]){FA(1), FA(2)}, 0); }
IMP(opengl32, glUniform3f) { CURRENT; uniform((s32)ARG(0), 3, (float[]){FA(1), FA(2), FA(3)}, 0); }
IMP(opengl32, glUniform4f) { CURRENT; uniform((s32)ARG(0), 4, (float[]){FA(1), FA(2), FA(3), stack_float(c, 4)}, 0); }
IMP(opengl32, glUniform1i) { CURRENT; uniform((s32)ARG(0), 1, (float[]){(float)(s32)ARG(1)}, 1); }
IMP(opengl32, glUniform1fv) { uniform_v(c, 1, 0); }
IMP(opengl32, glUniform2fv) { uniform_v(c, 2, 0); }
IMP(opengl32, glUniform3fv) { uniform_v(c, 3, 0); }
IMP(opengl32, glUniform4fv) { uniform_v(c, 4, 0); }
IMP(opengl32, glUniform1iv) { uniform_v(c, 1, 1); }
static void uniform_matrix(Cpu *c, int side) {   // (location, count, transpose, values)
  CURRENT; Exe *p = in_use(); s32 at = (s32)ARG(0), count = (s32)ARG(1); if (!p) { error_is(GL_INVALID_OPERATION); return; } if (count < 0) { error_is(GL_INVALID_VALUE); return; } if (at == -1 || !count) return;
  if (at < 0 || at >= p->info.uniform_count || p->info.uniforms[at].type != GLSL_MAT2 + side - 2 || count > 1) { error_is(GL_INVALID_OPERATION); return; }
  float m[16], (*o)[4] = &p->slots[p->info.uniforms[at].place]; int turned = (u8)ARG(2) != 0; memcpy(m, (void *)GP(ARG(3)), 4 * (size_t)(side * side));
  for (int i = 0; i < side; i++) for (int j = 0; j < side; j++) o[i][j] = turned ? m[j * side + i] : m[i * side + j];   // a column in each slot
}
IMP(opengl32, glUniformMatrix2fv) { uniform_matrix(c, 2); }
IMP(opengl32, glUniformMatrix3fv) { uniform_matrix(c, 3); }
IMP(opengl32, glUniformMatrix4fv) { uniform_matrix(c, 4); }

// ---- framebuffer objects ----
IMP(opengl32, glGenFramebuffers) { CURRENT; generate(c, &gl->fbos, sizeof(Fbo)); }
IMP(opengl32, glGenRenderbuffers) { CURRENT; generate(c, &gl->rbufs, sizeof(Rbuf)); }
IMP(opengl32, glBindFramebuffer) { CURRENT; if ((u32)ARG(0) != GL_FRAMEBUFFER) UNSURE_ONCE("OpenGL: framebuffer target 0x%x (drawn into and read from)", (u32)ARG(0)); gl->fbo = (u32)ARG(1); if (gl->fbo) { Fbo *f = object(&gl->fbos, gl->fbo, sizeof *f); if (f) f->bound = 1; } }
IMP(opengl32, glBindRenderbuffer) { CURRENT; gl->rbuf = (u32)ARG(1); if (gl->rbuf) { Rbuf *r = object(&gl->rbufs, gl->rbuf, sizeof *r); if (r) r->bound = 1; } }
IMP(opengl32, glRenderbufferStorage) {   // (target, format, width, height)
  CURRENT; Rbuf *r = named(&gl->rbufs, gl->rbuf); u32 f = (u32)ARG(1); s32 w = (s32)ARG(2), h = (s32)ARG(3); if (!r) { error_is(GL_INVALID_OPERATION); return; }
  if (w < 0 || h < 0 || w > TEXTURE_MOST || h > TEXTURE_MOST) { error_is(GL_INVALID_VALUE); return; }
  if (f != 0x1902 && f != 0x81A5 && f != 0x81A6 && f != 0x81A7 && f != 0x84F9 && f != 0x88F0) { UNSURE_ONCE("OpenGL: a renderbuffer of format 0x%x (depth ones are done)", f); return; }   // GL_DEPTH_COMPONENT, 16, 24, 32, GL_DEPTH_STENCIL, 24_8
  if (r->gpu && gl->pass_depth == r->gpu) gl->pass_color = gl->pass_depth = 0;
  destroy(&r->gpu); r->w = (u32)w; r->h = (u32)h; if (w && h) r->gpu = resource(2, DXGI_D24S8, (u32)w, (u32)h, 1, IS_DEPTH | GPU_RESOURCE_SCALABLE);
}
// Texture 0: what is attached there, a texture or a renderbuffer, is no more
static void detach(Fbo *f, u32 at) {
  if (at == GL_COLOR_ATTACHMENT0) f->tex = 0;
  else if (at == GL_DEPTH_ATTACHMENT || at == GL_DEPTH_STENCIL_ATTACHMENT) f->rb = 0;
  else if (at != GL_STENCIL_ATTACHMENT && (at < GL_COLOR_ATTACHMENT0 || at > GL_COLOR_ATTACHMENT0 + 15)) error_is(GL_INVALID_ENUM);   // (the depth buffer has the stencil's bits; other colours have nothing)
}
IMP(opengl32, glFramebufferTexture2D) {   // (target, attachment, texture target, texture, level)
  CURRENT; Fbo *f = named(&gl->fbos, gl->fbo); if (!f) { error_is(GL_INVALID_OPERATION); return; } if (!ARG(3)) { detach(f, (u32)ARG(1)); return; }
  if ((u32)ARG(1) != GL_COLOR_ATTACHMENT0 || (u32)ARG(2) != GL_TEXTURE_2D || (u32)ARG(4)) { UNSURE_ONCE("OpenGL: a framebuffer's texture as attachment 0x%x, target 0x%x, level %u", (u32)ARG(1), (u32)ARG(2), (u32)ARG(4)); return; }
  if (!named(&gl->textures, (u32)ARG(3))) { error_is(GL_INVALID_OPERATION); return; } f->tex = (u32)ARG(3);
}
IMP(opengl32, glFramebufferRenderbuffer) {   // (target, attachment, GL_RENDERBUFFER, renderbuffer)
  CURRENT; Fbo *f = named(&gl->fbos, gl->fbo); u32 at = (u32)ARG(1); if (!f) { error_is(GL_INVALID_OPERATION); return; }
  if (at == GL_STENCIL_ATTACHMENT) return;   // (the depth buffer has the stencil's bits)
  if (at != GL_DEPTH_ATTACHMENT && at != GL_DEPTH_STENCIL_ATTACHMENT) { UNSURE_ONCE("OpenGL: a renderbuffer as attachment 0x%x", at); return; }
  if (ARG(3) && !named(&gl->rbufs, (u32)ARG(3))) { error_is(GL_INVALID_OPERATION); return; } f->rb = (u32)ARG(3);
}
IMP(opengl32, glCheckFramebufferStatus) { CURRENT_OR(0); RET(fbo_status()); }
IMP(opengl32, glDeleteFramebuffers) { CURRENT; for (s32 i = 0; i < (s32)ARG(0); i++) { u32 n = M32(ARG(1) + 4 * (u64)i); void *f = named(&gl->fbos, n); if (!f) continue; free(f); gl->fbos.at[n] = 0; if (gl->fbo == n) gl->fbo = 0; } }
IMP(opengl32, glDeleteRenderbuffers) {
  CURRENT;
  for (s32 i = 0; i < (s32)ARG(0); i++) {
    u32 n = M32(ARG(1) + 4 * (u64)i); Rbuf *r = named(&gl->rbufs, n); if (!r) continue;
    if (r->gpu && gl->pass_depth == r->gpu) gl->pass_color = gl->pass_depth = 0;
    destroy(&r->gpu); free(r); gl->rbufs.at[n] = 0; if (gl->rbuf == n) gl->rbuf = 0;
    for (u32 k = 0; k < gl->fbos.cap; k++) { Fbo *f = gl->fbos.at[k]; if (f && f->rb == n) f->rb = 0; }
  }
}
IMP(opengl32, glBlitFramebuffer) { CURRENT; UNSURE_ONCE("OpenGL: glBlitFramebuffer is not done"); }
IMP(opengl32, glRenderbufferStorageMultisample) { CURRENT; UNSURE_ONCE("OpenGL: a renderbuffer with samples is not done"); }

IMP(opengl32, glIsRenderbuffer) { CURRENT_OR(0); Rbuf *r = named(&gl->rbufs, (u32)ARG(0)); RET(r && r->bound); }
IMP(opengl32, glIsFramebuffer) { CURRENT_OR(0); Fbo *f = named(&gl->fbos, (u32)ARG(0)); RET(f && f->bound); }
IMP(opengl32, glGetRenderbufferParameteriv) {   // (GL_RENDERBUFFER, what, value)
  CURRENT; Rbuf *r = named(&gl->rbufs, gl->rbuf); u32 v; if ((u32)ARG(0) != GL_RENDERBUFFER) { error_is(GL_INVALID_ENUM); return; } if (!r) { error_is(GL_INVALID_OPERATION); return; }
  switch ((u32)ARG(1)) {
  case 0x8D42: v = r->w; break; case 0x8D43: v = r->h; break; case 0x8D44: v = r->gpu ? 0x88F0 : GL_RGBA; break;        // GL_RENDERBUFFER_WIDTH, HEIGHT, INTERNAL_FORMAT: GL_DEPTH24_STENCIL8 is what each is
  case 0x8D50: case 0x8D51: case 0x8D52: case 0x8D53: case 0x8CAB: v = 0; break;                                      // the bits of its colours; its samples
  case 0x8D54: v = r->gpu ? 24 : 0; break; case 0x8D55: v = r->gpu ? 8 : 0; break; default: error_is(GL_INVALID_ENUM); return;
  }
  M32(ARG(2)) = v;
}
IMP(opengl32, glGetFramebufferAttachmentParameteriv) {   // (target, attachment, what, value)
  CURRENT; Fbo *f = named(&gl->fbos, gl->fbo); u32 at = (u32)ARG(1), what = (u32)ARG(2), v = 0; if (!f) { UNSURE_ONCE("OpenGL: what a window's buffers are, asked as a framebuffer's"); error_is(GL_INVALID_OPERATION); return; }
  int color = at == GL_COLOR_ATTACHMENT0; if (!color && at != GL_DEPTH_ATTACHMENT && at != GL_STENCIL_ATTACHMENT && at != GL_DEPTH_STENCIL_ATTACHMENT) { error_is(GL_INVALID_ENUM); return; }
  u32 name = color ? f->tex : f->rb;
  switch (what) {
  case 0x8CD0: v = !name ? 0 : color ? 0x1702 : GL_RENDERBUFFER; break;                                                // its kind: GL_NONE, GL_TEXTURE
  case 0x8CD1: v = name; break;                                                                                        // its name
  case 0x8CD2: case 0x8CD3: case 0x8CD4: if (!name || !color) { error_is(GL_INVALID_ENUM); return; } v = 0; break;    // a texture's level, cube face, layer
  case 0x8210: v = 0x2601; break; case 0x8211: v = 0x8C17; break;                                                    // GL_LINEAR, not sRGB; GL_UNSIGNED_NORMALIZED
  case 0x8212: case 0x8213: case 0x8214: case 0x8215: v = name && color ? 8 : 0; break; case 0x8216: v = name && !color ? 24 : 0; break; case 0x8217: v = name && !color ? 8 : 0; break;
  default: error_is(GL_INVALID_ENUM); return;
  }
  M32(ARG(3)) = v;
}
static void no_such_texture(Cpu *c, u32 texture, const char *what) {
  CURRENT; Fbo *f = named(&gl->fbos, gl->fbo); if (!f) { error_is(GL_INVALID_OPERATION); return; } if (!texture) { detach(f, (u32)ARG(1)); return; }
  UNSURE_ONCE("OpenGL: a framebuffer's texture by %s: only 2D ones are done", what); error_is(GL_INVALID_OPERATION);
}
IMP(opengl32, glFramebufferTexture1D) { no_such_texture(c, (u32)ARG(3), "glFramebufferTexture1D"); }
IMP(opengl32, glFramebufferTexture3D) { no_such_texture(c, (u32)ARG(3), "glFramebufferTexture3D"); }
IMP(opengl32, glFramebufferTextureLayer) { no_such_texture(c, (u32)ARG(2), "glFramebufferTextureLayer"); }

// ---- wgl ----
static struct { Gl *at[64]; } contexts; static pthread_mutex_t contexts_lock = PTHREAD_MUTEX_INITIALIZER;
enum { HANDLE = 0x00020000 };
static int interval = 1; static u64 presents;   // (presents: two threads may show two windows)
void gl_window_gone(u64 window) {   // DestroyWindow's (gdi32.c). A context that is still on it draws into no window's buffers, which are shown nowhere
  pthread_mutex_lock(&contexts_lock); for (int i = 0; i < 64; i++) if (contexts.at[i] && contexts.at[i]->window == window) contexts.at[i]->window = 0; pthread_mutex_unlock(&contexts_lock);
  pthread_mutex_lock(&surfaces_lock); Surface **at = &surfaces; while (*at && (*at)->window != window) at = &(*at)->next;
  Surface *s = *at; if (s) { *at = s->next; destroy(&s->color); destroy(&s->depth); free(s); } pthread_mutex_unlock(&surfaces_lock);
}
static Gl *context_of(u64 h) { return h > HANDLE && h <= HANDLE + 64 ? contexts.at[h - HANDLE - 1] : 0; }
IMP(opengl32, wglCreateContext) {   // (dc)
  Gl *g = ARG(0) ? calloc(1, sizeof *g) : 0; u32 i = 0; if (!g) { SET_LAST_ERROR(6); RET(0); return; }
  g->unnamed = (Tex){.min = GL_NEAREST_MIPMAP_LINEAR, .mag = GL_LINEAR, .wrap_s = GL_REPEAT, .wrap_t = GL_REPEAT, .most = 1000, .most_lod = 1000};
  g->mask = 15; g->depth_mask = 1; g->src = g->src_a = 1; g->eq = g->eq_a = 0x8006; g->depth_func = GL_NEVER + 1; g->cull_face = GL_BACK; g->front_face = GL_CCW; g->far = 1; g->clear_depth = 1; g->unpack_alignment = g->pack_alignment = 4;
  for (u32 k = 0; k < ATTRIBS; k++) { g->attrib[k].value[3] = 1; g->attrib[k].size = 4; g->attrib[k].type = GL_FLOAT; }
  pthread_mutex_lock(&contexts_lock); while (i < 64 && contexts.at[i]) i++; if (i < 64) { contexts.at[i] = g; g->handle = HANDLE + 1 + i; } pthread_mutex_unlock(&contexts_lock);
  if (i == 64) { free(g); SET_LAST_ERROR(8); RET(0); return; }
  RET(g->handle);
}
static int busy(const Gl *g) { Object *o = g->threads ? rt_thread_object(g->thread) : 0; return o && !o->signaled; }   // (a thread that ended lets its context go)
static void table_free(Table *t) { for (u32 i = 0; i < t->cap; i++) free(t->at[i]); free(t->at); }
IMP(opengl32, wglDeleteContext) {
  Gl *g = context_of(ARG(0)), *was = gl; if (!g) { SET_LAST_ERROR(6); RET(0); return; }
  if (was != g && busy(g)) { SET_LAST_ERROR(170); RET(0); return; }   // another thread's: ERROR_BUSY
  gl = g; if (rt_gpu_ring) {
    destroy(&g->vb); destroy(&g->ib); destroy(&g->black); destroy(&g->unnamed.gpu);
    for (u32 i = 0; i < g->textures.cap; i++) if (g->textures.at[i]) destroy(&((Tex *)g->textures.at[i])->gpu);
    for (u32 i = 0; i < g->rbufs.cap; i++) if (g->rbufs.at[i]) destroy(&((Rbuf *)g->rbufs.at[i])->gpu);
    for (u32 i = 0; i < g->shaders.cap; i++) { Program *p = g->shaders.at[i]; if (p && p->kind == 2) program_free(i); }
  }
  for (u32 i = 0; i < g->buffers.cap; i++) if (g->buffers.at[i]) free(((Buf *)g->buffers.at[i])->data);
  for (u32 i = 0; i < g->shaders.cap; i++) { Shader *s = g->shaders.at[i]; if (s && s->kind == 1) { free(s->text); free(s->log); free(s->taken); } }
  table_free(&g->textures); table_free(&g->buffers); table_free(&g->rbufs); table_free(&g->fbos); table_free(&g->shaders); free(g->pipelines); free(g->samplers);
  pthread_mutex_lock(&contexts_lock); contexts.at[g->handle - HANDLE - 1] = 0; pthread_mutex_unlock(&contexts_lock);
  pthread_mutex_lock(&ring_turn); if (ring_owner == g) ring_owner = 0; pthread_mutex_unlock(&ring_turn);
  gl = was == g ? 0 : was; free(g); RET(1);
}
IMP(opengl32, wglMakeCurrent) {   // (dc, context or 0)
  Gl *g = ARG(1) ? context_of(ARG(1)) : 0; if (ARG(1) && !g) { SET_LAST_ERROR(6); RET(0); return; }
  if (g && g != gl && busy(g)) { SET_LAST_ERROR(170); RET(0); return; }
  if (g != gl) { if (gl) gl->threads = 0; if (g) { g->threads = 1; g->thread = THREAD(c)->id; } gl = g; }
  if (g) {
    static int first = 1; if (first) { first = 0; const char *e = getenv("SW_GL_STATS"); gl_stats = e ? atoi(e) : 0; }
    u64 w = gdi_dc_window(ARG(0)); if (!w) { UNSURE_ONCE("OpenGL: a context made current with a DC of no window"); }
    rt_gpu_open(); if (g->window != w) { g->window = w; g->pass_color = g->pass_depth = 0; } g->dc = ARG(0); window_buffers();
  }
  RET(1);
}
IMP(opengl32, wglGetCurrentContext) { RET(gl ? gl->handle : 0); }
IMP(opengl32, wglGetCurrentDC) { RET(gl ? gl->dc : 0); }
IMP(opengl32, wglShareLists) { com_unsure("OpenGL: wglShareLists: contexts share no objects"); SET_LAST_ERROR(50); RET(0); }
IMP(opengl32, wglGetProcAddress) {   // (an extension's or a later version's function; 0 and ERROR_PROC_NOT_FOUND for one that is not here)
  const char *n = GSTR(ARG(0)); u64 f = rt_dynamic_import("opengl32", n); if (!f) { if (gl_stats) rt_log("OpenGL: wglGetProcAddress: no %s", n); SET_LAST_ERROR(127); } RET(f);
}
// WGL_EXT_swap_control and _tear: how many of the display's refreshes a swap waits for; a negative one waits only for a frame
// that comes in time, which every wait here does (rt_desktop_present)
IMP(opengl32, wglSwapIntervalEXT) { interval = (s32)ARG(0); RET(1); }
IMP(opengl32, wglGetSwapIntervalEXT) { RET((u64)(s64)interval); }
IMP(opengl32, wglGetExtensionsStringARB) { RET((uptr)"WGL_ARB_extensions_string WGL_EXT_extensions_string WGL_EXT_swap_control WGL_EXT_swap_control_tear"); }
IMP(opengl32, wglGetExtensionsStringEXT) { RET((uptr)"WGL_ARB_extensions_string WGL_EXT_extensions_string WGL_EXT_swap_control WGL_EXT_swap_control_tear"); }
static void show(u32 color) { rt_desktop_present(color, __atomic_add_fetch(&presents, 1, __ATOMIC_RELAXED), (u32)(interval < 0 ? -interval : interval)); }
// gdi32's SwapBuffers: the window's picture is shown, whichever thread asks (it goes by the DC). 0: no context ever drew into this window
int gl_swap_buffers(u64 dc) {
  if (!gl || !gl->window || gdi_dc_window(dc) != gl->window) {
    u64 window = gdi_dc_window(dc); if (!window) return 0;
    turn_taken(0); pthread_mutex_lock(&surfaces_lock); Surface *s = surfaces; while (s && s->window != window) s = s->next;
    u32 color = s ? s->color : 0;
    if (color) { u32 w[10] = {color, 0, s->depth}; rec(GPU_R_PASS, w, 10); }
    pthread_mutex_unlock(&surfaces_lock); turn_over();   // (before the present, which waits for the display: other threads draw on)
    if (color) show(color); return color != 0;
  }
  window_buffers(); Target t = {gl->color, gl->depth, DXGI_BGRA8, gl->width, gl->height, 0, 0, 15};
  turn(); pass_on(&t, 0); turn_over();   // (a texture that was never drawn into is given its first pixels)
  gl->frames++; show(gl->color);
  if (gl_stats && gl->frames % 100 == 0) rt_log("OpenGL frame %llu: %llu draws (%llu left out), %llu vertices, %u pipelines, %llu texture bytes", gl->frames, gl->draws, gl->skipped, gl->vertices, gl->pipeline_count, gl->texture_bytes);
  return 1;
}
IMP(opengl32, wglSwapBuffers) { RET(gl_swap_buffers(ARG(0))); }
