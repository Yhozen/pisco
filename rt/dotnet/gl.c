// SPDX-License-Identifier: GPL-2.0-or-later
// OpenGL (opengl32.dll) for .NET apps, on the GPU ring's explicit records (rt/d3d12_cmd.h), as rt/windows-x86/opengl32.c
// is for lifted ones: what a 2D game of OpenGL 2.0's compatibility profile draws with. Client arrays (positions of 2,
// colours, texture coordinates, normals, secondary colours, all floats), the matrix stacks, textures, framebuffer
// objects with colour textures, GLSL 1.10 programs (glsl.c); without a program, a texture times the colour, by a
// program of ours. No depth, no lighting, no immediate mode: what is asked for and not here says so once.
//
// Where OpenGL and WebGPU differ:
//  Rows      OpenGL counts a window's and a texture's rows from the bottom. The window is drawn upright (its viewport
//            turned over here). A texture that is drawn into keeps OpenGL's order, row 0 the lowest: y is negated in the
//            vertex stage (misc.x), and with it the winding (cull).
//  Quads     two triangles each, by an index buffer. Lines wider than a pixel, and stippled ones, are quads made here.
//  RGB       a texture without alpha is RGBA8 whose alpha is 1: uploaded so, cleared so, never written.
#include <math.h>
#include <stddef.h>
#include "dotnet.h"
#include "../gpu_ring.h"
#include "../input.h"

enum { RGBA8 = 28, RG32F = 16, RGB32F = 6, RGBA32F = 2, R32UI = 42 };
enum { GL_LINES = 1, GL_TRIANGLES = 4, GL_QUADS = 7, GL_CULL_FACE = 0x0B44, GL_BLEND = 0x0BE2, GL_LINE_STIPPLE = 0x0B24, GL_TEXTURE_2D = 0x0DE1, GL_FLOAT = 0x1406,
  GL_VERTEX_ARRAY = 0x8074, GL_NORMAL_ARRAY, GL_COLOR_ARRAY, GL_TEXTURE_COORD_ARRAY = 0x8078, GL_SECONDARY_COLOR_ARRAY = 0x845E, GL_COLOR_ATTACHMENT0 = 0x8CE0,
  GL_INVALID_ENUM = 0x0500, GL_INVALID_VALUE, GL_INVALID_OPERATION };
#define ONCE(...) do { static int told_; if (!told_++) rt_log("OpenGL: " __VA_ARGS__); } while (0)

// ---- the GPU side ----
static u32 next_id = 0x40000000u;
static void rec(u32 op, const u32 *w, u32 n) { u8 *p = rt_gpu_rec_begin(op, 4 * n); memcpy(p, w, 4 * n); rt_gpu_rec_end_quiet(); }
static u32 bits(float f) { u32 v; memcpy(&v, &f, 4); return v; }
static u32 resource(u32 dim, u32 format, u32 width, u32 height, u32 flags) { u32 w[14] = {next_id++, dim, format, width, 0, height, 1, 1, 1, flags, 1, 0, 0, 0}; rec(GPU_R_RESOURCE, w, 14); return w[0]; }
static void destroy(u32 id) { if (id) rec(GPU_R_DESTROY, &id, 1); }
static void write_buffer(u32 id, u32 at, const void *src, u32 bytes, u32 mode) {
  for (u32 k = 0, n; k < bytes; k += n) { n = bytes - k < 4u << 20 ? bytes - k : 4u << 20; u8 *p = rt_gpu_rec_begin(GPU_R_WRITE_BUFFER, 16 + n); u32 *w = (u32 *)p; w[0] = id; w[1] = at + k; w[2] = n; w[3] = k ? GPU_WRITE_APPEND : mode; memcpy(p + 16, (const u8 *)src + k, n); rt_gpu_rec_end_quiet(); }
}
static void write_texture(u32 id, u32 width, u32 height, const u8 *rgba) {
  u32 pitch = 4 * width, rows = (4u << 20) / pitch;
  for (u32 y = 0; y < height; y += rows) { u32 n = height - y < rows ? height - y : rows; u8 *p = rt_gpu_rec_begin(GPU_R_WRITE_TEXTURE, 36 + n * pitch); u32 *w = (u32 *)p; w[0] = id; w[1] = w[2] = 0; w[3] = y; w[4] = 0; w[5] = width; w[6] = n; w[7] = 1; w[8] = pitch; memcpy(p + 36, rgba + (size_t)y * pitch, (size_t)n * pitch); rt_gpu_rec_end_quiet(); }
}

// ---- objects, by name ----
typedef struct { int used; u32 gpu, w, h; u8 rgb, fresh; u32 min, mag, wrap_s, wrap_t; } Tex;   // fresh: nothing was written into it yet
typedef struct { int used; u32 color[4]; u32 buffer; } Fbo;
typedef struct { int used, vertex, compiled, deleted; char *source; char log[256]; } Shader;
typedef struct { int used; u32 vs, fs; GlslProgram p; u32 vs_gpu, fs_gpu; u8 data[1024]; int units[4]; char log[300]; } Program;
#define TABLE(T, name) static T *name; static u32 name##_n; static T *name##_at(u32 i) { return i && i < name##_n && name[i].used ? &name[i] : 0; } \
  static u32 name##_new(void) { u32 i = 1; while (i < name##_n && name[i].used) i++; if (i >= name##_n) { u32 n = name##_n ? 2 * name##_n : 64; name = realloc(name, n * sizeof *name); memset(name + name##_n, 0, (n - name##_n) * sizeof *name); name##_n = n; } memset(&name[i], 0, sizeof *name); name[i].used = 1; return i; }
