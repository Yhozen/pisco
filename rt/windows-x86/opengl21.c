// SPDX-License-Identifier: GPL-2.0-or-later
// What OpenGL 1.2 to 2.1 add to opengl32.dll (opengl32.h): shader and program objects, whose GLSL is WGSL from
// gl_glsl.c, their uniforms, and the functions of the extensions under the names OpenGL gave them. Every function of the
// six versions is here, since a loader (GLEW) takes a version for missing when one of its functions is; those that are
// not done say so once if called, and do nothing: 3D textures, the secondary colour, fog coordinates, window raster
// positions, point parameters, the separate stencil functions, and vertex attributes given as doubles or integers.
// Occlusion queries count nothing (GL_QUERY_COUNTER_BITS is 0, which OpenGL allows).
// An app that looks at GL_VERSION is told 2.1 when its recipe says so ([quirks] opengl = "2.1").
#include <stdlib.h>
#include "../windows/com.h"
#include "opengl32.h"

static float f32_of(u32 bits) { float f; memcpy(&f, &bits, 4); return f; }
static float argf(Cpu *c, int slot) { return f32_of((u32)ARG(slot)); }

// ---- the extensions' functions under OpenGL's names ----
void imp_opengl32_glActiveTextureARB(Cpu *c); IMP(opengl32, glActiveTexture) { imp_opengl32_glActiveTextureARB(c); }
void imp_opengl32_glClientActiveTextureARB(Cpu *c); IMP(opengl32, glClientActiveTexture) { imp_opengl32_glClientActiveTextureARB(c); }
void imp_opengl32_glCompressedTexImage2DARB(Cpu *c); IMP(opengl32, glCompressedTexImage2D) { imp_opengl32_glCompressedTexImage2DARB(c); }
void imp_opengl32_glCompressedTexSubImage2DARB(Cpu *c); IMP(opengl32, glCompressedTexSubImage2D) { imp_opengl32_glCompressedTexSubImage2DARB(c); }
void imp_opengl32_glGetCompressedTexImageARB(Cpu *c); IMP(opengl32, glGetCompressedTexImage) { imp_opengl32_glGetCompressedTexImageARB(c); }
void imp_opengl32_glBindBufferARB(Cpu *c); IMP(opengl32, glBindBuffer) { imp_opengl32_glBindBufferARB(c); }
void imp_opengl32_glGenBuffersARB(Cpu *c); IMP(opengl32, glGenBuffers) { imp_opengl32_glGenBuffersARB(c); }
void imp_opengl32_glDeleteBuffersARB(Cpu *c); IMP(opengl32, glDeleteBuffers) { imp_opengl32_glDeleteBuffersARB(c); }
void imp_opengl32_glIsBufferARB(Cpu *c); IMP(opengl32, glIsBuffer) { imp_opengl32_glIsBufferARB(c); }
void imp_opengl32_glBufferDataARB(Cpu *c); IMP(opengl32, glBufferData) { imp_opengl32_glBufferDataARB(c); }
void imp_opengl32_glBufferSubDataARB(Cpu *c); IMP(opengl32, glBufferSubData) { imp_opengl32_glBufferSubDataARB(c); }
void imp_opengl32_glGetBufferSubDataARB(Cpu *c); IMP(opengl32, glGetBufferSubData) { imp_opengl32_glGetBufferSubDataARB(c); }
void imp_opengl32_glGetBufferParameterivARB(Cpu *c); IMP(opengl32, glGetBufferParameteriv) { imp_opengl32_glGetBufferParameterivARB(c); }
void imp_opengl32_glMapBufferARB(Cpu *c); IMP(opengl32, glMapBuffer) { imp_opengl32_glMapBufferARB(c); }
void imp_opengl32_glUnmapBufferARB(Cpu *c); IMP(opengl32, glUnmapBuffer) { imp_opengl32_glUnmapBufferARB(c); }
void imp_opengl32_glVertexAttribPointerARB(Cpu *c); IMP(opengl32, glVertexAttribPointer) { imp_opengl32_glVertexAttribPointerARB(c); }
void imp_opengl32_glEnableVertexAttribArrayARB(Cpu *c); IMP(opengl32, glEnableVertexAttribArray) { imp_opengl32_glEnableVertexAttribArrayARB(c); }
void imp_opengl32_glDisableVertexAttribArrayARB(Cpu *c); IMP(opengl32, glDisableVertexAttribArray) { imp_opengl32_glDisableVertexAttribArrayARB(c); }
void imp_opengl32_glDrawElements(Cpu *c); void imp_opengl32_glDrawArrays(Cpu *c);
static void one_of_many(Cpu *c, void (*draw)(Cpu *), const u32 *args, int n) {   // a call with its own arguments
  u64 sp = R[RSP]; u32 *a = malloc(4 * (n + 1)); a[0] = 0; for (int i = 0; i < n; i++) a[1 + i] = args[i];
  R[RSP] = (uptr)a; draw(c); R[RSP] = sp; free(a);
}
IMP(opengl32, glDrawRangeElements) { u32 a[4] = {(u32)ARG(0), (u32)ARG(3), (u32)ARG(4), (u32)ARG(5)}; one_of_many(c, imp_opengl32_glDrawElements, a, 4); }   // (mode, start, end, count, type, indices)
IMP(opengl32, glDrawRangeElementsEXT) { imp_opengl32_glDrawRangeElements(c); }
IMP(opengl32, glMultiDrawArrays) { // (mode, first[], count[], how many)
  if (gl_negative((u32)ARG(3))) return;
  for (u32 i = 0, n = (u32)ARG(3); i < n; i++) { u32 a[3] = {(u32)ARG(0), M32(ARG(1) + 4 * i), M32(ARG(2) + 4 * i)}; one_of_many(c, imp_opengl32_glDrawArrays, a, 3); }
}
IMP(opengl32, glMultiDrawElements) { // (mode, count[], type, indices[], how many)
  if (gl_negative((u32)ARG(4))) return;
  for (u32 i = 0, n = (u32)ARG(4); i < n; i++) { u32 a[4] = {(u32)ARG(0), M32(ARG(1) + 4 * i), (u32)ARG(2), M32(ARG(3) + 4 * i)}; one_of_many(c, imp_opengl32_glDrawElements, a, 4); }
}
static void texcoords(Cpu *c, int n, int at_pointer) {
  float v[4] = {0, 0, 0, 1}; for (int i = 0; i < n; i++) v[i] = at_pointer ? f32_of(M32(ARG(1) + 4 * i)) : argf(c, 1 + i);
  gl_texcoord((u32)ARG(0) - 0x84C0, v[0], v[1], v[2], v[3]);
}
IMP(opengl32, glMultiTexCoord1f) { texcoords(c, 1, 0); }
IMP(opengl32, glMultiTexCoord2f) { texcoords(c, 2, 0); }
IMP(opengl32, glMultiTexCoord3f) { texcoords(c, 3, 0); }
IMP(opengl32, glMultiTexCoord4f) { texcoords(c, 4, 0); }
IMP(opengl32, glMultiTexCoord1fv) { texcoords(c, 1, 1); }
IMP(opengl32, glMultiTexCoord2fv) { texcoords(c, 2, 1); }
IMP(opengl32, glMultiTexCoord3fv) { texcoords(c, 3, 1); }
IMP(opengl32, glMultiTexCoord4fv) { texcoords(c, 4, 1); }
static void transposed(Cpu *c, int doubles, int multiply) {
  float m[16]; for (int i = 0; i < 16; i++) { float v; if (doubles) { double d; memcpy(&d, (void *)GP(ARG(0) + 8 * i), 8); v = (float)d; } else v = f32_of(M32(ARG(0) + 4 * i)); m[i % 4 * 4 + i / 4] = v; }
  gl_matrix(m, multiply);
}
IMP(opengl32, glLoadTransposeMatrixf) { transposed(c, 0, 0); }
IMP(opengl32, glLoadTransposeMatrixd) { transposed(c, 1, 0); }
IMP(opengl32, glMultTransposeMatrixf) { transposed(c, 0, 1); }
IMP(opengl32, glMultTransposeMatrixd) { transposed(c, 1, 1); }
// ---- a generic attribute's current value, for the vertices of a draw without an array for it ----
IMP(opengl32, glVertexAttrib1f) { gl_attrib_value((u32)ARG(0), argf(c, 1), 0, 0, 1); }
IMP(opengl32, glVertexAttrib2f) { gl_attrib_value((u32)ARG(0), argf(c, 1), argf(c, 2), 0, 1); }
IMP(opengl32, glVertexAttrib3f) { gl_attrib_value((u32)ARG(0), argf(c, 1), argf(c, 2), argf(c, 3), 1); }
IMP(opengl32, glVertexAttrib4f) { gl_attrib_value((u32)ARG(0), argf(c, 1), argf(c, 2), argf(c, 3), argf(c, 4)); }
IMP(opengl32, glVertexAttrib1fv) { u64 p = ARG(1); gl_attrib_value((u32)ARG(0), f32_of(M32(p)), 0, 0, 1); }
IMP(opengl32, glVertexAttrib2fv) { u64 p = ARG(1); gl_attrib_value((u32)ARG(0), f32_of(M32(p)), f32_of(M32(p + 4)), 0, 1); }
IMP(opengl32, glVertexAttrib3fv) { u64 p = ARG(1); gl_attrib_value((u32)ARG(0), f32_of(M32(p)), f32_of(M32(p + 4)), f32_of(M32(p + 8)), 1); }
IMP(opengl32, glVertexAttrib4fv) { u64 p = ARG(1); gl_attrib_value((u32)ARG(0), f32_of(M32(p)), f32_of(M32(p + 4)), f32_of(M32(p + 8)), f32_of(M32(p + 12))); }
IMP(opengl32, glVertexAttrib4Nub) { gl_attrib_value((u32)ARG(0), (u8)ARG(1) / 255.0f, (u8)ARG(2) / 255.0f, (u8)ARG(3) / 255.0f, (u8)ARG(4) / 255.0f); }
IMP(opengl32, glVertexAttrib4Nubv) { u64 p = ARG(1); gl_attrib_value((u32)ARG(0), M8(p) / 255.0f, M8(p + 1) / 255.0f, M8(p + 2) / 255.0f, M8(p + 3) / 255.0f); }
IMP(opengl32, glGetVertexAttribiv) { // (index, name, out)
  if ((u32)ARG(0) >= GL_GLSL_ATTRIBS) { gl_fail(0x501); return; }
  if ((u32)ARG(1) == 0x8626) { const float *v = gl_attrib_current((u32)ARG(0)); for (int i = 0; i < 4; i++) M32(ARG(2) + 4 * i) = (u32)(s32)v[i]; return; }   // GL_CURRENT_VERTEX_ATTRIB
  u32 v = 0; gl_attrib_info((u32)ARG(0), (u32)ARG(1), &v); M32(ARG(2)) = v;
}
static void attrib_floats(Cpu *c, int doubles) {
  float v[4]; int n = 1; if ((u32)ARG(0) >= GL_GLSL_ATTRIBS) { gl_fail(0x501); return; }
  if ((u32)ARG(1) == 0x8626) { memcpy(v, gl_attrib_current((u32)ARG(0)), 16); n = 4; } else { u32 k = 0; gl_attrib_info((u32)ARG(0), (u32)ARG(1), &k); v[0] = (float)k; }
  for (int i = 0; i < n; i++) if (doubles) { double d = v[i]; memcpy((void *)GP(ARG(2) + 8 * i), &d, 8); } else memcpy((void *)GP(ARG(2) + 4 * i), &v[i], 4);
}
IMP(opengl32, glGetVertexAttribfv) { attrib_floats(c, 0); }
IMP(opengl32, glGetVertexAttribdv) { attrib_floats(c, 1); }
IMP(opengl32, glGetVertexAttribPointerv) { u32 v = 0; if ((u32)ARG(0) >= GL_GLSL_ATTRIBS) { gl_fail(0x501); return; } gl_attrib_info((u32)ARG(0), 0x8645, &v); M32(ARG(2)) = v; }   // GL_VERTEX_ATTRIB_ARRAY_POINTER
IMP(opengl32, glDrawBuffers) { // (n, buffers): the one colour buffer there is, or none
  u32 n = (u32)ARG(0), b = n ? M32(ARG(1)) : 0;
  if (n > 1) { gl_fail(0x501); return; }
  if (b != 0x8CE0 && b != 0x0405 && b != 0x0402 && b != 0x0404 && b != 0x0408) gl_not_done("glDrawBuffers of no colour buffer");   // GL_COLOR_ATTACHMENT0, GL_BACK, GL_BACK_LEFT, GL_FRONT, GL_FRONT_AND_BACK
}
// ---- occlusion queries: names, and counters of no bits ----
static u32 query_next = 1;
IMP(opengl32, glGenQueries) { if (gl_negative((u32)ARG(0))) return; for (u32 i = 0; i < (u32)ARG(0); i++) M32(ARG(1) + 4 * i) = query_next++; }
IMP(opengl32, glDeleteQueries) { gl_negative((u32)ARG(0)); }
IMP(opengl32, glIsQuery) { RET(ARG(0) && (u32)ARG(0) < query_next); }
IMP(opengl32, glBeginQuery) {}
IMP(opengl32, glEndQuery) {}
IMP(opengl32, glGetQueryiv) { M32(ARG(2)) = 0; }
IMP(opengl32, glGetQueryObjectiv) { M32(ARG(2)) = (u32)ARG(1) == 0x8867; }   // GL_QUERY_RESULT_AVAILABLE
IMP(opengl32, glGetQueryObjectuiv) { M32(ARG(2)) = (u32)ARG(1) == 0x8867; }

