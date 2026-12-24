// SPDX-License-Identifier: GPL-2.0-or-later
// OpenGL 1.1's fixed-function pipeline written out as WGSL (gl_ffp.h). Nothing here knows the runtime: the file is
// also compiled natively for tests/gfx/gl-ffp.sh, which validates what it writes with naga.
//
// The formulas are OpenGL's (the OpenGL 1.3 specification: 2.10 coordinate transformations, 3.10 fog, 3.8.13
// texture environments and table 3.22, 4.1.4 the alpha test), written from that description.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "gl_ffp.h"

typedef struct { char *p; size_t n, cap; int full; } Text;
static void put(Text *t, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void put(Text *t, const char *fmt, ...) {
  va_list ap; va_start(ap, fmt);
  int n = vsnprintf(t->p + t->n, t->cap - t->n, fmt, ap);
  va_end(ap);
  if (n < 0 || (size_t)n >= t->cap - t->n) { t->full = 1; t->n = t->cap - 1; } else t->n += (size_t)n;
}
static size_t done(Text *t) { if (t->full) { snprintf(t->p, t->cap, "the text does not fit in %zu bytes", t->cap); return 0; } return t->n; }

static const char uniforms[] =
  "struct U {\n"
  "  view: vec4f, misc: vec4f, fog_color: vec4f, fog: vec4f, env_color: array<vec4f, 2>, clip: vec4f,\n"
  "  mvp: mat4x4f, modelview: mat4x4f, tex: array<mat4x4f, 2>,\n"
  "}\n@group(0) @binding(0) var<uniform> u: U;\n" GL_VARYINGS_WGSL;

size_t gl_vertex_wgsl(char *out, size_t cap) {
  Text t = {out, 0, cap, 0};
  put(&t, "%s", uniforms);
  put(&t, "struct VIn {\n  @location(%d) position: vec4f,\n  @location(%d) color: vec4f,\n  @location(%d) tex0: vec4f,\n  @location(%d) tex1: vec4f,\n}\n",
      GL_LOC_POSITION, GL_LOC_COLOR, GL_LOC_TEX0, GL_LOC_TEX1);
  // (the position column by column, term for term as a translated program with ARB_position_invariant has it,
  // gl_arb.c: the two give the same depth)
  put(&t, "@vertex fn main(v: VIn) -> V {\n"
          "  var o: V;\n"
          "  o.position = u.mvp[0] * v.position.x + u.mvp[1] * v.position.y + u.mvp[2] * v.position.z + u.mvp[3] * v.position.w;\n"
          "  o.color = v.color;\n"
          "  o.tex0 = u.tex[0] * v.tex0;\n"
          "  o.tex1 = u.tex[1] * v.tex1;\n"
          "  o.tex2 = vec4f(0.0, 0.0, 0.0, 1.0);\n  o.tex3 = o.tex2;\n  o.tex4 = o.tex2;\n  o.tex5 = o.tex2;\n  o.tex6 = o.tex2;\n  o.tex7 = o.tex2;\n"
          "  o.eye = u.modelview * v.position;\n"
          GL_POSITION_WGSL("u.view")
          "  return o;\n}\n");
  return done(&t);
}

static const char *const env_names[] = {"modulate", "replace", "decal", "blend", "add", "combine"};
static const char *const combine_names[] = {"replace", "modulate", "add", "add signed", "interpolate", "subtract", "dot3", "dot3 rgba"};
static const char *const base_names[] = {"rgb", "rgba", "alpha"};
void gl_fragment_describe(const GlFragmentKey *k, char *out, size_t cap) {
  Text t = {out, 0, cap, 0};
  for (int i = 0; i < GL_FFP_UNITS; i++) if (k->unit_on[i]) {
    put(&t, "unit %d %s%s %s", i, k->unit_on[i] == GL_UNIT_CUBE ? "cube " : "", k->env[i] < 6 ? env_names[k->env[i]] : "?", k->base[i] < 3 ? base_names[k->base[i]] : "?");
    if (k->env[i] == GL_ENV_COMBINE) put(&t, " (%s, alpha %s)", k->combine[i].mode_rgb < 8 ? combine_names[k->combine[i].mode_rgb] : "?", k->combine[i].mode_a < 6 ? combine_names[k->combine[i].mode_a] : "?");
    put(&t, ", ");
  }
  if (k->alpha_test) put(&t, "alpha test %u, ", k->alpha_test);
  if (k->fog) put(&t, "fog %u, ", k->fog);
  if (k->clip) put(&t, "clip plane, ");
  if (t.n >= 2) out[t.n - 2] = 0; else snprintf(out, cap, "the vertex colour");
}

// GL_ARB_texture_env_combine: an argument (a source through its operand), and a function of three
static void combine_arg(char *out, size_t cap, int unit, int src, int op, int alpha) {
  char s[32];
  if (src == GL_SOURCE_TEXTURE) snprintf(s, sizeof s, "x%d", unit); else if (src == GL_SOURCE_CONSTANT) snprintf(s, sizeof s, "u.env_color[%d]", unit);
  else snprintf(s, sizeof s, "%s", src == GL_SOURCE_PRIMARY ? "v.color" : "c");
  if (alpha) snprintf(out, cap, op == GL_OPERAND_ONE_MINUS_ALPHA ? "(1.0 - %s.a)" : "%s.a", s);
  else snprintf(out, cap, op == GL_OPERAND_COLOR ? "%s.rgb" : op == GL_OPERAND_ONE_MINUS_COLOR ? "(vec3f(1.0) - %s.rgb)" : op == GL_OPERAND_ALPHA ? "vec3f(%s.a)" : "vec3f(1.0 - %s.a)", s);
}
static void combine_fn(char *out, size_t cap, int mode, char a[3][48], int alpha) {
  switch (mode) {
  case GL_COMBINE_REPLACE: snprintf(out, cap, "%s", a[0]); break;
  case GL_COMBINE_MODULATE: snprintf(out, cap, "%s * %s", a[0], a[1]); break;
  case GL_COMBINE_ADD: snprintf(out, cap, "%s + %s", a[0], a[1]); break;
  case GL_COMBINE_ADD_SIGNED: snprintf(out, cap, "%s + %s - 0.5", a[0], a[1]); break;
  case GL_COMBINE_INTERPOLATE: snprintf(out, cap, "mix(%s, %s, %s)", a[1], a[0], a[2]); break;
  case GL_COMBINE_SUBTRACT: snprintf(out, cap, "%s - %s", a[0], a[1]); break;
  default: snprintf(out, cap, alpha ? "0.0" : "vec3f(4.0 * dot(%s - 0.5, %s - 0.5))", a[0], a[1]); break;
  }
}

size_t gl_fragment_wgsl(const GlFragmentKey *k, char *out, size_t cap) {
  for (int i = 0; i < GL_FFP_UNITS; i++) {
    const GlCombine *m = &k->combine[i];
    if (k->unit_on[i] > GL_UNIT_CUBE || (k->unit_on[i] && (k->env[i] > GL_ENV_COMBINE || k->base[i] > GL_BASE_ALPHA))) { snprintf(out, cap, "unit %d: target %u, environment %u, base format %u", i, k->unit_on[i], k->env[i], k->base[i]); return 0; }
    int bad = m->mode_rgb > GL_COMBINE_DOT3_RGBA || m->mode_a > GL_COMBINE_SUBTRACT || m->scale_rgb > 2 || m->scale_a > 2;
    for (int j = 0; j < 3; j++) bad |= m->src_rgb[j] > GL_SOURCE_PREVIOUS || m->src_a[j] > GL_SOURCE_PREVIOUS || m->op_rgb[j] > GL_OPERAND_ONE_MINUS_ALPHA || m->op_a[j] > GL_OPERAND_ONE_MINUS_ALPHA;
    if (bad) { snprintf(out, cap, "unit %d: a combine function out of range", i); return 0; }
  }
  if (k->alpha_test > 8 || k->fog > GL_FOG_EXP2) { snprintf(out, cap, "alpha test %u, fog %u", k->alpha_test, k->fog); return 0; }
  Text t = {out, 0, cap, 0};
  put(&t, "%s", uniforms);
  for (int i = 0; i < GL_FFP_UNITS; i++) if (k->unit_on[i])
    put(&t, "@group(0) @binding(%d) var t%d: texture_%s<f32>;\n@group(0) @binding(%d) var s%d: sampler;\n", 1 + 2 * i, i, k->unit_on[i] == GL_UNIT_CUBE ? "cube" : "2d", 2 + 2 * i, i);
  put(&t, "@fragment fn main(v: V) -> @location(0) vec4f {\n");
  if (k->clip) put(&t, "  if (dot(u.clip, v.eye) < 0.0) { discard; }\n");
  put(&t, "  var c = v.color;\n");
  // a unit's texture: sampled at the coordinates its matrix made (divided by q, as OpenGL does; a cube map by s t r)
  for (int i = 0; i < GL_FFP_UNITS; i++) {
    if (!k->unit_on[i]) continue;
    if (k->unit_on[i] == GL_UNIT_CUBE) put(&t, "  let x%d = textureSample(t%d, s%d, v.tex%d.xyz);\n", i, i, i, i);
    else put(&t, "  let x%d = textureSample(t%d, s%d, v.tex%d.xy / v.tex%d.w);\n", i, i, i, i, i);
    const char *rgb = "c.rgb", *a = "c.a";   // what stays as it was
    char rgb_e[200], a_e[200];
    int has_c = k->base[i] != GL_BASE_ALPHA, has_a = k->base[i] != GL_BASE_RGB;
    switch (k->env[i]) {
    case GL_ENV_COMBINE: {   // the texture as it is stored: a format without alpha has 1 there, one without colour 0
      const GlCombine *m = &k->combine[i]; char arg[3][48], f[160];
      for (int j = 0; j < 3; j++) combine_arg(arg[j], sizeof arg[j], i, m->src_rgb[j], m->op_rgb[j], 0);
      combine_fn(f, sizeof f, m->mode_rgb, arg, 0); snprintf(rgb_e, sizeof rgb_e, "(%s) * %d.0", f, 1 << m->scale_rgb); rgb = rgb_e;
      if (m->mode_rgb == GL_COMBINE_DOT3_RGBA) snprintf(a_e, sizeof a_e, "(%s).r * %d.0", f, 1 << m->scale_a);   // (the dot product is the alpha too, with the alpha's scale)
      else {
        for (int j = 0; j < 3; j++) combine_arg(arg[j], sizeof arg[j], i, m->src_a[j], m->op_a[j], 1);
        combine_fn(f, sizeof f, m->mode_a, arg, 1); snprintf(a_e, sizeof a_e, "(%s) * %d.0", f, 1 << m->scale_a);
      }
      a = a_e;
      break; }
    case GL_ENV_REPLACE:
      if (has_c) { snprintf(rgb_e, sizeof rgb_e, "x%d.rgb", i); rgb = rgb_e; }
      if (has_a) { snprintf(a_e, sizeof a_e, "x%d.a", i); a = a_e; }
      break;
    case GL_ENV_MODULATE:
      if (has_c) { snprintf(rgb_e, sizeof rgb_e, "c.rgb * x%d.rgb", i); rgb = rgb_e; }
      if (has_a) { snprintf(a_e, sizeof a_e, "c.a * x%d.a", i); a = a_e; }
      break;
    case GL_ENV_DECAL:   // an RGB texture replaces the colour; an RGBA one is laid over it by its alpha; alpha stays
      if (k->base[i] == GL_BASE_RGB) { snprintf(rgb_e, sizeof rgb_e, "x%d.rgb", i); rgb = rgb_e; }
      else if (k->base[i] == GL_BASE_RGBA) { snprintf(rgb_e, sizeof rgb_e, "mix(c.rgb, x%d.rgb, x%d.a)", i, i); rgb = rgb_e; }
      break;
    case GL_ENV_BLEND:
      if (has_c) { snprintf(rgb_e, sizeof rgb_e, "mix(c.rgb, u.env_color[%d].rgb, x%d.rgb)", i, i); rgb = rgb_e; }
      if (has_a) { snprintf(a_e, sizeof a_e, "c.a * x%d.a", i); a = a_e; }
      break;
    case GL_ENV_ADD:
      if (has_c) { snprintf(rgb_e, sizeof rgb_e, "c.rgb + x%d.rgb", i); rgb = rgb_e; }
      if (has_a) { snprintf(a_e, sizeof a_e, "c.a * x%d.a", i); a = a_e; }
      break;
    }
    put(&t, "  c = clamp(vec4f(%s, %s), vec4f(0.0), vec4f(1.0));\n", rgb, a);
  }
  if (k->alpha_test) {
    static const char *const pass[9] = {"", "false", "ca < r", "ca == r", "ca <= r", "ca > r", "ca != r", "ca >= r", "true"};
    // the alpha is compared as the colour buffer would hold it, at 8 bits; the reference is too (opengl32.c). Both as
    // whole numbers: a GPU may divide by 255 a little off, and an alpha equal to the reference would not be
    put(&t, "  let r = round(u.misc.x * 255.0);\n  let ca = round(c.a * 255.0);\n");
    put(&t, "  if (!(%s)) { discard; }\n", pass[k->alpha_test]);
  }
  if (k->fog) {
    put(&t, "  let z = abs(v.eye.z / v.eye.w);\n");
    if (k->fog == GL_FOG_LINEAR) put(&t, "  let f = clamp((u.fog.y - z) * u.fog.z, 0.0, 1.0);\n");
    else if (k->fog == GL_FOG_EXP) put(&t, "  let f = clamp(exp(-u.fog.w * z), 0.0, 1.0);\n");
    else put(&t, "  let f = clamp(exp(-(u.fog.w * z) * (u.fog.w * z)), 0.0, 1.0);\n");
    put(&t, "  c = vec4f(mix(u.fog_color.rgb, c.rgb, f), c.a);\n");
  }
  put(&t, "  return c;\n}\n");
  return done(&t);
}