TABLE(Tex, texs) TABLE(Fbo, fbos) TABLE(Shader, shaders) TABLE(Program, programs)

typedef struct { int on; int size, stride; const u8 *p; } Array;
typedef struct { float m[32][16]; int depth; } Stack;
static struct {
  u32 w, h, window; int window_fresh;
  u32 bound, fbo, program, error;
  int blend, cull, tex2d, stipple; u32 src, dst, cull_face; float clear[4], line_width; int dash;
  s32 vp[4], vp_saved[16][4]; int vp_depth;
  u32 mode; Stack mv, proj, tex;
  Array pos, color, uv, normal, color2;
  u32 pass, view_target; s32 view[4];   // the target the open pass draws into (0: none open), the viewport the ring has
  u32 frames; u64 draws;
} gl = {.src = 2, .dst = 1, .cull_face = 0x405, .line_width = 1, .dash = 1, .mode = 0x1700};
static void fail(u32 e) { if (!gl.error) gl.error = e; }

// ---- matrices (column-major) ----
static const float identity[16] = {[0] = 1, [5] = 1, [10] = 1, [15] = 1};
static Stack *stack(void) { return gl.mode == 0x1701 ? &gl.proj : gl.mode == 0x1702 ? &gl.tex : &gl.mv; }
static float *top(Stack *s) { if (s->m[s->depth][15] == 0 && s->m[s->depth][0] == 0 && s->m[s->depth][5] == 0) memcpy(s->m[s->depth], identity, 64); return s->m[s->depth]; }
static void mul(float *r, const float *a, const float *b) { float t[16]; for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) t[i * 4 + j] = a[j] * b[i * 4] + a[4 + j] * b[i * 4 + 1] + a[8 + j] * b[i * 4 + 2] + a[12 + j] * b[i * 4 + 3]; memcpy(r, t, 64); }
NATIVE(opengl32, void, glMatrixMode, (u32 mode)) { gl.mode = mode; }
NATIVE(opengl32, void, glLoadIdentity, (void)) { memcpy(top(stack()), identity, 64); }
NATIVE(opengl32, void, glLoadMatrixf, (const float *m)) { memcpy(top(stack()), m, 64); }
NATIVE(opengl32, void, glLoadMatrixd, (const double *m)) { float *t = top(stack()); for (int i = 0; i < 16; i++) t[i] = (float)m[i]; }
NATIVE(opengl32, void, glMultMatrixf, (const float *m)) { float *t = top(stack()); mul(t, t, m); }
NATIVE(opengl32, void, glOrtho, (double l, double r, double b, double t, double n, double f)) {
  if (l == r || b == t || n == f) { fail(GL_INVALID_VALUE); return; }
  float m[16] = {(float)(2 / (r - l)), 0, 0, 0, 0, (float)(2 / (t - b)), 0, 0, 0, 0, (float)(-2 / (f - n)), 0, (float)(-(r + l) / (r - l)), (float)(-(t + b) / (t - b)), (float)(-(f + n) / (f - n)), 1}; float *o = top(stack()); mul(o, o, m);
}
NATIVE(opengl32, void, glPushMatrix, (void)) { Stack *s = stack(); top(s); if (s->depth == 31) { fail(0x0503); return; } memcpy(s->m[s->depth + 1], s->m[s->depth], 64); s->depth++; }
NATIVE(opengl32, void, glPopMatrix, (void)) { Stack *s = stack(); if (!s->depth) { fail(0x0504); return; } s->depth--; }

// ---- state ----
static void enable(u32 cap, int on) {
  switch (cap) { case GL_BLEND: gl.blend = on; break; case GL_CULL_FACE: gl.cull = on; break; case GL_TEXTURE_2D: gl.tex2d = on; break; case GL_LINE_STIPPLE: gl.stipple = on; break; default: if (on) ONCE("glEnable(0x%x) is not done", cap); }
}
NATIVE(opengl32, void, glEnable, (u32 cap)) { enable(cap, 1); }
NATIVE(opengl32, void, glDisable, (u32 cap)) { enable(cap, 0); }
static u32 factor(u32 f) { static const u8 of[] = {3, 4, 5, 6, 7, 8, 9, 10, 11}; return f == 0 ? 1 : f == 1 ? 2 : f >= 0x300 && f <= 0x308 ? of[f - 0x300] : 0; }   // D3D12_BLEND's numbers
static u32 of_alpha(u32 f) { return f == 3 ? 5 : f == 4 ? 6 : f == 9 ? 7 : f == 10 ? 8 : f == 11 ? 2 : f; }
NATIVE(opengl32, void, glBlendFunc, (u32 src, u32 dst)) { u32 s = factor(src), d = factor(dst); if (!s || !d) { fail(GL_INVALID_ENUM); return; } gl.src = s; gl.dst = d; }
NATIVE(opengl32, void, glCullFace, (u32 face)) { gl.cull_face = face; }
NATIVE(opengl32, void, glLineWidth, (float w)) { gl.line_width = w > 0 ? w : 1; }
NATIVE(opengl32, void, glLineStipple, (int factor, u32 pattern)) { gl.dash = factor < 1 ? 1 : factor; if ((pattern & 0xFFFF) != 0x5555) ONCE("a line pattern other than 0x5555"); }
NATIVE(opengl32, void, glViewport, (int x, int y, int w, int h)) { gl.vp[0] = x; gl.vp[1] = y; gl.vp[2] = w; gl.vp[3] = h; }
NATIVE(opengl32, void, glPushAttrib, (u32 mask)) { if (mask != 0x800) ONCE("glPushAttrib of more than the viewport (0x%x)", mask); if (gl.vp_depth < 16) memcpy(gl.vp_saved[gl.vp_depth++], gl.vp, 16); else fail(0x0503); }
NATIVE(opengl32, void, glPopAttrib, (void)) { if (gl.vp_depth) memcpy(gl.vp, gl.vp_saved[--gl.vp_depth], 16); else fail(0x0504); }
NATIVE(opengl32, void, glClearColor, (float r, float g, float b, float a)) { gl.clear[0] = r; gl.clear[1] = g; gl.clear[2] = b; gl.clear[3] = a; }
NATIVE(opengl32, u32, glGetError, (void)) { u32 e = gl.error; gl.error = 0; return e; }
NATIVE(opengl32, void *, glGetString, (u32 name)) { return name == 0x1F00 ? "PISCO" : name == 0x1F01 ? "WebGPU" : name == 0x1F02 ? "2.1 PISCO" : name == 0x8B8C ? "1.20" : name == 0x1F03 ? "GL_ARB_framebuffer_object GL_EXT_framebuffer_object GL_EXT_secondary_color" : 0; }