// ---- shader and program objects: one set of names for both ----
typedef struct { u32 type; char *text, *read; u32 len, read_len; GlGlslShader info; int deleted, attached; } Shader;   // type: GL_VERTEX_SHADER or GL_FRAGMENT_SHADER; read: the text as it was compiled last, which a link takes
typedef struct { Shader *s; GlProgram *p; } GlObject;
enum { VERTEX_SHADER = 0x8B31, FRAGMENT_SHADER = 0x8B30, INVALID_VALUE = 0x501, INVALID_OPERATION = 0x502 };
static GlObject *objects; static u32 object_cap, object_next = 1, in_use;
static u32 new_object(Shader *s, GlProgram *p) {
  if (object_next >= object_cap) { u32 n = object_cap ? 2 * object_cap : 64; objects = realloc(objects, n * sizeof *objects); memset(objects + object_cap, 0, (n - object_cap) * sizeof *objects); object_cap = n; }
  objects[object_next] = (GlObject){s, p}; return object_next++;
}
static GlObject *object(u32 name) { return name && name < object_next && (objects[name].s || objects[name].p) ? &objects[name] : 0; }
// the object a call names, or 0 with the error OpenGL gives: no such name, or a name of the other kind
static Shader *shader_of(u32 name) { GlObject *o = object(name); if (o && o->s) return o->s; gl_fail(o ? INVALID_OPERATION : INVALID_VALUE); return 0; }
static int linked(const GlProgram *p) { return p->info.ok && !p->relink_failed; }   // GL_LINK_STATUS
static GlProgram *program_of(u32 name) { GlObject *o = object(name); if (o && o->p) return o->p; gl_fail(o ? INVALID_OPERATION : INVALID_VALUE); return 0; }
u32 gl_program_in_use(void) { return in_use; }
GlProgram *gl_program_ready(void) { GlObject *o = object(in_use); return o && o->p && o->p->info.ok ? o->p : 0; }