// ---- textures ----
NATIVE(opengl32, void, glGenTextures, (int n, u32 *out)) { for (int i = 0; i < n; i++) { out[i] = texs_new(); Tex *t = &texs[out[i]]; t->min = 0x2702; t->mag = 0x2601; t->wrap_s = t->wrap_t = 0x2901; } }
NATIVE(opengl32, void, glDeleteTextures, (int n, const u32 *names)) { for (int i = 0; i < n; i++) { Tex *t = texs_at(names[i]); if (!t) continue; if (gl.pass == t->gpu) gl.pass = 0; destroy(t->gpu); t->used = 0; if (gl.bound == names[i]) gl.bound = 0; } }
NATIVE(opengl32, void, glBindTexture, (u32 target, u32 name)) { if (target != GL_TEXTURE_2D) { fail(GL_INVALID_ENUM); return; } gl.bound = name; }
NATIVE(opengl32, void, glTexParameteri, (u32 target, u32 name, int v)) { (void)target; Tex *t = texs_at(gl.bound); if (!t) return; switch (name) { case 0x2800: t->mag = (u32)v; break; case 0x2801: t->min = (u32)v; break; case 0x2802: t->wrap_s = (u32)v; break; case 0x2803: t->wrap_t = (u32)v; break; default: ONCE("glTexParameteri 0x%x", name); } }
static void make_texture(Tex *t, u32 w, u32 h, int rgb) { if (t->gpu && gl.pass == t->gpu) gl.pass = 0; destroy(t->gpu); t->w = w; t->h = h; t->rgb = (u8)rgb; t->fresh = 1; t->gpu = resource(2, RGBA8, w, h, 1); }   // (1: any may become a framebuffer's, with what is in it)
NATIVE(opengl32, void, glTexImage2D, (u32 target, int level, int internal, int w, int h, int border, u32 format, u32 type, const u8 *p)) {
  (void)target; (void)border; Tex *t = texs_at(gl.bound); if (!t) { fail(GL_INVALID_OPERATION); return; }
  if (level) { ONCE("a texture's level %d", level); return; }
  int rgb = internal == 0x1907 || internal == 3 || internal == 0x8051, from = format == 0x1908 || format == 0x80E1 ? 4 : format == 0x1907 || format == 0x80E0 ? 3 : 0;
  if (type != 0x1401 || !from || w < 1 || h < 1 || w > 8192 || h > 8192) { rt_log("OpenGL: glTexImage2D %dx%d of 0x%x, format 0x%x, type 0x%x: not done", w, h, (u32)internal, format, type); fail(GL_INVALID_ENUM); return; }
  make_texture(t, (u32)w, (u32)h, rgb); dn_pump();
  if (!p) return;
  int swap = format == 0x80E1 || format == 0x80E0; size_t pitch = ((size_t)w * (size_t)from + 3) & ~(size_t)3;   // (rows start at multiples of 4: GL_UNPACK_ALIGNMENT's default)
  u8 *out = malloc((size_t)w * (size_t)h * 4), *o = out;
  for (int y = 0; y < h; y++) { const u8 *s = p + (size_t)y * pitch; for (int x = 0; x < w; x++, s += from, o += 4) { o[0] = s[swap ? 2 : 0]; o[1] = s[1]; o[2] = s[swap ? 0 : 2]; o[3] = rgb || from == 3 ? 255 : s[3]; } }
  write_texture(t->gpu, (u32)w, (u32)h, out); free(out); t->fresh = 0;
}
NATIVE(opengl32, void, glCopyTexImage2D, (u32 target, int level, u32 internal, int x, int y, int w, int h, int border)) { (void)target; (void)level; (void)internal; (void)x; (void)y; (void)w; (void)h; (void)border; ONCE("glCopyTexImage2D"); }

// ---- framebuffer objects ----
NATIVE(opengl32, void, glGenFramebuffers, (int n, u32 *out)) { for (int i = 0; i < n; i++) { out[i] = fbos_new(); fbos[out[i]].buffer = GL_COLOR_ATTACHMENT0; } }
NATIVE(opengl32, void, glDeleteFramebuffers, (int n, const u32 *names)) { for (int i = 0; i < n; i++) { Fbo *f = fbos_at(names[i]); if (f) f->used = 0; if (gl.fbo == names[i]) gl.fbo = 0; } }
NATIVE(opengl32, void, glBindFramebuffer, (u32 target, u32 name)) { (void)target; gl.fbo = name; }
NATIVE(opengl32, void, glFramebufferTexture2D, (u32 target, u32 attachment, u32 textarget, u32 texture, int level)) {
  (void)target; (void)textarget; (void)level; Fbo *f = fbos_at(gl.fbo); u32 i = attachment - GL_COLOR_ATTACHMENT0;
  if (!f || i > 3) { fail(GL_INVALID_ENUM); return; }
  f->color[i] = texture;
}
NATIVE(opengl32, u32, glCheckFramebufferStatus, (u32 target)) { (void)target; Fbo *f = fbos_at(gl.fbo); return !gl.fbo || (f && (texs_at(f->color[0]) || texs_at(f->color[1]))) ? 0x8CD5 : 0x8CD6; }
NATIVE(opengl32, void, glDrawBuffer, (u32 buffer)) { Fbo *f = fbos_at(gl.fbo); if (f) f->buffer = buffer; }

// ---- the target and its passes ----
typedef struct { u32 gpu, w, h; int texture, rgb, fresh; u8 *is_fresh; } Target;
static u8 window_is_fresh;
static int target(Target *t) {
  if (!gl.fbo) { if (!gl.window) return 0; *t = (Target){gl.window, gl.w, gl.h, 0, 1, window_is_fresh, &window_is_fresh}; return 1; }
  Fbo *f = fbos_at(gl.fbo); Tex *x = f && f->buffer - GL_COLOR_ATTACHMENT0 < 4 ? texs_at(f->color[f->buffer - GL_COLOR_ATTACHMENT0]) : 0;
  if (!x || !x->gpu) return 0;
  *t = (Target){x->gpu, x->w, x->h, 1, x->rgb, x->fresh, &x->fresh}; return 1;
}
static void begin_pass(const Target *t, int clear) {
  float c[4] = {0, 0, 0, t->rgb ? 1.0f : 0}; if (clear) { memcpy(c, gl.clear, sizeof c); if (t->rgb) c[3] = 1; }
  u32 w[10] = {t->gpu, 0, 0, clear || t->fresh ? GPU_PASS_CLEAR_COLOR : 0, bits(c[0]), bits(c[1]), bits(c[2]), bits(c[3]), bits(1), 0};
  rec(GPU_R_PASS, w, 10); gl.pass = t->gpu; *t->is_fresh = 0;
}
static void set_view(const Target *t) {
  s32 x = gl.vp[0], y = t->texture ? gl.vp[1] : (s32)t->h - gl.vp[1] - gl.vp[3], w = gl.vp[2], h = gl.vp[3], W = (s32)t->w, H = (s32)t->h;
  if (x < 0 || y < 0 || x + w > W || y + h > H || w < 1 || h < 1) { ONCE("a viewport past its target: %d,%d %dx%d of %dx%d", gl.vp[0], gl.vp[1], w, h, W, H); x = x < 0 ? 0 : x > W - 1 ? W - 1 : x; y = y < 0 ? 0 : y > H - 1 ? H - 1 : y; if (w > W - x) w = W - x; if (h > H - y) h = H - y; if (w < 1) w = 1; if (h < 1) h = 1; }
  s32 v[4] = {x, y, w, h}; if (gl.view_target == t->gpu && !memcmp(v, gl.view, 16)) return;
  gl.view_target = t->gpu; memcpy(gl.view, v, 16);
  u32 r[10] = {bits((float)x), bits((float)y), bits((float)w), bits((float)h), 0, bits(1), 0, 0, (u32)W, (u32)H}; rec(GPU_R_VIEWPORT, r, 10);
}
NATIVE(opengl32, void, glClear, (u32 mask)) { Target t; if ((mask & 0x4000) && target(&t)) begin_pass(&t, 1); }