IMP(opengl32, glCreateShader) {
  u32 type = (u32)ARG(0); if (type != VERTEX_SHADER && type != FRAGMENT_SHADER) { gl_fail(0x500); RET(0); return; }
  Shader *s = calloc(1, sizeof *s); s->type = type; RET(new_object(s, 0));
}
IMP(opengl32, glCreateProgram) { RET(new_object(0, calloc(1, sizeof(GlProgram)))); }
IMP(opengl32, glIsShader) { GlObject *o = object((u32)ARG(0)); RET(o && o->s); }
IMP(opengl32, glIsProgram) { GlObject *o = object((u32)ARG(0)); RET(o && o->p); }
static void release_shader(u32 name) { Shader *s = objects[name].s; if (!s->deleted || s->attached) return; free(s->text); free(s->read); free(s); objects[name].s = 0; }
IMP(opengl32, glDeleteShader) { if (!ARG(0)) return; Shader *s = shader_of((u32)ARG(0)); if (s) { s->deleted = 1; release_shader((u32)ARG(0)); } }   // (one a program has goes when that lets go of it)
static void detach(GlProgram *p, u32 i) { u32 name = p->attached[i]; p->attached[i] = p->attached[--p->attached_count]; objects[name].s->attached--; release_shader(name); }
static void drop_stages(GlProgram *p) { for (int i = 0; i < 18; i++) if (p->stage[i / 9][i % 9]) { gl_drop(p->stage[i / 9][i % 9]); p->stage[i / 9][i % 9] = 0; } }
static void release_program(u32 name) {
  GlProgram *p = objects[name].p; if (!p->deleted || in_use == name) return;
  while (p->attached_count) detach(p, 0);
  drop_stages(p); free(p->text[0]); free(p->text[1]); free(p->bound); free(p); objects[name].p = 0;
}
IMP(opengl32, glDeleteProgram) { if (!ARG(0)) return; GlProgram *p = program_of((u32)ARG(0)); if (p) { p->deleted = 1; release_program((u32)ARG(0)); } }
IMP(opengl32, glShaderSource) { // (shader, count, strings, lengths or 0; a length below 0: to the string's end)
  Shader *s = shader_of((u32)ARG(0)); u32 n = (u32)ARG(1), total = 0; if (!s || gl_negative(n)) return;
  for (int pass = 0; pass < 2; pass++) {
    u32 at = 0;
    for (u32 i = 0; i < n; i++) {
      const char *t = GSTR(M32(ARG(2) + 4 * i)); s32 given = ARG(3) ? (s32)M32(ARG(3) + 4 * i) : -1; u32 len = given < 0 ? (u32)strlen(t) : (u32)given;
      if (pass) memcpy(s->text + at, t, len);
      at += len;
    }
    if (!pass) { total = at; free(s->text); s->text = malloc(total + 1); }
  }
  s->text[total] = 0; s->len = total;
}
IMP(opengl32, glCompileShader) {
  Shader *s = shader_of((u32)ARG(0)); if (!s) return;
  s->read = realloc(s->read, s->len + 1); if (s->text) memcpy(s->read, s->text, s->len); s->read[s->len] = 0; s->read_len = s->len;
  if (!gl_glsl_read(s->type == FRAGMENT_SHADER, s->read, s->read_len, &s->info)) com_unsure("OpenGL: shader %u is not translated: %s", (u32)ARG(0), s->info.log);
}
IMP(opengl32, glAttachShader) {
  GlProgram *p = program_of((u32)ARG(0)); Shader *s = p ? shader_of((u32)ARG(1)) : 0; if (!s) return;
  for (u32 i = 0; i < p->attached_count; i++) if (p->attached[i] == (u32)ARG(1)) { gl_fail(INVALID_OPERATION); return; }
  if (p->attached_count == 8) { gl_fail(0x505); return; }
  p->attached[p->attached_count++] = (u32)ARG(1); s->attached++;
}
IMP(opengl32, glDetachShader) {
  GlProgram *p = program_of((u32)ARG(0)); if (!p) return;
  for (u32 i = 0; i < p->attached_count; i++) if (p->attached[i] == (u32)ARG(1)) { detach(p, i); return; }
  gl_fail(INVALID_OPERATION);
}
IMP(opengl32, glBindAttribLocation) { // (program, location, name): for the next glLinkProgram
  GlProgram *p = program_of((u32)ARG(0)); const char *name = GSTR(ARG(2)); if (!p) return;
  if ((u32)ARG(1) >= GL_GLSL_ATTRIBS || strlen(name) >= sizeof p->bound->name) { gl_fail(INVALID_VALUE); return; }
  if (!strncmp(name, "gl_", 3)) { gl_fail(INVALID_OPERATION); return; }
  u32 i = 0; while (i < p->bound_count && strcmp(p->bound[i].name, name)) i++;
  if (i == p->bound_count) { p->bound = realloc(p->bound, ++p->bound_count * sizeof *p->bound); strcpy(p->bound[i].name, name); }
  p->bound[i].location = (u32)ARG(1);
}
u32 gl_program_stage(GlProgram *p, int stage, int alpha_test) {
  u32 *id = &p->stage[stage][alpha_test]; if (*id) return *id;
  size_t cap = 32 * (size_t)p->len[stage] + 65536; char *out = malloc(cap); size_t n = gl_glsl_wgsl(stage, p->text[stage], p->len[stage], alpha_test, &p->info, out, cap);
  if (n) *id = gl_stage_record(out, n); else com_unsure("OpenGL: a %s shader is not translated: %s", stage ? "fragment" : "vertex", p->info.log);
  free(out); return *id;
}
IMP(opengl32, glLinkProgram) {
  GlProgram *p = program_of((u32)ARG(0)); if (!p) return;
  Shader *part[2] = {0, 0}; int twice = 0;
  for (u32 i = 0; i < p->attached_count; i++) { Shader *s = objects[p->attached[i]].s; int k = s->type == FRAGMENT_SHADER; twice |= part[k] != 0; part[k] = s; }
  static GlGlslProgram info; int ok = gl_glsl_link(part[0] ? &part[0]->info : 0, part[1] ? &part[1]->info : 0, p->bound, (int)p->bound_count, &info);
  if (twice) { info.ok = ok = 0; snprintf(info.log, sizeof info.log, "two shaders of one stage are not translated"); }
  p->relink_failed = !ok && p->info.ok && in_use == (u32)ARG(0);
  if (!ok) {
    com_unsure("OpenGL: program %u is not linked: %s", (u32)ARG(0), info.log);
    if (p->relink_failed) { memcpy(p->info.log, info.log, sizeof info.log); return; }   // (the program in use goes on as it was linked before, until another is used)
  }
  drop_stages(p); memset(p->values, 0, sizeof p->values); memset(p->unit, 0, sizeof p->unit); p->info = info; if (!ok) return;
  for (int k = 0; k < 2; k++) { free(p->text[k]); p->len[k] = part[k]->read_len; p->text[k] = malloc(p->len[k] + 1); memcpy(p->text[k], part[k]->read, p->len[k] + 1); }
  if (!gl_program_stage(p, 0, 0) || !gl_program_stage(p, 1, 0)) p->info.ok = 0;
  if (gl_logs()) rt_log("OpenGL: program %u is linked: %d uniforms in %u rows, %d samplers, attributes 0x%x", (u32)ARG(0), p->info.uniforms.count, p->info.rows, p->info.samplers.count, p->info.attribs);
}
IMP(opengl32, glValidateProgram) { program_of((u32)ARG(0)); }
IMP(opengl32, glUseProgram) {
  u32 name = (u32)ARG(0), was = in_use; if (name) { GlProgram *p = program_of(name); if (!p) return; if (!linked(p)) { gl_fail(INVALID_OPERATION); return; } }
  in_use = name; if (!was || was == name || !object(was)) return;
  if (objects[was].p->relink_failed) { objects[was].p->relink_failed = 0; objects[was].p->info.ok = 0; }
  release_program(was);
}
static void text_out(Cpu *c, const char *s, int size, int len, int to) {   // (.., size, length *, text *): the arguments' places
  s32 cap = (s32)ARG(size); u32 n = (u32)strlen(s); if (cap <= 0) { if (ARG(len)) M32(ARG(len)) = 0; return; }
  if (n > (u32)cap - 1) n = (u32)cap - 1;
  memcpy((void *)GP(ARG(to)), s, n); M8(ARG(to) + n) = 0; if (ARG(len)) M32(ARG(len)) = n;
}
IMP(opengl32, glGetShaderInfoLog) { Shader *s = shader_of((u32)ARG(0)); if (s) text_out(c, s->info.log, 1, 2, 3); }
IMP(opengl32, glGetShaderSource) { Shader *s = shader_of((u32)ARG(0)); if (s) text_out(c, s->text ? s->text : "", 1, 2, 3); }
IMP(opengl32, glGetProgramInfoLog) { GlProgram *p = program_of((u32)ARG(0)); if (p) text_out(c, p->info.log, 1, 2, 3); }
IMP(opengl32, glGetShaderiv) {
  Shader *s = shader_of((u32)ARG(0)); u32 v = 0; if (!s) return;
  switch ((u32)ARG(1)) {
  case 0x8B4F: v = s->type; break; case 0x8B80: v = (u32)s->deleted; break; case 0x8B81: v = (u32)s->info.ok; break;   // GL_SHADER_TYPE, GL_DELETE_STATUS, GL_COMPILE_STATUS
  case 0x8B84: v = s->info.log[0] ? (u32)strlen(s->info.log) + 1 : 0; break; case 0x8B88: v = s->text ? s->len + 1 : 0; break;   // GL_INFO_LOG_LENGTH, GL_SHADER_SOURCE_LENGTH
  default: gl_fail(0x500); return;
  }
  M32(ARG(2)) = v;
}
// (an array is called name[0], as drivers call it)
static u32 name_length(const GlGlslVar *v) { return (u32)strlen(v->name) + (v->count ? 4 : 1); }
static u32 longest(const GlGlslVars *l) { u32 n = 0; for (int i = 0; i < l->count; i++) if (name_length(&l->v[i]) > n) n = name_length(&l->v[i]); return n; }
IMP(opengl32, glGetProgramiv) {
  GlProgram *p = program_of((u32)ARG(0)); u32 v = 0, a, b; if (!p) return;
  switch ((u32)ARG(1)) {
  case 0x8B80: v = (u32)p->deleted; break; case 0x8B82: case 0x8B83: v = (u32)linked(p); break;           // GL_DELETE_STATUS, GL_LINK_STATUS, GL_VALIDATE_STATUS
  case 0x8B84: v = p->info.log[0] ? (u32)strlen(p->info.log) + 1 : 0; break; case 0x8B85: v = p->attached_count; break;   // GL_INFO_LOG_LENGTH, GL_ATTACHED_SHADERS
  case 0x8B86: v = (u32)(p->info.uniforms.count + p->info.samplers.count); break; case 0x8B89: v = (u32)p->info.attributes.count; break;   // GL_ACTIVE_UNIFORMS, GL_ACTIVE_ATTRIBUTES
  case 0x8B87: a = longest(&p->info.uniforms); b = longest(&p->info.samplers); v = a > b ? a : b; break; case 0x8B8A: v = longest(&p->info.attributes); break;   // the longest names
  default: gl_fail(0x500); return;
  }
  M32(ARG(2)) = v;
}
IMP(opengl32, glGetAttachedShaders) { // (program, most, count *, shaders *)
  GlProgram *p = program_of((u32)ARG(0)); u32 n = 0; if (!p) return;
  for (; n < p->attached_count && n < (u32)ARG(1); n++) M32(ARG(3) + 4 * n) = p->attached[n];
  if (ARG(2)) M32(ARG(2)) = n;
}
static u32 type_number(GlslType t) {
  if (t.kind == GLSL_SAMPLER_2D) return 0x8B5E; if (t.kind == GLSL_SAMPLER_CUBE) return 0x8B60;
  if (t.cols > 1) { static const u32 m[3][3] = {{0x8B5A, 0x8B65, 0x8B66}, {0x8B67, 0x8B5B, 0x8B68}, {0x8B69, 0x8B6A, 0x8B5C}}; return m[t.cols - 2][t.rows - 2]; }
  if (t.rows == 1) return t.kind == GLSL_FLOAT ? 0x1406 : t.kind == GLSL_INT ? 0x1404 : 0x8B56;
  return (t.kind == GLSL_FLOAT ? 0x8B50 : t.kind == GLSL_INT ? 0x8B53 : 0x8B57) + t.rows - 2u;
}
static void active(Cpu *c, const GlGlslVar *v) {   // (program, index, room, length *, size *, type *, name *)
  char name[80]; snprintf(name, sizeof name, "%s%s", v->name, v->count ? "[0]" : "");
  if (ARG(4)) M32(ARG(4)) = v->count ? v->count : 1;
  if (ARG(5)) M32(ARG(5)) = type_number(v->type);
  text_out(c, name, 2, 3, 6);
}
IMP(opengl32, glGetActiveAttrib) { GlProgram *p = program_of((u32)ARG(0)); if (!p) return; if ((u32)ARG(1) >= (u32)p->info.attributes.count) { gl_fail(INVALID_VALUE); return; } active(c, &p->info.attributes.v[(u32)ARG(1)]); }
IMP(opengl32, glGetActiveUniform) {
  GlProgram *p = program_of((u32)ARG(0)); u32 i = (u32)ARG(1); if (!p) return;
  u32 n = (u32)p->info.uniforms.count; if (i >= n + (u32)p->info.samplers.count) { gl_fail(INVALID_VALUE); return; }
  active(c, i < n ? &p->info.uniforms.v[i] : &p->info.samplers.v[i - n]);
}
IMP(opengl32, glGetAttribLocation) {
  GlProgram *p = program_of((u32)ARG(0)); if (!p) { RET(-1); return; } if (!linked(p)) { gl_fail(INVALID_OPERATION); RET(-1); return; }
  for (int i = 0; i < p->info.attributes.count; i++) if (!p->info.attributes.v[i].fixed && !strcmp(p->info.attributes.v[i].name, GSTR(ARG(1)))) { RET(p->info.attributes.v[i].at); return; }
  RET(-1);
}
// A uniform's location is its first row in the block, an array element's its own first row; a sampler's is from
// SAMPLERS_AT on
enum { SAMPLERS_AT = 0x10000 };
IMP(opengl32, glGetUniformLocation) {
  GlProgram *p = program_of((u32)ARG(0)); if (!p) { RET(-1); return; } if (!linked(p)) { gl_fail(INVALID_OPERATION); RET(-1); return; }
  const char *name = GSTR(ARG(1)), *b = strchr(name, '['); size_t n = b ? (size_t)(b - name) : strlen(name); int element = b ? atoi(b + 1) : 0;
  for (int k = 0; k < 2; k++) {
    const GlGlslVars *l = k ? &p->info.samplers : &p->info.uniforms;
    for (int i = 0; i < l->count; i++) {
      const GlGlslVar *v = &l->v[i]; if (strlen(v->name) != n || memcmp(v->name, name, n) || (b && (element < 0 || element >= v->count))) continue;
      RET(k ? SAMPLERS_AT + v->at : v->at + element * v->type.cols); return;
    }
  }
  RET(-1);
}
// the uniform a location is in, and which element; 0 with GL_INVALID_OPERATION. -1 is passed over in silence
static const GlGlslVar *at_location(const GlProgram *p, s32 at, u32 *element) {
  for (int i = 0; i < p->info.uniforms.count; i++) {
    const GlGlslVar *v = &p->info.uniforms.v[i]; u32 n = v->count ? v->count : 1, k = (u32)(at - v->at) / v->type.cols;
    if (at >= v->at && k < n && (u32)(at - v->at) % v->type.cols == 0) { *element = k; return v; }
  }
  gl_fail(INVALID_OPERATION); return 0;
}
static void uniform(s32 at, int integers, int n, s32 count, const u32 *from) {
  GlProgram *p = gl_program_ready(); u32 k = 0; if (!p) { gl_fail(INVALID_OPERATION); return; } if (at == -1) return; if (count < 0) { gl_fail(INVALID_VALUE); return; }
  if (at >= SAMPLERS_AT) {
    if (!integers || n != 1 || count > 1 || at - SAMPLERS_AT >= p->info.samplers.count) { gl_fail(INVALID_OPERATION); return; }
    if (count) p->unit[at - SAMPLERS_AT] = from[0]; return;
  }
  const GlGlslVar *v = at_location(p, at, &k); if (!v) return;
  if (v->type.cols > 1 || v->type.rows != n || (count > 1 && !v->count) || (v->type.kind == GLSL_FLOAT && integers) || (v->type.kind == GLSL_INT && !integers)) { gl_fail(INVALID_OPERATION); return; }
  u32 most = v->count ? v->count : 1;
  for (s32 i = 0; i < count && k + (u32)i < most; i++) for (int j = 0; j < n; j++) {
    u32 w; memcpy(&w, (const u8 *)from + 4 * (i * n + j), 4); if (v->type.kind == GLSL_BOOL) w = integers ? w != 0 : f32_of(w) != 0;
    memcpy(&p->values[at + i][j], &w, 4);
  }
}
static void uniform_matrix(Cpu *c, int cols, int rows) {   // (location, count, transpose, values)
  GlProgram *p = gl_program_ready(); s32 at = (s32)ARG(0), count = (s32)ARG(1); u32 k = 0; if (!p) { gl_fail(INVALID_OPERATION); return; } if (at == -1) return; if (count < 0) { gl_fail(INVALID_VALUE); return; }
  const GlGlslVar *v = at_location(p, at, &k); if (!v) return;
  if (v->type.cols != cols || v->type.rows != rows || (count > 1 && !v->count)) { gl_fail(INVALID_OPERATION); return; }
  const u8 *from = (const u8 *)GP(ARG(3)); u32 most = v->count ? v->count : 1; int turn = (u8)ARG(2) != 0;
  for (s32 i = 0; i < count && k + (u32)i < most; i++, from += 4 * cols * rows) for (int x = 0; x < cols; x++) for (int y = 0; y < rows; y++) memcpy(&p->values[at + i * cols + x][y], from + 4 * (turn ? y * cols + x : x * rows + y), 4);
}
static void get_uniform(Cpu *c, int floats) {   // (program, location, out): one element, a matrix column by column
  GlProgram *p = program_of((u32)ARG(0)); s32 at = (s32)ARG(1); u32 k = 0; if (!p) return; if (!p->info.ok) { gl_fail(INVALID_OPERATION); return; }
  if (at >= SAMPLERS_AT && at - SAMPLERS_AT < p->info.samplers.count) { float f = (float)p->unit[at - SAMPLERS_AT]; if (floats) memcpy((void *)GP(ARG(2)), &f, 4); else M32(ARG(2)) = p->unit[at - SAMPLERS_AT]; return; }
  const GlGlslVar *v = at_location(p, at, &k); if (!v) return;
  for (int x = 0; x < v->type.cols; x++) for (int y = 0; y < v->type.rows; y++) {
    u32 w; memcpy(&w, &p->values[at + x][y], 4); int is_float = v->type.kind == GLSL_FLOAT;
    if (is_float && !floats) w = (u32)(s32)f32_of(w); else if (!is_float && floats) { float f = (float)(s32)w; memcpy(&w, &f, 4); }
    M32(ARG(2) + 4 * (x * v->type.rows + y)) = w;
  }
}
IMP(opengl32, glGetUniformfv) { get_uniform(c, 1); }
IMP(opengl32, glGetUniformiv) { get_uniform(c, 0); }
IMP(opengl32, glUniform1f) { u32 v[1]; for (int i = 0; i < 1; i++) v[i] = (u32)ARG(1 + i); uniform((s32)ARG(0), 0, 1, 1, v); }
IMP(opengl32, glUniform1fv) { uniform((s32)ARG(0), 0, 1, (s32)ARG(1), (const u32 *)GP(ARG(2))); }
IMP(opengl32, glUniform1i) { u32 v[1]; for (int i = 0; i < 1; i++) v[i] = (u32)ARG(1 + i); uniform((s32)ARG(0), 1, 1, 1, v); }
IMP(opengl32, glUniform1iv) { uniform((s32)ARG(0), 1, 1, (s32)ARG(1), (const u32 *)GP(ARG(2))); }
IMP(opengl32, glUniform2f) { u32 v[2]; for (int i = 0; i < 2; i++) v[i] = (u32)ARG(1 + i); uniform((s32)ARG(0), 0, 2, 1, v); }
IMP(opengl32, glUniform2fv) { uniform((s32)ARG(0), 0, 2, (s32)ARG(1), (const u32 *)GP(ARG(2))); }
IMP(opengl32, glUniform2i) { u32 v[2]; for (int i = 0; i < 2; i++) v[i] = (u32)ARG(1 + i); uniform((s32)ARG(0), 1, 2, 1, v); }
IMP(opengl32, glUniform2iv) { uniform((s32)ARG(0), 1, 2, (s32)ARG(1), (const u32 *)GP(ARG(2))); }
IMP(opengl32, glUniform3f) { u32 v[3]; for (int i = 0; i < 3; i++) v[i] = (u32)ARG(1 + i); uniform((s32)ARG(0), 0, 3, 1, v); }
IMP(opengl32, glUniform3fv) { uniform((s32)ARG(0), 0, 3, (s32)ARG(1), (const u32 *)GP(ARG(2))); }
IMP(opengl32, glUniform3i) { u32 v[3]; for (int i = 0; i < 3; i++) v[i] = (u32)ARG(1 + i); uniform((s32)ARG(0), 1, 3, 1, v); }
IMP(opengl32, glUniform3iv) { uniform((s32)ARG(0), 1, 3, (s32)ARG(1), (const u32 *)GP(ARG(2))); }
IMP(opengl32, glUniform4f) { u32 v[4]; for (int i = 0; i < 4; i++) v[i] = (u32)ARG(1 + i); uniform((s32)ARG(0), 0, 4, 1, v); }
IMP(opengl32, glUniform4fv) { uniform((s32)ARG(0), 0, 4, (s32)ARG(1), (const u32 *)GP(ARG(2))); }
IMP(opengl32, glUniform4i) { u32 v[4]; for (int i = 0; i < 4; i++) v[i] = (u32)ARG(1 + i); uniform((s32)ARG(0), 1, 4, 1, v); }
IMP(opengl32, glUniform4iv) { uniform((s32)ARG(0), 1, 4, (s32)ARG(1), (const u32 *)GP(ARG(2))); }
IMP(opengl32, glUniformMatrix2fv) { uniform_matrix(c, 2, 2); }
IMP(opengl32, glUniformMatrix2x3fv) { uniform_matrix(c, 2, 3); }
IMP(opengl32, glUniformMatrix2x4fv) { uniform_matrix(c, 2, 4); }
IMP(opengl32, glUniformMatrix3x2fv) { uniform_matrix(c, 3, 2); }
IMP(opengl32, glUniformMatrix3fv) { uniform_matrix(c, 3, 3); }
IMP(opengl32, glUniformMatrix3x4fv) { uniform_matrix(c, 3, 4); }
IMP(opengl32, glUniformMatrix4x2fv) { uniform_matrix(c, 4, 2); }
IMP(opengl32, glUniformMatrix4x3fv) { uniform_matrix(c, 4, 3); }
IMP(opengl32, glUniformMatrix4fv) { uniform_matrix(c, 4, 4); }