// ---- programs ----
NATIVE(opengl32, u32, glCreateShader, (u32 type)) { u32 i = shaders_new(); shaders[i].vertex = type == 0x8B31; return i; }
NATIVE(opengl32, void, glShaderSource, (u32 name, int n, const char *const *text, const int *length)) {
  Shader *s = shaders_at(name); if (!s) { fail(GL_INVALID_VALUE); return; } size_t k = 0; free(s->source); s->source = calloc(1, 1);
  for (int i = 0; i < n; i++) { size_t l = length && length[i] >= 0 ? (size_t)length[i] : strlen(text[i]); s->source = realloc(s->source, k + l + 1); memcpy(s->source + k, text[i], l); k += l; s->source[k] = 0; }
}
NATIVE(opengl32, void, glCompileShader, (u32 name)) { Shader *s = shaders_at(name); if (!s) { fail(GL_INVALID_VALUE); return; } s->compiled = glsl_check(s->source ? s->source : "", s->log, sizeof s->log); if (!s->compiled) rt_log("OpenGL: a shader: %s", s->log); }
NATIVE(opengl32, void, glGetShaderiv, (u32 name, u32 what, int *out)) { Shader *s = shaders_at(name); *out = !s ? 0 : what == 0x8B81 ? s->compiled : what == 0x8B84 ? (s->log[0] ? (int)strlen(s->log) + 1 : 0) : 0; }
NATIVE(opengl32, void, glGetShaderInfoLog, (u32 name, int cap, int *length, char *out)) { Shader *s = shaders_at(name); int n = snprintf(out, (size_t)cap, "%s", s ? s->log : ""); if (length) *length = n; }
NATIVE(opengl32, void, glDeleteShader, (u32 name)) {
  // (one a program holds goes with the program: it may be linked yet)
  Shader *s = shaders_at(name); if (!s) return;
  s->deleted = 1; for (u32 i = 1; i < programs_n; i++) if (programs[i].used && (programs[i].vs == name || programs[i].fs == name)) return;
  free(s->source); s->used = 0;
}
NATIVE(opengl32, u32, glCreateProgram, (void)) { return programs_new(); }
NATIVE(opengl32, void, glAttachShader, (u32 program, u32 shader)) { Program *p = programs_at(program); Shader *s = shaders_at(shader); if (!p || !s) { fail(GL_INVALID_VALUE); return; } if (s->vertex) p->vs = shader; else p->fs = shader; }
NATIVE(opengl32, void, glDetachShader, (u32 program, u32 shader)) { (void)program; (void)shader; }
static u32 shader_record(const char *text) { u32 n = (u32)strlen(text); u8 *p = rt_gpu_rec_begin(GPU_R_SHADER, 8 + n); u32 *w = (u32 *)p, id = next_id++; w[0] = id; w[1] = n; memcpy(p + 8, text, n); rt_gpu_rec_end_quiet(); return id; }
static void link(Program *p, const char *vs, const char *fs) {
  if (!glsl_link(vs, fs, &p->p)) { snprintf(p->log, sizeof p->log, "%s", p->p.error); rt_log("OpenGL: a program: %s", p->log); return; }
  if (p->p.bytes > (int)sizeof p->data) { rt_log("OpenGL: a program with %d bytes of uniforms", p->p.bytes); return; }
  if (rt_trace > 1) rt_log("OpenGL: a program\n%s\n%s", p->p.vs, p->p.fs);
  p->vs_gpu = shader_record(p->p.vs); p->fs_gpu = shader_record(p->p.fs); free(p->p.vs); free(p->p.fs); p->p.vs = p->p.fs = 0;
}
NATIVE(opengl32, void, glLinkProgram, (u32 name)) { Program *p = programs_at(name); if (!p) { fail(GL_INVALID_VALUE); return; } Shader *v = shaders_at(p->vs), *f = shaders_at(p->fs); if (v && f && v->source && f->source) link(p, v->source, f->source); }
NATIVE(opengl32, void, glGetProgramiv, (u32 name, u32 what, int *out)) { Program *p = programs_at(name); *out = !p ? 0 : what == 0x8B82 ? p->vs_gpu != 0 : what == 0x8B84 && p->log[0] ? (int)strlen(p->log) + 1 : 0; }
NATIVE(opengl32, void, glGetProgramInfoLog, (u32 name, int cap, int *length, char *out)) { Program *p = programs_at(name); int n = snprintf(out, (size_t)cap, "%s", p ? p->log : ""); if (length) *length = n; }
NATIVE(opengl32, void, glDeleteProgram, (u32 name)) {
  Program *p = programs_at(name); if (gl.program == name) gl.program = 0; if (!p) return;
  p->used = 0; u32 held[2] = {p->vs, p->fs}; for (int i = 0; i < 2; i++) { Shader *s = shaders_at(held[i]); if (s && s->deleted) glDeleteShader(held[i]); }
}
NATIVE(opengl32, void, glUseProgram, (u32 name)) { gl.program = name; }
NATIVE(opengl32, int, glGetUniformLocation, (u32 name, const char *what)) { Program *p = programs_at(name); if (p) for (int i = 0; i < p->p.count; i++) if (!strcmp(p->p.u[i].name, what)) return i; return -1; }
static void uniform(int at, const void *v, int comps, int integer) {
  Program *p = programs_at(gl.program); if (at < 0) return; if (!p || at >= p->p.count) { fail(GL_INVALID_OPERATION); return; }
  GlslUniform *u = &p->p.u[at];
  if (u->sampler >= 0) { if (integer) p->units[u->sampler] = *(const int *)v; if (integer && *(const int *)v) ONCE("a sampler of unit %d", *(const int *)v); return; }
  if (u->comps != comps || u->integer != integer) { fail(GL_INVALID_OPERATION); return; }
  memcpy(p->data + u->offset, v, 4 * (size_t)comps);
}
NATIVE(opengl32, void, glUniform1i, (int at, int v)) { uniform(at, &v, 1, 1); }
NATIVE(opengl32, void, glUniform1f, (int at, float v)) { uniform(at, &v, 1, 0); }
NATIVE(opengl32, void, glUniform2f, (int at, float x, float y)) { float v[2] = {x, y}; uniform(at, v, 2, 0); }
NATIVE(opengl32, void, glUniform2fv, (int at, int n, const float *v)) { (void)n; uniform(at, v, 2, 0); }
NATIVE(opengl32, void, glUniform3fv, (int at, int n, const float *v)) { if (n != 1) ONCE("an array of uniforms"); uniform(at, v, 3, 0); }
static Program *fixed(int textured) {   // no program: the fixed-function stages, a texture times the colour or the colour
  static Program p[2];
  if (!p[textured].used) {
    p[textured].used = 1;
    link(&p[textured], "varying vec4 color; varying vec2 at; void main() { color = gl_Color; at = gl_MultiTexCoord0.xy; gl_Position = ftransform(); }",
         textured ? "varying vec4 color; varying vec2 at; uniform sampler2D tex; void main() { gl_FragColor = texture2D(tex, at) * color; }" : "varying vec4 color; varying vec2 at; void main() { gl_FragColor = color; }");
    if (!p[textured].vs_gpu) rt_fatal("OpenGL: the fixed-function stages: %s", p[textured].log);
  }
  return &p[textured];
}

// ---- samplers and pipelines ----
static u32 sampler(const Tex *t) {
  static struct { u32 key, id; } all[64]; static int n;
  u32 u = t->wrap_s == 0x2901 ? 1 : t->wrap_s == 0x8370 ? 2 : 3, v = t->wrap_t == 0x2901 ? 1 : t->wrap_t == 0x8370 ? 2 : 3, mag = t->mag == 0x2601, min = t->min == 0x2601 || t->min == 0x2701 || t->min == 0x2703, key = u | v << 4 | mag << 8 | min << 9;
  for (int i = 0; i < n; i++) if (all[i].key == key) return all[i].id;
  u32 w[9] = {next_id++, u, v, 3, mag, min, 0, 1, 0}; rec(GPU_R_SAMPLER, w, 9); if (n < 64) { all[n].key = key; all[n++].id = w[0]; } return w[0];
}
typedef struct { float pos[2], color[4], uv[2], normal[3], color2[3]; } Vertex;
typedef struct { u32 vs, fs; u8 topology, cull, front, mask, blend, src, dst, samplers; u32 block; } Key;
_Static_assert(sizeof(Key) == 20, "no hidden padding");
static u32 pipeline(const Key *k) {
  static struct { Key k; u32 id; } *all; static u32 n;
  for (u32 i = 0; i < n; i++) if (!memcmp(&all[i].k, k, sizeof *k)) return all[i].id;
  u32 w[GPU_PIPELINE_WORDS + 3 + 24 + 2 + 20], at = GPU_PIPELINE_WORDS, id = next_id++;
  u32 head[GPU_PIPELINE_WORDS] = {id, k->vs, k->fs, k->topology, k->cull, k->front, RGBA8, k->mask, k->blend, k->src, k->dst, 1, of_alpha(k->src), of_alpha(k->dst), 1, 0, 8, 0, 0, 0, 1 + 2 * (u32)k->samplers, 1, 5, 0};
  memcpy(w, head, sizeof head);
  w[at++] = 0; w[at++] = GPU_BIND_UNIFORM; w[at++] = k->block;
  for (u32 i = 0; i < k->samplers; i++) { w[at++] = 1 + 2 * i; w[at++] = GPU_BIND_TEXTURE_2D; w[at++] = 0; w[at++] = 2 + 2 * i; w[at++] = GPU_BIND_SAMPLER; w[at++] = 0; }
  w[at++] = sizeof(Vertex); w[at++] = 0;
  const u32 attrs[5][4] = {{0, 0, offsetof(Vertex, pos), RG32F}, {1, 0, offsetof(Vertex, color), RGBA32F}, {2, 0, offsetof(Vertex, uv), RG32F}, {3, 0, offsetof(Vertex, normal), RGB32F}, {4, 0, offsetof(Vertex, color2), RGB32F}};
  memcpy(w + at, attrs, sizeof attrs); at += 20; rec(GPU_R_PIPELINE, w, at);
  all = realloc(all, (n + 1) * sizeof *all); all[n].k = *k; all[n++].id = id; return id;
}