// ---- not done: each says so once ----
IMP(opengl32, glCopyTexSubImage3D) { static int t; if (!t++) gl_not_done("glCopyTexSubImage3D"); RET(0); }
IMP(opengl32, glTexImage3D) { static int t; if (!t++) gl_not_done("glTexImage3D"); RET(0); }
IMP(opengl32, glTexSubImage3D) { static int t; if (!t++) gl_not_done("glTexSubImage3D"); RET(0); }
IMP(opengl32, glCompressedTexImage1D) { static int t; if (!t++) gl_not_done("glCompressedTexImage1D"); RET(0); }
IMP(opengl32, glCompressedTexImage3D) { static int t; if (!t++) gl_not_done("glCompressedTexImage3D"); RET(0); }
IMP(opengl32, glCompressedTexSubImage1D) { static int t; if (!t++) gl_not_done("glCompressedTexSubImage1D"); RET(0); }
IMP(opengl32, glCompressedTexSubImage3D) { static int t; if (!t++) gl_not_done("glCompressedTexSubImage3D"); RET(0); }
IMP(opengl32, glSampleCoverage) { static int t; if (!t++) gl_not_done("glSampleCoverage"); RET(0); }
IMP(opengl32, glFogCoordPointer) { static int t; if (!t++) gl_not_done("glFogCoordPointer"); RET(0); }
IMP(opengl32, glFogCoordd) { static int t; if (!t++) gl_not_done("glFogCoordd"); RET(0); }
IMP(opengl32, glFogCoorddv) { static int t; if (!t++) gl_not_done("glFogCoorddv"); RET(0); }
IMP(opengl32, glFogCoordf) { static int t; if (!t++) gl_not_done("glFogCoordf"); RET(0); }
IMP(opengl32, glFogCoordfv) { static int t; if (!t++) gl_not_done("glFogCoordfv"); RET(0); }
IMP(opengl32, glPointParameterf) { static int t; if (!t++) gl_not_done("glPointParameterf"); RET(0); }
IMP(opengl32, glPointParameterfv) { static int t; if (!t++) gl_not_done("glPointParameterfv"); RET(0); }
IMP(opengl32, glPointParameteri) { static int t; if (!t++) gl_not_done("glPointParameteri"); RET(0); }
IMP(opengl32, glPointParameteriv) { static int t; if (!t++) gl_not_done("glPointParameteriv"); RET(0); }
IMP(opengl32, glSecondaryColorPointer) { static int t; if (!t++) gl_not_done("glSecondaryColorPointer"); RET(0); }
IMP(opengl32, glGetBufferPointerv) { static int t; if (!t++) gl_not_done("glGetBufferPointerv"); RET(0); }
IMP(opengl32, glStencilFuncSeparate) { static int t; if (!t++) gl_not_done("glStencilFuncSeparate"); RET(0); }
IMP(opengl32, glStencilMaskSeparate) { static int t; if (!t++) gl_not_done("glStencilMaskSeparate"); RET(0); }
IMP(opengl32, glStencilOpSeparate) { static int t; if (!t++) gl_not_done("glStencilOpSeparate"); RET(0); }
IMP(opengl32, glMultiTexCoord1d) { static int t; if (!t++) gl_not_done("glMultiTexCoord1d"); RET(0); }
IMP(opengl32, glMultiTexCoord1dv) { static int t; if (!t++) gl_not_done("glMultiTexCoord1dv"); RET(0); }
IMP(opengl32, glMultiTexCoord1i) { static int t; if (!t++) gl_not_done("glMultiTexCoord1i"); RET(0); }
IMP(opengl32, glMultiTexCoord1iv) { static int t; if (!t++) gl_not_done("glMultiTexCoord1iv"); RET(0); }
IMP(opengl32, glMultiTexCoord1s) { static int t; if (!t++) gl_not_done("glMultiTexCoord1s"); RET(0); }
IMP(opengl32, glMultiTexCoord1sv) { static int t; if (!t++) gl_not_done("glMultiTexCoord1sv"); RET(0); }
IMP(opengl32, glMultiTexCoord2d) { static int t; if (!t++) gl_not_done("glMultiTexCoord2d"); RET(0); }
IMP(opengl32, glMultiTexCoord2dv) { static int t; if (!t++) gl_not_done("glMultiTexCoord2dv"); RET(0); }
IMP(opengl32, glMultiTexCoord2i) { static int t; if (!t++) gl_not_done("glMultiTexCoord2i"); RET(0); }
IMP(opengl32, glMultiTexCoord2iv) { static int t; if (!t++) gl_not_done("glMultiTexCoord2iv"); RET(0); }
IMP(opengl32, glMultiTexCoord2s) { static int t; if (!t++) gl_not_done("glMultiTexCoord2s"); RET(0); }
IMP(opengl32, glMultiTexCoord2sv) { static int t; if (!t++) gl_not_done("glMultiTexCoord2sv"); RET(0); }
IMP(opengl32, glMultiTexCoord3d) { static int t; if (!t++) gl_not_done("glMultiTexCoord3d"); RET(0); }
IMP(opengl32, glMultiTexCoord3dv) { static int t; if (!t++) gl_not_done("glMultiTexCoord3dv"); RET(0); }
IMP(opengl32, glMultiTexCoord3i) { static int t; if (!t++) gl_not_done("glMultiTexCoord3i"); RET(0); }
IMP(opengl32, glMultiTexCoord3iv) { static int t; if (!t++) gl_not_done("glMultiTexCoord3iv"); RET(0); }
IMP(opengl32, glMultiTexCoord3s) { static int t; if (!t++) gl_not_done("glMultiTexCoord3s"); RET(0); }
IMP(opengl32, glMultiTexCoord3sv) { static int t; if (!t++) gl_not_done("glMultiTexCoord3sv"); RET(0); }
IMP(opengl32, glMultiTexCoord4d) { static int t; if (!t++) gl_not_done("glMultiTexCoord4d"); RET(0); }
IMP(opengl32, glMultiTexCoord4dv) { static int t; if (!t++) gl_not_done("glMultiTexCoord4dv"); RET(0); }
IMP(opengl32, glMultiTexCoord4i) { static int t; if (!t++) gl_not_done("glMultiTexCoord4i"); RET(0); }
IMP(opengl32, glMultiTexCoord4iv) { static int t; if (!t++) gl_not_done("glMultiTexCoord4iv"); RET(0); }
IMP(opengl32, glMultiTexCoord4s) { static int t; if (!t++) gl_not_done("glMultiTexCoord4s"); RET(0); }
IMP(opengl32, glMultiTexCoord4sv) { static int t; if (!t++) gl_not_done("glMultiTexCoord4sv"); RET(0); }
IMP(opengl32, glSecondaryColor3b) { static int t; if (!t++) gl_not_done("glSecondaryColor3b"); RET(0); }
IMP(opengl32, glSecondaryColor3bv) { static int t; if (!t++) gl_not_done("glSecondaryColor3bv"); RET(0); }
IMP(opengl32, glSecondaryColor3d) { static int t; if (!t++) gl_not_done("glSecondaryColor3d"); RET(0); }
IMP(opengl32, glSecondaryColor3dv) { static int t; if (!t++) gl_not_done("glSecondaryColor3dv"); RET(0); }
IMP(opengl32, glSecondaryColor3f) { static int t; if (!t++) gl_not_done("glSecondaryColor3f"); RET(0); }
IMP(opengl32, glSecondaryColor3fv) { static int t; if (!t++) gl_not_done("glSecondaryColor3fv"); RET(0); }
IMP(opengl32, glSecondaryColor3i) { static int t; if (!t++) gl_not_done("glSecondaryColor3i"); RET(0); }
IMP(opengl32, glSecondaryColor3iv) { static int t; if (!t++) gl_not_done("glSecondaryColor3iv"); RET(0); }
IMP(opengl32, glSecondaryColor3s) { static int t; if (!t++) gl_not_done("glSecondaryColor3s"); RET(0); }
IMP(opengl32, glSecondaryColor3sv) { static int t; if (!t++) gl_not_done("glSecondaryColor3sv"); RET(0); }
IMP(opengl32, glSecondaryColor3ub) { static int t; if (!t++) gl_not_done("glSecondaryColor3ub"); RET(0); }
IMP(opengl32, glSecondaryColor3ubv) { static int t; if (!t++) gl_not_done("glSecondaryColor3ubv"); RET(0); }
IMP(opengl32, glSecondaryColor3ui) { static int t; if (!t++) gl_not_done("glSecondaryColor3ui"); RET(0); }
IMP(opengl32, glSecondaryColor3uiv) { static int t; if (!t++) gl_not_done("glSecondaryColor3uiv"); RET(0); }
IMP(opengl32, glSecondaryColor3us) { static int t; if (!t++) gl_not_done("glSecondaryColor3us"); RET(0); }
IMP(opengl32, glSecondaryColor3usv) { static int t; if (!t++) gl_not_done("glSecondaryColor3usv"); RET(0); }
IMP(opengl32, glWindowPos2d) { static int t; if (!t++) gl_not_done("glWindowPos2d"); RET(0); }
IMP(opengl32, glWindowPos2dv) { static int t; if (!t++) gl_not_done("glWindowPos2dv"); RET(0); }
IMP(opengl32, glWindowPos2f) { static int t; if (!t++) gl_not_done("glWindowPos2f"); RET(0); }
IMP(opengl32, glWindowPos2fv) { static int t; if (!t++) gl_not_done("glWindowPos2fv"); RET(0); }
IMP(opengl32, glWindowPos2i) { static int t; if (!t++) gl_not_done("glWindowPos2i"); RET(0); }
IMP(opengl32, glWindowPos2iv) { static int t; if (!t++) gl_not_done("glWindowPos2iv"); RET(0); }
IMP(opengl32, glWindowPos2s) { static int t; if (!t++) gl_not_done("glWindowPos2s"); RET(0); }
IMP(opengl32, glWindowPos2sv) { static int t; if (!t++) gl_not_done("glWindowPos2sv"); RET(0); }
IMP(opengl32, glWindowPos3d) { static int t; if (!t++) gl_not_done("glWindowPos3d"); RET(0); }
IMP(opengl32, glWindowPos3dv) { static int t; if (!t++) gl_not_done("glWindowPos3dv"); RET(0); }
IMP(opengl32, glWindowPos3f) { static int t; if (!t++) gl_not_done("glWindowPos3f"); RET(0); }
IMP(opengl32, glWindowPos3fv) { static int t; if (!t++) gl_not_done("glWindowPos3fv"); RET(0); }
IMP(opengl32, glWindowPos3i) { static int t; if (!t++) gl_not_done("glWindowPos3i"); RET(0); }
IMP(opengl32, glWindowPos3iv) { static int t; if (!t++) gl_not_done("glWindowPos3iv"); RET(0); }
IMP(opengl32, glWindowPos3s) { static int t; if (!t++) gl_not_done("glWindowPos3s"); RET(0); }
IMP(opengl32, glWindowPos3sv) { static int t; if (!t++) gl_not_done("glWindowPos3sv"); RET(0); }
IMP(opengl32, glVertexAttrib1d) { static int t; if (!t++) gl_not_done("glVertexAttrib1d"); RET(0); }
IMP(opengl32, glVertexAttrib1dv) { static int t; if (!t++) gl_not_done("glVertexAttrib1dv"); RET(0); }
IMP(opengl32, glVertexAttrib1s) { static int t; if (!t++) gl_not_done("glVertexAttrib1s"); RET(0); }
IMP(opengl32, glVertexAttrib1sv) { static int t; if (!t++) gl_not_done("glVertexAttrib1sv"); RET(0); }
IMP(opengl32, glVertexAttrib2d) { static int t; if (!t++) gl_not_done("glVertexAttrib2d"); RET(0); }
IMP(opengl32, glVertexAttrib2dv) { static int t; if (!t++) gl_not_done("glVertexAttrib2dv"); RET(0); }
IMP(opengl32, glVertexAttrib2s) { static int t; if (!t++) gl_not_done("glVertexAttrib2s"); RET(0); }
IMP(opengl32, glVertexAttrib2sv) { static int t; if (!t++) gl_not_done("glVertexAttrib2sv"); RET(0); }
IMP(opengl32, glVertexAttrib3d) { static int t; if (!t++) gl_not_done("glVertexAttrib3d"); RET(0); }
IMP(opengl32, glVertexAttrib3dv) { static int t; if (!t++) gl_not_done("glVertexAttrib3dv"); RET(0); }
IMP(opengl32, glVertexAttrib3s) { static int t; if (!t++) gl_not_done("glVertexAttrib3s"); RET(0); }
IMP(opengl32, glVertexAttrib3sv) { static int t; if (!t++) gl_not_done("glVertexAttrib3sv"); RET(0); }
IMP(opengl32, glVertexAttrib4d) { static int t; if (!t++) gl_not_done("glVertexAttrib4d"); RET(0); }
IMP(opengl32, glVertexAttrib4dv) { static int t; if (!t++) gl_not_done("glVertexAttrib4dv"); RET(0); }
IMP(opengl32, glVertexAttrib4s) { static int t; if (!t++) gl_not_done("glVertexAttrib4s"); RET(0); }
IMP(opengl32, glVertexAttrib4sv) { static int t; if (!t++) gl_not_done("glVertexAttrib4sv"); RET(0); }
IMP(opengl32, glVertexAttrib4Nbv) { static int t; if (!t++) gl_not_done("glVertexAttrib4Nbv"); RET(0); }
IMP(opengl32, glVertexAttrib4Niv) { static int t; if (!t++) gl_not_done("glVertexAttrib4Niv"); RET(0); }
IMP(opengl32, glVertexAttrib4Nsv) { static int t; if (!t++) gl_not_done("glVertexAttrib4Nsv"); RET(0); }
IMP(opengl32, glVertexAttrib4Nuiv) { static int t; if (!t++) gl_not_done("glVertexAttrib4Nuiv"); RET(0); }
IMP(opengl32, glVertexAttrib4Nusv) { static int t; if (!t++) gl_not_done("glVertexAttrib4Nusv"); RET(0); }
IMP(opengl32, glVertexAttrib4bv) { static int t; if (!t++) gl_not_done("glVertexAttrib4bv"); RET(0); }
IMP(opengl32, glVertexAttrib4iv) { static int t; if (!t++) gl_not_done("glVertexAttrib4iv"); RET(0); }
IMP(opengl32, glVertexAttrib4ubv) { static int t; if (!t++) gl_not_done("glVertexAttrib4ubv"); RET(0); }
IMP(opengl32, glVertexAttrib4uiv) { static int t; if (!t++) gl_not_done("glVertexAttrib4uiv"); RET(0); }
IMP(opengl32, glVertexAttrib4usv) { static int t; if (!t++) gl_not_done("glVertexAttrib4usv"); RET(0); }