// ---- drawing ----
static void array(Array *a, int size, u32 type, int stride, const void *p, int least, int most) { if (type != GL_FLOAT || size < least || size > most) { ONCE("an array of %d of 0x%x", size, type); a->p = 0; return; } a->size = size; a->stride = stride ? stride : 4 * size; a->p = p; }
NATIVE(opengl32, void, glVertexPointer, (int size, u32 type, int stride, const void *p)) { array(&gl.pos, size, type, stride, p, 2, 4); }
NATIVE(opengl32, void, glTexCoordPointer, (int size, u32 type, int stride, const void *p)) { array(&gl.uv, size, type, stride, p, 2, 4); }
NATIVE(opengl32, void, glNormalPointer, (u32 type, int stride, const void *p)) { array(&gl.normal, 3, type, stride, p, 3, 3); }
NATIVE(opengl32, void, glColorPointer, (int size, u32 type, int stride, const void *p)) { array(&gl.color, size, type, stride, p, 3, 4); }
NATIVE(opengl32, void, glSecondaryColorPointer, (int size, u32 type, int stride, const void *p)) { array(&gl.color2, size, type, stride, p, 3, 3); }
static void client(u32 which, int on) { switch (which) { case GL_VERTEX_ARRAY: gl.pos.on = on; break; case GL_NORMAL_ARRAY: gl.normal.on = on; break; case GL_COLOR_ARRAY: gl.color.on = on; break; case GL_TEXTURE_COORD_ARRAY: gl.uv.on = on; break; case GL_SECONDARY_COLOR_ARRAY: gl.color2.on = on; break; default: ONCE("client state 0x%x", which); } }
NATIVE(opengl32, void, glEnableClientState, (u32 which)) { client(which, 1); }
NATIVE(opengl32, void, glDisableClientState, (u32 which)) { client(which, 0); }
enum { VB_BYTES = 8 << 20 };
static u32 vb, vb_at;
static u32 stream(const Vertex *v, u32 n) {
  u32 bytes = n * (u32)sizeof *v, mode = GPU_WRITE_APPEND; if (bytes > VB_BYTES) return ~0u;
  if (!vb) { vb = resource(0, 0, VB_BYTES, 1, 0); vb_at = VB_BYTES; }
  if (vb_at + bytes > VB_BYTES) { vb_at = 0; mode = GPU_WRITE_DISCARD; }
  write_buffer(vb, vb_at, v, bytes, mode); u32 at = vb_at; vb_at += bytes; return at;
}
static u32 quads_ib, quads_n;
static u32 quad_indices(u32 quads) {
  if (quads > quads_n) { u32 n = quads < 4096 ? 4096 : 2 * quads, *i = malloc(24 * (size_t)n); for (u32 q = 0; q < n; q++) { u32 b = 4 * q; u32 t[6] = {b, b + 1, b + 2, b, b + 2, b + 3}; memcpy(i + 6 * q, t, 24); } destroy(quads_ib); quads_ib = resource(0, 0, 24 * n, 1, 0); write_buffer(quads_ib, 0, i, 24 * n, GPU_WRITE_DISCARD); free(i); quads_n = n; }
  return quads_ib;
}
// vertices already packed: `clip`: their positions are clip space's already (the lines made here)
static void emit(const Vertex *v, u32 n, u32 mode, int clip) {
  Target t; if (!n || !target(&t)) return;
  Tex *x = texs_at(gl.bound); int textured = gl.tex2d && x && x->gpu;
  Program *p = gl.program ? programs_at(gl.program) : 0; if (!p || !p->vs_gpu) p = fixed(textured);
  if (p->p.samplers && (!x || !x->gpu)) { static u32 black; if (!black) { black = texs_new(); Tex *b = &texs[black]; make_texture(b, 1, 1, 0); b->wrap_s = b->wrap_t = 0x812F; u8 px[4] = {0, 0, 0, 255}; write_texture(b->gpu, 1, 1, px); } x = &texs[black]; }
  if (gl.pass != t.gpu) begin_pass(&t, 0);
  set_view(&t);
  u32 at = stream(v, n); if (at == ~0u) { ONCE("a draw of %u vertices", n); return; }
  Key k = {.vs = p->vs_gpu, .fs = p->fs_gpu, .topology = mode == GL_LINES ? 2 : 4, .mask = t.rgb ? 7 : 15, .samplers = (u8)p->p.samplers, .block = 272 + (u32)p->p.bytes};
  if (gl.cull && mode != GL_LINES && !clip) { k.cull = gl.cull_face == 0x404 ? 1 : 2; k.front = t.texture ? 1 : 0; }
  if (gl.blend && !(gl.src == 2 && gl.dst == 1)) { k.blend = 1; k.src = (u8)gl.src; k.dst = (u8)gl.dst; }
  u32 pipe = pipeline(&k), quads = mode == GL_QUADS, ib = quads ? quad_indices(n / 4) : 0, samp = p->p.samplers ? sampler(x) : 0, words = GPU_DRAW_WORDS + 2 + 1 + 2 * (u32)p->p.samplers;
  u8 *r = rt_gpu_rec_begin(GPU_R_DRAW, 4 * words + k.block); u32 *w = (u32 *)r;
  w[0] = pipe; w[1] = quads ? GPU_DRAW_INDEXED | GPU_DRAW_INDEX32 : 0; w[2] = quads ? n / 4 * 6 : n; w[3] = 1; w[4] = 0; w[5] = 0; w[6] = 0; w[7] = ib; w[8] = 0; w[9] = 1; w[10] = 1 + 2 * (u32)p->p.samplers; w[11] = k.block;
  w[12] = vb; w[13] = at; w[14] = 0; for (int i = 0; i < p->p.samplers; i++) { w[15 + 2 * i] = x->gpu; w[16 + 2 * i] = samp; }
  float *u = (float *)(r + 4 * words);
  if (clip) for (int i = 0; i < 3; i++) memcpy(u + 16 * i, identity, 64); else { mul(u, top(&gl.proj), top(&gl.mv)); memcpy(u + 16, top(&gl.mv), 64); memcpy(u + 32, top(&gl.proj), 64); }
  u[48] = t.texture ? -1 : 1; u[49] = (float)t.h; u[50] = u[51] = 0;
  for (int i = 0; i < 4; i++) { u[52 + 4 * i] = x ? (float)x->w : 1; u[53 + 4 * i] = x ? (float)x->h : 1; u[54 + 4 * i] = x && x->wrap_s == 0x812D; u[55 + 4 * i] = 0; }
  memcpy(u + 68, p->data, (size_t)p->p.bytes); rt_gpu_rec_end_quiet(); gl.draws++;
}
// lines as OpenGL draws them wider than a pixel, or stippled 0x5555 (`dash` pixels on, as many off): quads in clip space
static void wide_lines(const Vertex *v, u32 n) {
  float m[16]; mul(m, top(&gl.proj), top(&gl.mv)); float W = gl.vp[2] > 0 ? (float)gl.vp[2] : 1, H = gl.vp[3] > 0 ? (float)gl.vp[3] : 1; u32 cap = 256, k = 0; Vertex *o = malloc(cap * sizeof *o);
  for (u32 i = 0; i + 1 < n; i += 2) {
    float a[2][2]; for (int e = 0; e < 2; e++) { const float *p = v[i + (u32)e].pos; a[e][0] = (m[0] * p[0] + m[4] * p[1] + m[12]) * W / 2; a[e][1] = (m[1] * p[0] + m[5] * p[1] + m[13]) * H / 2; }
    float dx = a[1][0] - a[0][0], dy = a[1][1] - a[0][1], l = sqrtf(dx * dx + dy * dy); if (l < 1e-4f) continue; dx /= l; dy /= l;
    float hx = -dy * gl.line_width / 2, hy = dx * gl.line_width / 2, step = gl.stipple ? (float)gl.dash : l; int on = 1;
    for (float s = 0; s < l; s += step, on = !on) {
      if (!on) continue; float e = s + step < l ? s + step : l; if (k + 4 > cap) o = realloc(o, (cap *= 2) * sizeof *o);
      const float at[4][3] = {{s, 1, 0}, {e, 1, 1}, {e, -1, 1}, {s, -1, 0}};
      for (int q = 0; q < 4; q++) { o[k] = v[i + (at[q][2] != 0)]; o[k].pos[0] = (a[0][0] + dx * at[q][0] + hx * at[q][1]) * 2 / W; o[k].pos[1] = (a[0][1] + dy * at[q][0] + hy * at[q][1]) * 2 / H; k++; }
    }
  }
  emit(o, k, GL_QUADS, 1); free(o);
}
NATIVE(opengl32, void, glDrawArrays, (u32 mode, int first, int count)) {
  if (mode != GL_QUADS && mode != GL_TRIANGLES && mode != GL_LINES) { ONCE("glDrawArrays mode %u", mode); return; }
  if (count < 1 || first < 0 || !gl.pos.on || !gl.pos.p) return;
  static Vertex *v; static u32 cap; if ((u32)count > cap) { cap = 2 * (u32)count; free(v); v = malloc(cap * sizeof *v); }
  const Array *pos = &gl.pos, *col = gl.color.on && gl.color.p ? &gl.color : 0, *uv = gl.uv.on && gl.uv.p ? &gl.uv : 0, *nor = gl.normal.on && gl.normal.p ? &gl.normal : 0, *sec = gl.color2.on && gl.color2.p ? &gl.color2 : 0;
  for (u32 i = 0; i < (u32)count; i++) {
    Vertex *o = &v[i]; size_t at = (size_t)first + i;
    memcpy(o->pos, pos->p + at * (size_t)pos->stride, 8);
    if (col) { o->color[3] = 1; memcpy(o->color, col->p + at * (size_t)col->stride, 4 * (size_t)col->size); } else o->color[0] = o->color[1] = o->color[2] = o->color[3] = 1;
    if (uv) memcpy(o->uv, uv->p + at * (size_t)uv->stride, 8); else o->uv[0] = o->uv[1] = 0;
    if (nor) memcpy(o->normal, nor->p + at * (size_t)nor->stride, 12); else { o->normal[0] = o->normal[1] = 0; o->normal[2] = 1; }
    if (sec) memcpy(o->color2, sec->p + at * (size_t)sec->stride, 12); else memset(o->color2, 0, 12);
  }
  if (mode == GL_LINES && (gl.line_width > 1 || gl.stipple)) wide_lines(v, (u32)count); else emit(v, (u32)count, mode, 0);
}

// ---- the window ----
void gl_window(u32 w, u32 h) { if (gl.pass == gl.window) gl.pass = 0; destroy(gl.window); gl.w = w; gl.h = h; gl.window = resource(2, RGBA8, w, h, 1); window_is_fresh = 1; gl.vp[0] = gl.vp[1] = 0; gl.vp[2] = (s32)w; gl.vp[3] = (s32)h; }
static struct { const u8 *rgba; u32 w, h; s32 x, y; } cur; static u32 cur_tex; static u32 cur_hash;
void gl_cursor(const u8 *rgba, u32 w, u32 h, s32 x, s32 y) { cur.rgba = rgba; cur.w = w; cur.h = h; cur.x = x; cur.y = y; }
static void draw_cursor(void) {   // as the window system would, over the finished picture
  if (!cur.rgba) return;
  u32 hash = cur.w; for (u32 i = 0; i < cur.w * cur.h * 4; i++) hash = (hash ^ cur.rgba[i]) * 16777619u;
  if (!cur_tex) cur_tex = texs_new();
  if (hash != cur_hash || !texs[cur_tex].gpu) { cur_hash = hash; Tex *t = &texs[cur_tex]; t->min = t->mag = 0x2600; t->wrap_s = t->wrap_t = 0x812F; make_texture(t, cur.w, cur.h, 0); write_texture(t->gpu, cur.w, cur.h, cur.rgba); }
  u32 bound = gl.bound, program = gl.program, fbo = gl.fbo, src = gl.src, dst = gl.dst; int tex2d = gl.tex2d, blend = gl.blend; s32 vp[4]; memcpy(vp, gl.vp, 16);
  gl.bound = cur_tex; gl.program = 0; gl.fbo = 0; gl.src = 5; gl.dst = 6; gl.tex2d = gl.blend = 1; gl.vp[0] = gl.vp[1] = 0; gl.vp[2] = (s32)gl.w; gl.vp[3] = (s32)gl.h;
  float x0 = 2.0f * (float)cur.x / (float)gl.w - 1, x1 = x0 + 2.0f * (float)cur.w / (float)gl.w, y0 = 1 - 2.0f * (float)cur.y / (float)gl.h, y1 = y0 - 2.0f * (float)cur.h / (float)gl.h;
  Vertex v[4] = {{{x0, y0}, {1, 1, 1, 1}, {0, 0}}, {{x0, y1}, {1, 1, 1, 1}, {0, 1}}, {{x1, y1}, {1, 1, 1, 1}, {1, 1}}, {{x1, y0}, {1, 1, 1, 1}, {1, 0}}}; emit(v, 4, GL_QUADS, 1);
  gl.bound = bound; gl.program = program; gl.fbo = fbo; gl.src = src; gl.dst = dst; gl.tex2d = tex2d; gl.blend = blend; memcpy(gl.vp, vp, 16);
}
void gl_swap(int interval) {
  if (!gl.window) return;
  draw_cursor(); if (window_is_fresh) { Target t = {gl.window, gl.w, gl.h, 0, 1, 1, &window_is_fresh}; begin_pass(&t, 0); }
  rt_gpu_present(gl.window, ++gl.frames, interval ? 1 : 0); gl.pass = 0; gl.view_target = 0;
  static VBlank shown; if (interval) rt_clock_vblank_wait(&shown, 60, (u32)(interval < 0 ? 1 : interval));   // (after it, as the others: the frame is on its way while this waits)
  rt_clock_advance_frame();
}
void rt_gpu_drain_if_open(void) { if (rt_gpu_ring) rt_gpu_drain(); }
// a session's `shot` step (rt/input.c): the checkpoint's line, and the frame just presented saved by the host
void rt_session_shot(const char *name, u32 frame) {
  rt_log("checkpoint %s frame %u: %llu draws", name, frame, gl.draws); if (!rt_gpu_ring) return;
  char text[64]; int n = snprintf(text, sizeof text, "shot %s", name); u8 *p = rt_gpu_rec_begin(GPU_R_MARK, (u32)n); memcpy(p, text, (size_t)n); rt_gpu_rec_end();
}
