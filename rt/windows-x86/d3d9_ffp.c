// SPDX-License-Identifier: GPL-2.0-or-later
// Direct3D 9's fixed-function pipeline written out as WGSL (d3d9_ffp.h). Nothing here knows the runtime: the
// file is also compiled natively for tests/gfx/d3d9-ffp.sh, which validates what it writes with naga.
//
// The formulas are Direct3D 9's documented ones ("Mathematics of Lighting", "Fog Formulas", "Point Sprites",
// "Texture Blending" in the DirectX 9 SDK), written from that description. Where the documentation is silent,
// the behaviour follows what Wine's and DXVK's tests of Windows found, noted at each place.
//
// What differs between Direct3D 9 and WebGPU and is settled in the shaders (the rest is in d3d9_gpu.c):
//   - a D3DCOLOR in a vertex is four bytes B G R A: the attribute arrives as (b, g, r, a) and is swizzled once;
//   - pixel centres: Direct3D 9's are at whole numbers, WebGPU's at halves. A position is moved by half a
//     pixel (U.half_pixel), and XYZRHW positions go through U.screen_scale / screen_offset, which include it;
//   - clip space is the same (x, y in -w..w, z in 0..w), and so are the top-left fill rule and the winding;
//   - a point is one pixel in WebGPU: a point list is drawn as instanced quads and sized here;
//   - WebGPU has no alpha test: the fragment stage discards.
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "d3d9_ffp.h"

typedef struct { char *p; size_t n, cap; int full; } Text;
static void put(Text *t, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void put(Text *t, const char *fmt, ...) {
  va_list ap; va_start(ap, fmt);
  int n = vsnprintf(t->p + t->n, t->cap - t->n, fmt, ap);
  va_end(ap);
  if (n < 0 || (size_t)n >= t->cap - t->n) { t->full = 1; t->n = t->cap - 1; } else t->n += (size_t)n;
}
static size_t refuse(char *out, size_t cap, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static size_t refuse(char *out, size_t cap, const char *fmt, ...) {
  va_list ap; va_start(ap, fmt); vsnprintf(out, cap, fmt, ap); va_end(ap);
  return 0;
}

// The uniform block as the shaders declare it: FfpUniforms and FfpLight, member for member. A stage that reads
// no lights leaves the array out (the block it is given may be longer than it declares).
static void put_uniforms(Text *t, unsigned lights, int more_matrices) {
  if (lights) put(t, "struct Light { diffuse: vec4f, specular: vec4f, ambient: vec4f, position: vec4f, direction: vec4f, attenuation: vec4f, spot: vec4f }\n");
  put(t, "struct U {\n"
         "  world_view: array<mat4x4f, 4>, normal: array<mat4x4f, 4>, projection: mat4x4f, tex_matrix: mat4x4f,\n"
         "  screen_scale: vec4f, screen_offset: vec4f, half_pixel: vec4f,\n"
         "  material_diffuse: vec4f, material_ambient: vec4f, material_specular: vec4f, material_emissive: vec4f,\n"
         "  ambient: vec4f, fog_color: vec4f, fog: vec4f, point: vec4f, point_scale: vec4f, misc: vec4f, factor: vec4f,\n");
  if (lights) put(t, "  lights: array<Light, %u>,\n", lights);
  if (more_matrices) put(t, "  tex_more: array<mat4x4f, %d>,\n", FFP_MORE);
  put(t, "}\n@group(0) @binding(0) var<uniform> u: U;\n");
}
_Static_assert(sizeof(FfpLight) == 112 && offsetof(FfpUniforms, projection) == 512 && offsetof(FfpUniforms, screen_scale) == 640 &&
               offsetof(FfpUniforms, lights) == 864 && sizeof(FfpUniforms) == 864 + 8 * 112, "FfpUniforms is the WGSL block");
// What both stages agree on between them
static const char varyings[] = "  @location(0) diffuse: vec4f,\n  @location(1) specular: vec4f,\n  @location(2) tex: vec4f,\n  @location(3) fog: f32,\n";
static const char varyings_flat[] = "  @location(0) @interpolate(flat, first) diffuse: vec4f,\n  @location(1) @interpolate(flat, first) specular: vec4f,\n  @location(2) tex: vec4f,\n  @location(3) fog: f32,\n";

// a stage past the first adds its texture coordinates (locations 4 to 6, d3d9_sm.h's for the same coordinates)
static void put_more_varyings(Text *t, unsigned stages) { for (unsigned i = 1; i < FFP_STAGES; i++) if (stages & (1u << i)) put(t, "  @location(%u) tex%u: vec4f,\n", 3 + i, i); }

// ---- the vertex stage ----
int ffp_vertex_more_matrices(const FfpVertexKey *k) { for (int i = 0; i < FFP_MORE; i++) if (k->more[i].on && k->more[i].tex_transform) return 1; return 0; }
// A stage's coordinates into `tc`: the vertex's (`in`, of `n` components) or generated, then through its matrix
static void put_coordinates(Text *t, const char *tc, const char *in, unsigned n, unsigned gen, unsigned transform, const char *matrix) {
  if (gen == FFP_TEXGEN_NORMAL) put(t, "  var %s = vec4f(n, 1.0);\n", tc);
  else if (gen == FFP_TEXGEN_POSITION) put(t, "  var %s = vec4f(eye.xyz, 1.0);\n", tc);
  else if (gen == FFP_TEXGEN_REFLECTION) put(t, "  var %s = vec4f(reflect(normalize(eye.xyz), n), 1.0);\n", tc);
  else if (!n) put(t, "  var %s = vec4f(0.0, 0.0, 0.0, 1.0);\n", tc);
  else {
    // A texture matrix sees coordinates padded with a 1 right after the last one the vertex gives, then zeros
    static const char *const plain[5] = {"", ", 0.0, 0.0, 1.0)", ", 0.0, 1.0)", ", 1.0)", ""}, *const padded[5] = {"", ", 1.0, 0.0, 0.0)", ", 1.0, 0.0)", ", 1.0)", ""};
    put(t, "  var %s = %s%s%s;\n", tc, n == 4 ? "" : "vec4f(", in, (transform ? padded : plain)[n]);
  }
  if (transform) put(t, "  %s = %s * %s;\n", tc, matrix, tc);
}
static const char *const float_types[5] = {"", "f32", "vec2f", "vec3f", "vec4f"};
static const char *source(unsigned s, const char *material) { return s == FFP_SOURCE_DIFFUSE ? "vd" : s == FFP_SOURCE_SPECULAR ? "vs" : material; }
size_t ffp_vertex_wgsl(const FfpVertexKey *k, char *out, size_t cap) {
  if (k->weights > 3 || k->matrices < 1 || k->matrices > 4) return refuse(out, cap, "vertex blending with %u weights and %u matrices", k->weights, k->matrices);
  if (k->tex > 4 || k->lights > 8 || k->fog > FFP_FOG_LINEAR || k->tex_gen > FFP_TEXGEN_REFLECTION || k->tex_transform > 4) return refuse(out, cap, "a vertex key out of range");
  if (k->diffuse_source > 2 || k->ambient_source > 2 || k->specular_source > 2 || k->emissive_source > 2) return refuse(out, cap, "a material source out of range");
  unsigned more = 0;
  for (unsigned i = 0; i < FFP_MORE; i++) if (k->more[i].on) {
    if (k->more[i].tex > 4 || k->more[i].tex_gen > FFP_TEXGEN_REFLECTION || k->more[i].tex_transform > 4) return refuse(out, cap, "a vertex key out of range");
    more |= 2u << i;
  }
  int lit = k->lighting && !k->pretransformed;
  unsigned lights = lit ? k->lights : 0;
  Text t = {out, 0, cap, 0};
  put_uniforms(&t, lights, ffp_vertex_more_matrices(k));
  put(&t, "struct VIn {\n  @location(%d) position: %s,\n", FFP_LOC_POSITION, k->pretransformed ? "vec4f" : "vec3f");
  if (k->weights) put(&t, "  @location(%d) weights: %s,\n", FFP_LOC_WEIGHTS, float_types[k->weights]);
  if (k->normal) put(&t, "  @location(%d) normal: vec3f,\n", FFP_LOC_NORMAL);
  if (k->psize) put(&t, "  @location(%d) psize: f32,\n", FFP_LOC_PSIZE);
  if (k->diffuse) put(&t, "  @location(%d) diffuse: vec4f,\n", FFP_LOC_DIFFUSE);
  if (k->specular) put(&t, "  @location(%d) specular: vec4f,\n", FFP_LOC_SPECULAR);
  if (k->tex) put(&t, "  @location(%d) tex: %s,\n", FFP_LOC_TEX, float_types[k->tex]);
  for (unsigned i = 0; i < FFP_MORE; i++) if (k->more[i].on && k->more[i].tex) put(&t, "  @location(%u) tex%u: %s,\n", FFP_LOC_TEX_MORE + i, i + 1, float_types[k->more[i].tex]);
  put(&t, "}\nstruct VOut {\n  @builtin(position) position: vec4f,\n%s", k->flat ? varyings_flat : varyings);
  put_more_varyings(&t, more); put(&t, "}\n");
  put(&t, "@vertex fn main(v: VIn%s) -> VOut {\n  var o: VOut;\n", k->point ? ", @builtin(vertex_index) corner: u32" : "");
  // the vertex's own colours: D3DCOLOR is B G R A in memory; a vertex without them is white, with no specular
  put(&t, "  let vd = %s;\n  let vs = %s;\n", k->diffuse ? "v.diffuse.zyxw" : "vec4f(1.0)", k->specular ? "v.specular.zyxw" : "vec4f(0.0)");
  if (k->pretransformed) {
    // Already in screen space: x, y in pixels of the target, z the depth, w = 1 / (the w it was divided by).
    // An rhw of 0 counts as 1.
    put(&t, "  let rhw = select(1.0, v.position.w, v.position.w != 0.0);\n"
            "  let w = 1.0 / rhw;\n"
            "  let clip = vec4f((v.position.xyz * u.screen_scale.xyz + u.screen_offset.xyz) * w, w);\n"
            "  let eye = vec4f(0.0, 0.0, 0.0, 1.0);\n  let n = vec3f(0.0);\n");
  } else {
    put(&t, "  let p = vec4f(v.position, 1.0);\n");
    if (k->matrices == 1) {
      put(&t, "  let eye = u.world_view[0] * p;\n");
      if (k->normal) put(&t, "  var n = (u.normal[0] * vec4f(v.normal, 0.0)).xyz;\n");
    } else {
      // Vertex blending: matrix i weighs by weight i of the vertex, the last by what is left of 1
      static const char *const comp[3] = {"x", "y", "z"};
      char last[96] = "1.0";
      for (unsigned i = 0; i + 1 < k->matrices; i++) {
        if (i < k->weights) put(&t, "  let b%u = v.weights%s%s;\n", i, k->weights > 1 ? "." : "", k->weights > 1 ? comp[i] : "");
        else put(&t, "  let b%u = 0.0;\n", i);
        snprintf(last + strlen(last), sizeof last - strlen(last), " - b%u", i);
      }
      put(&t, "  let b%u = %s;\n", k->matrices - 1, last);
      put(&t, "  let eye = ");
      for (unsigned i = 0; i < k->matrices; i++) put(&t, "%s(u.world_view[%u] * p) * b%u", i ? " + " : "", i, i);
      put(&t, ";\n");
      if (k->normal) {
        put(&t, "  var n = ");
        for (unsigned i = 0; i < k->matrices; i++) put(&t, "%s(u.normal[%u] * vec4f(v.normal, 0.0)).xyz * b%u", i ? " + " : "", i, i);
        put(&t, ";\n");
      }
    }
    if (!k->normal) put(&t, "  var n = vec3f(0.0);\n");
    else if (k->normalize) put(&t, "  n = normalize(n);\n");
    // the half pixel between Direct3D 9's pixel centres and WebGPU's
    put(&t, "  let c0 = u.projection * eye;\n  let clip = vec4f(c0.xy + u.half_pixel.xy * c0.w, c0.zw);\n");
  }
  if (lit) {
    // For each light: the direction to it, its attenuation (0 past its range; a spot's cone), then
    //   diffuse  = emissive + ambient colour * (global ambient + sum of light ambient) + diffuse colour * sum of (N.L * light diffuse)
    //   specular = specular colour * sum of ((N.H) ^ power * light specular)
    // with each colour the material's or one of the vertex's (the sources), and the diffuse colour's alpha.
    put(&t, "  var dsum = vec3f(0.0);\n  var asum = vec3f(0.0);\n  var ssum = vec3f(0.0);\n");
    if (k->specular_on) put(&t, "  let to_eye = %s;\n", k->local_viewer ? "normalize(-eye.xyz)" : "vec3f(0.0, 0.0, -1.0)");
    if (lights) {
      put(&t, "  for (var i = 0u; i < %uu; i++) {\n"
              "    let l = u.lights[i];\n"
              "    var dir = -l.direction.xyz;\n"
              "    var att = 1.0;\n"
              "    if (l.position.w != 3.0) {\n"
              "      let d = l.position.xyz - eye.xyz;\n"
              "      let dist = length(d);\n"
              "      dir = d / max(dist, 1e-20);\n"
              "      att = 0.0;\n"
              "      if (dist <= l.direction.w) { att = 1.0 / max(l.attenuation.x + l.attenuation.y * dist + l.attenuation.z * dist * dist, 1e-20); }\n"
              "      if (l.position.w == 2.0) {\n"
              "        let rho = dot(-dir, l.direction.xyz);\n"
              "        if (rho <= l.spot.y) { att = 0.0; }\n"
              "        else if (rho <= l.spot.x) { att = att * pow(max((rho - l.spot.y) / max(l.spot.x - l.spot.y, 1e-20), 0.0), l.attenuation.w); }\n"
              "      }\n"
              "    }\n"
              "    let nl = max(dot(n, dir), 0.0);\n"
              "    dsum += l.diffuse.rgb * (nl * att);\n"
              "    asum += l.ambient.rgb * att;\n", lights);
      if (k->specular_on) put(&t, "    if (nl > 0.0) { ssum += l.specular.rgb * (pow(max(dot(n, normalize(dir + to_eye)), 0.0), u.misc.y) * att); }\n");
      put(&t, "  }\n");
    }
    const char *dc = source(k->diffuse_source, "u.material_diffuse");
    put(&t, "  o.diffuse = clamp(vec4f(%s.rgb + %s.rgb * (u.ambient.rgb + asum) + %s.rgb * dsum, %s.a), vec4f(0.0), vec4f(1.0));\n",
        source(k->emissive_source, "u.material_emissive"), source(k->ambient_source, "u.material_ambient"), dc, dc);
    if (k->specular_on) put(&t, "  o.specular = clamp(vec4f(%s.rgb * ssum, 0.0), vec4f(0.0), vec4f(1.0));\n", source(k->specular_source, "u.material_specular"));
    else put(&t, "  o.specular = vec4f(0.0);\n");
  } else put(&t, "  o.diffuse = vd;\n  o.specular = vs;\n");
  // Vertex fog: 1 is no fog. Pretransformed vertices bring their own factor in the specular colour's alpha
  // (none without one).
  if (!k->fog) put(&t, "  o.fog = 1.0;\n");
  else if (k->pretransformed) put(&t, "  o.fog = %s;\n", k->specular ? "vs.a" : "1.0");
  else {
    put(&t, "  let fog_d = %s;\n", k->range_fog ? "length(eye.xyz)" : "abs(eye.z)");
    if (k->fog == FFP_FOG_LINEAR) put(&t, "  o.fog = clamp((u.fog.y - fog_d) * u.fog.z, 0.0, 1.0);\n");
    else if (k->fog == FFP_FOG_EXP) put(&t, "  o.fog = clamp(exp(-u.fog.w * fog_d), 0.0, 1.0);\n");
    else put(&t, "  o.fog = clamp(exp(-(u.fog.w * fog_d) * (u.fog.w * fog_d)), 0.0, 1.0);\n");
  }
  // Texture coordinates of stage 0
  put_coordinates(&t, "tc", "v.tex", k->tex, k->tex_gen, k->tex_transform, "u.tex_matrix");
  if (k->point) {
    // A point as a quad: four vertices of a strip for each point, `corner` 0 to 3. Its side in pixels is the
    // vertex's size or D3DRS_POINTSIZE; with scaling, times the viewport's height over the distance term.
    put(&t, "  let cq = vec2f(f32(corner & 1u), f32((corner >> 1u) & 1u));\n  var size = %s;\n", k->psize ? "v.psize" : "u.point.x");
    if (k->point_scale && !k->pretransformed)
      put(&t, "  let pd = length(eye.xyz);\n  size = u.point.w * size * sqrt(1.0 / max(u.point_scale.x + u.point_scale.y * pd + u.point_scale.z * pd * pd, 1e-20));\n");
    put(&t, "  size = clamp(size, u.point.y, u.point.z);\n"
            "  o.position = vec4f(clip.xy + (cq - vec2f(0.5)) * (2.0 * size * clip.w) * u.half_pixel.xy, clip.zw);\n");
    if (k->point_sprite) put(&t, "  tc = vec4f(cq, 0.0, 1.0);\n");
  } else put(&t, "  o.position = clip;\n");
  for (unsigned i = 1; i < FFP_STAGES; i++) if (more & (1u << i)) {   // (each stage's own: a point sprite's are every stage's)
    const FfpVertexMore *m = &k->more[i - 1]; char tc[16], in[20], matrix[32];
    snprintf(tc, sizeof tc, "tc%u", i); snprintf(in, sizeof in, "v.tex%u", i); snprintf(matrix, sizeof matrix, "u.tex_more[%u]", i - 1);
    if (k->point_sprite) put(&t, "  let %s = tc;\n", tc); else put_coordinates(&t, tc, in, m->tex, m->tex_gen, m->tex_transform, matrix);
    put(&t, "  o.tex%u = %s;\n", i, tc);
  }
  put(&t, "  o.tex = tc;\n  return o;\n}\n");
  if (t.full) return refuse(out, cap, "the vertex shader does not fit %zu bytes", cap);
  return t.n;
}

// ---- the fragment stage ----
enum { TOP_DISABLE = 1, TOP_SELECTARG1, TOP_SELECTARG2, TOP_MODULATE, TOP_MODULATE2X, TOP_MODULATE4X, TOP_ADD, TOP_ADDSIGNED, TOP_ADDSIGNED2X, TOP_SUBTRACT,
       TOP_ADDSMOOTH, TOP_BLENDDIFFUSEALPHA, TOP_BLENDTEXTUREALPHA, TOP_BLENDFACTORALPHA, TOP_BLENDTEXTUREALPHAPM, TOP_BLENDCURRENTALPHA,
       TOP_MULTIPLYADD = 25, TOP_LERP };
enum { TA_DIFFUSE = 0, TA_CURRENT, TA_TEXTURE, TA_TFACTOR, TA_SPECULAR, TA_SELECTMASK = 0xF, TA_COMPLEMENT = 0x10, TA_ALPHAREPLICATE = 0x20 };
static int op_known(unsigned op) { return (op >= TOP_DISABLE && op <= TOP_BLENDCURRENTALPHA && op != TOP_BLENDTEXTUREALPHAPM) || op == TOP_MULTIPLYADD || op == TOP_LERP; }
int ffp_op_uses0(unsigned op) { return op == TOP_MULTIPLYADD || op == TOP_LERP; }
static int op_uses1(unsigned op) { return op != TOP_DISABLE && op != TOP_SELECTARG2; }
static int op_uses2(unsigned op) { return op != TOP_DISABLE && op != TOP_SELECTARG1; }
// Does this operation read the stage's texture?
static int op_reads_texture(unsigned op, unsigned a0, unsigned a1, unsigned a2) {
  if (op == TOP_DISABLE) return 0;
  return (ffp_op_uses0(op) && (a0 & TA_SELECTMASK) == TA_TEXTURE) || (op_uses1(op) && (a1 & TA_SELECTMASK) == TA_TEXTURE) || (op_uses2(op) && (a2 & TA_SELECTMASK) == TA_TEXTURE) || op == TOP_BLENDTEXTUREALPHA;
}
int ffp_fragment_samples_more(const FfpFragmentMore *k) {
  if (!k->texture || k->color_op <= TOP_DISABLE) return 0;
  return op_reads_texture(k->color_op, k->color_arg0, k->color_arg1, k->color_arg2) || op_reads_texture(k->alpha_op, k->alpha_arg0, k->alpha_arg1, k->alpha_arg2);
}
int ffp_fragment_samples(const FfpFragmentKey *k) {
  if (!k->texture || k->color_op == TOP_DISABLE) return 0;
  return op_reads_texture(k->color_op, k->color_arg0, k->color_arg1, k->color_arg2) || op_reads_texture(k->alpha_op, k->alpha_arg0, k->alpha_arg1, k->alpha_arg2);
}
// An argument as an expression: a vec3f for colour, an f32 for alpha. "Current" is what the stage before gave (`cur`),
// stage 0's the diffuse colour; `texel` is the stage's own.
static int arg(char *e, size_t cap, unsigned a, int alpha, const char *cur, const char *texel) {
  const char *base;
  switch (a & TA_SELECTMASK) {
  case TA_DIFFUSE: base = "f.diffuse"; break;
  case TA_CURRENT: base = cur; break;
  case TA_TEXTURE: base = texel; break;
  case TA_TFACTOR: base = "u.factor"; break;
  case TA_SPECULAR: base = "f.specular"; break;
  default: return 0;
  }
  if (a & ~(unsigned)(TA_SELECTMASK | TA_COMPLEMENT | TA_ALPHAREPLICATE)) return 0;
  const char *open = (a & TA_COMPLEMENT) ? (alpha ? "(1.0 - " : "(vec3f(1.0) - ") : "", *close = (a & TA_COMPLEMENT) ? ")" : "";
  if (alpha) snprintf(e, cap, "%s%s.a%s", open, base, close);
  else if (a & TA_ALPHAREPLICATE) snprintf(e, cap, "%svec3f(%s.a)%s", open, base, close);
  else snprintf(e, cap, "%s%s.rgb%s", open, base, close);
  return 1;
}
// One operation over its two arguments (three: a0, which Direct3D adds or blends by), as an expression
static int operation(char *e, size_t cap, unsigned op, unsigned a0, unsigned a1, unsigned a2, int alpha, const char *cur, const char *texel) {
  char x[64] = "", y[64] = "", z[64] = "";
  if (ffp_op_uses0(op) && !arg(z, sizeof z, a0, alpha, cur, texel)) return 0;
  if (op_uses1(op) && !arg(x, sizeof x, a1, alpha, cur, texel)) return 0;
  if (op_uses2(op) && !arg(y, sizeof y, a2, alpha, cur, texel)) return 0;
  const char *half = alpha ? "0.5" : "vec3f(0.5)";
  switch (op) {
  case TOP_SELECTARG1: snprintf(e, cap, "%s", x); break;
  case TOP_SELECTARG2: snprintf(e, cap, "%s", y); break;
  case TOP_MODULATE: snprintf(e, cap, "%s * %s", x, y); break;
  case TOP_MODULATE2X: snprintf(e, cap, "%s * %s * 2.0", x, y); break;
  case TOP_MODULATE4X: snprintf(e, cap, "%s * %s * 4.0", x, y); break;
  case TOP_ADD: snprintf(e, cap, "%s + %s", x, y); break;
  case TOP_ADDSIGNED: snprintf(e, cap, "%s + %s - %s", x, y, half); break;
  case TOP_ADDSIGNED2X: snprintf(e, cap, "(%s + %s - %s) * 2.0", x, y, half); break;
  case TOP_SUBTRACT: snprintf(e, cap, "%s - %s", x, y); break;
  case TOP_ADDSMOOTH: snprintf(e, cap, "%s + %s - %s * %s", x, y, x, y); break;
  case TOP_MULTIPLYADD: snprintf(e, cap, "%s + %s * %s", z, x, y); break;
  case TOP_LERP: snprintf(e, cap, "mix(%s, %s, %s)", y, x, z); break;
  case TOP_BLENDDIFFUSEALPHA: snprintf(e, cap, "mix(%s, %s, f.diffuse.a)", y, x); break;
  case TOP_BLENDCURRENTALPHA: snprintf(e, cap, "mix(%s, %s, %s.a)", y, x, cur); break;
  case TOP_BLENDTEXTUREALPHA: snprintf(e, cap, "mix(%s, %s, %s.a)", y, x, texel); break;
  case TOP_BLENDFACTORALPHA: snprintf(e, cap, "mix(%s, %s, u.factor.a)", y, x); break;
  default: return 0;
  }
  return 1;
}
// "Fog Formulas", at each pixel: w is the depth in front of the eye (WGSL hands over 1 / w), z the depth buffer's
int ffp_table_fog(char *out, size_t cap, unsigned mode, const char *frag, const char *u) {
  char d[40]; unsigned formula = mode & 0xF;
  if (!(mode & FFP_FOG_TABLE) || (mode & ~0x3Fu) || formula < FFP_FOG_EXP || formula > FFP_FOG_LINEAR) return 0;
  snprintf(d, sizeof d, mode & FFP_FOG_TABLE_W ? "1.0 / %s.w" : "%s.z", frag);
  if (formula == FFP_FOG_LINEAR) snprintf(out, cap, "clamp((%s.y - %s) * %s.z, 0.0, 1.0)", u, d, u);
  else if (formula == FFP_FOG_EXP) snprintf(out, cap, "clamp(exp(-%s.w * (%s)), 0.0, 1.0)", u, d);
  else snprintf(out, cap, "clamp(exp(-pow(%s.w * (%s), 2.0)), 0.0, 1.0)", u, d);
  return 1;
}
// The fragment stage takes what it reads only: WebGPU lets it leave out what the vertex stage gives, and what it takes is
// worked out for every triangle and pixel, read or not, by a renderer that does not look (SwiftShader). The first
// member stays, as a structure has one
static size_t without_unread(char *text, size_t n) {
  static const char *const members[3] = {"specular", "tex", "fog"};
  char *body = strstr(text, "@fragment fn main");
  for (int i = 0; body && i < 3; i++) {
    char use[16], decl[16]; snprintf(use, sizeof use, "f.%s", members[i]); snprintf(decl, sizeof decl, " %s: ", members[i]);
    size_t l = strlen(use); const char *p = body; int read = 0;
    while (!read && (p = strstr(p, use))) { p += l; read = !isalnum((unsigned char)*p); }
    char *from = read ? 0 : strstr(strstr(text, "struct FIn {"), decl); if (!from || from > body) continue;
    while (from[-1] != '\n') from--;
    char *to = strchr(from, '\n') + 1; size_t cut = (size_t)(to - from);
    memmove(from, to, n - (size_t)(to - text) + 1); n -= cut; body -= cut;
  }
  return n;
}
// A stage past the first as two expressions, of the colour before it (`cur`) and its own texel. Without a texture, an
// operation that reads it hands on the colour before it; a disabled alpha operation does the same. 0: an operation or
// an argument the generator does not have
static int more_expressions(const FfpFragmentMore *m, char *color, char *alpha, size_t cap, const char *cur, const char *texel) {
  unsigned c0 = m->color_arg0, a0 = m->alpha_arg0, mc = m->color_op, c1 = m->color_arg1, c2 = m->color_arg2, ma = m->alpha_op, a1 = m->alpha_arg1, a2 = m->alpha_arg2;
  if (!op_known(mc) || !op_known(ma)) return 0;
  if (!m->texture && op_reads_texture(mc, c0, c1, c2)) { mc = TOP_SELECTARG1; c1 = TA_CURRENT; }
  if (ma == TOP_DISABLE || (!m->texture && op_reads_texture(ma, a0, a1, a2))) { ma = TOP_SELECTARG1; a1 = TA_CURRENT; }
  return operation(color, cap, mc, c0, c1, c2, 0, cur, texel) && operation(alpha, cap, ma, a0, a1, a2, 1, cur, texel);
}
int ffp_more_covered(const FfpFragmentMore *m) { char color[256], alpha[256]; return more_expressions(m, color, alpha, sizeof color, "c", "t"); }
size_t ffp_fragment_wgsl(const FfpFragmentKey *k, char *out, size_t cap) {
  if (k->texture != FFP_TEXTURE_NONE && k->texture != FFP_TEXTURE_2D && k->texture != FFP_TEXTURE_3D) return refuse(out, cap, "a texture of kind %u", k->texture);
  if (k->alpha_test > 8 || k->projected > 4 || k->projected == 1) return refuse(out, cap, "a fragment key out of range");
  unsigned ca0 = k->color_arg0, aa0 = k->alpha_arg0, cop = k->color_op, ca1 = k->color_arg1, ca2 = k->color_arg2, aop = k->alpha_op, aa1 = k->alpha_arg1, aa2 = k->alpha_arg2;
  // (a disabled colour operation turns the stage off, and its alpha operation is not read: the runtime's key for it
  // leaves that 0, d3d9_gpu.c fragment_key. "To disable texture mapping, set this as the color operation for the
  // first texture stage": D3DTEXTUREOP)
  if (!op_known(cop) || (cop != TOP_DISABLE && !op_known(aop))) return refuse(out, cap, "texture operation %u / %u", cop, aop);
  int samples = ffp_fragment_samples(k);
  // Without a texture, an operation that reads it hands on the colour before it. A disabled alpha operation
  // does the same; a disabled colour operation turns the whole stage off.
  if (!k->texture && op_reads_texture(cop, ca0, ca1, ca2)) { cop = TOP_SELECTARG1; ca1 = TA_CURRENT; }
  if (aop == TOP_DISABLE || (!k->texture && op_reads_texture(aop, aa0, aa1, aa2))) { aop = TOP_SELECTARG1; aa1 = TA_CURRENT; }
  char color[256], alpha[256];
  if (cop == TOP_DISABLE) { snprintf(color, sizeof color, "f.diffuse.rgb"); snprintf(alpha, sizeof alpha, "f.diffuse.a"); }
  else if (!operation(color, sizeof color, cop, ca0, ca1, ca2, 0, "f.diffuse", "texel") || !operation(alpha, sizeof alpha, aop, aa0, aa1, aa2, 1, "f.diffuse", "texel"))
    return refuse(out, cap, "texture stage arguments 0x%x 0x%x / 0x%x 0x%x", ca1, ca2, aa1, aa2);
  Text t = {out, 0, cap, 0};
  unsigned read = 0, stages = 1;   // the stages past the first that read a texture; how many stages there are
  if (k->color_op != TOP_DISABLE) while (stages < FFP_STAGES && k->more[stages - 1].color_op > TOP_DISABLE) {
    const FfpFragmentMore *m = &k->more[stages - 1];
    if (!op_known(m->color_op) || !op_known(m->alpha_op)) return refuse(out, cap, "texture operation %u / %u at stage %u", m->color_op, m->alpha_op, stages);
    if ((m->texture != FFP_TEXTURE_NONE && m->texture != FFP_TEXTURE_2D && m->texture != FFP_TEXTURE_3D) || m->projected > 4 || m->projected == 1) return refuse(out, cap, "stage %u of a fragment key out of range", stages);
    if (ffp_fragment_samples_more(m)) read |= 1u << stages;
    stages++;
  }
  if (k->app_vertex) put(&t, "struct U { half_pixel: vec4f, fog_color: vec4f, misc: vec4f, point: vec4f, factor: vec4f }\n@group(0) @binding(0) var<uniform> u: U;\n");
  else put_uniforms(&t, 0, 0);
  for (unsigned i = 1; i < FFP_STAGES; i++) if (read & (1u << i))
    put(&t, "@group(0) @binding(%u) var t%u: %s;\n@group(0) @binding(%u) var s%u: sampler;\n", 1 + 2 * i, i, k->more[i - 1].texture == FFP_TEXTURE_3D ? "texture_3d<f32>" : "texture_2d<f32>", 2 + 2 * i, i);
  if (samples) put(&t, "@group(0) @binding(1) var t: %s;\n@group(0) @binding(2) var s: sampler;\n", k->texture == FFP_TEXTURE_3D ? "texture_3d<f32>" : "texture_2d<f32>");
  put(&t, "struct FIn {\n%s", k->flat ? varyings_flat : varyings); put_more_varyings(&t, read);
  put(&t, "}\n@fragment fn main(f: FIn%s) -> @location(0) vec4f {\n", k->fog > 1 ? ", @builtin(position) frag: vec4f" : "");
  static const char *const comp[5] = {"", "", "y", "z", "w"};
  if (samples) {
    char div[32] = "";
    if (k->projected) snprintf(div, sizeof div, " / f.tex.%s", comp[k->projected]);
    put(&t, "  var texel = textureSample(t, s, f.tex.%s%s);\n", k->texture == FFP_TEXTURE_3D ? "xyz" : "xy", div);
    if (k->texture_opaque) put(&t, "  texel.a = 1.0;\n");
  }
  put(&t, "  var color = clamp(%s, vec3f(0.0), vec3f(1.0));\n  let alpha = clamp(%s, 0.0, 1.0);\n", color, alpha);
  // The stages past the first, each on what the one before gave
  const char *last = "alpha";
  if (stages > 1) put(&t, "  let c0 = vec4f(color, alpha);\n");
  for (unsigned i = 1; i < stages; i++) {
    const FfpFragmentMore *m = &k->more[i - 1]; char cur[16], texel[20];
    snprintf(cur, sizeof cur, "c%u", i - 1); snprintf(texel, sizeof texel, "texel%u", i);
    if (!more_expressions(m, color, alpha, sizeof color, cur, texel))
      return refuse(out, cap, "texture stage %u arguments 0x%x 0x%x / 0x%x 0x%x", i, m->color_arg1, m->color_arg2, m->alpha_arg1, m->alpha_arg2);
    if (read & (1u << i)) {
      char div[32] = ""; if (m->projected) snprintf(div, sizeof div, " / f.tex%u.%s", i, comp[m->projected]);
      put(&t, "  var texel%u = textureSample(t%u, s%u, f.tex%u.%s%s);\n", i, i, i, i, m->texture == FFP_TEXTURE_3D ? "xyz" : "xy", div);
      if (m->texture_opaque) put(&t, "  texel%u.a = 1.0;\n", i);
    }
    put(&t, "  let c%u = clamp(vec4f(%s, %s), vec4f(0.0), vec4f(1.0));\n", i, color, alpha);
  }
  if (stages > 1) { put(&t, "  let last = c%u;\n  color = last.rgb;\n", stages - 1); last = "last.a"; }
  if (k->alpha_test) {
    // The comparison is between 8-bit values, as the reference is
    static const char *const cmp[9] = {"", "false", "a8 < u.misc.x", "a8 == u.misc.x", "a8 <= u.misc.x", "a8 > u.misc.x", "a8 != u.misc.x", "a8 >= u.misc.x", "true"};
    put(&t, "  let a8 = floor(%s * 255.0 + 0.5);\n  if (!(%s)) { discard; }\n", last, cmp[k->alpha_test]);
  }
  if (k->specular_add) put(&t, "  color = min(color + f.specular.rgb, vec3f(1.0));\n");
  if (k->fog) {
    char table[200];
    if (k->fog == 1) put(&t, "  color = mix(u.fog_color.rgb, color, f.fog);\n");
    else if (ffp_table_fog(table, sizeof table, k->fog, "frag", k->app_vertex ? "u.misc" : "u.fog")) put(&t, "  color = mix(u.fog_color.rgb, color, %s);\n", table);
    else return refuse(out, cap, "fog 0x%x of a fragment key", k->fog);
  }
  put(&t, "  return vec4f(color, %s);\n}\n", last);
  if (t.full) return refuse(out, cap, "the fragment shader does not fit %zu bytes", cap);
  return without_unread(out, t.n);
}

// ---- keys as text ----
void ffp_key_hex(const void *key, size_t bytes, char *out) {
  for (size_t i = 0; i < bytes; i++) snprintf(out + 2 * i, 3, "%02x", ((const uint8_t *)key)[i]);
  out[2 * bytes] = 0;
}
int ffp_key_parse(const char *hex, void *key, size_t bytes) {
  if (strlen(hex) != 2 * bytes) return 0;
  for (size_t i = 0; i < bytes; i++) { unsigned v; if (sscanf(hex + 2 * i, "%2x", &v) != 1) return 0; ((uint8_t *)key)[i] = (uint8_t)v; }
  return 1;
}
void ffp_vertex_describe(const FfpVertexKey *k, char *out, size_t cap) {
  Text t = {out, 0, cap, 0};
  put(&t, "%s", k->pretransformed ? "xyzrhw" : "xyz");
  if (k->weights || k->matrices > 1) put(&t, " %u weights x %u matrices", k->weights, k->matrices);
  if (k->normal) put(&t, " normal%s", k->normalize ? " (normalised)" : "");
  if (k->psize) put(&t, " psize");
  if (k->diffuse) put(&t, " diffuse");
  if (k->specular) put(&t, " specular");
  if (k->tex) put(&t, " tex%u", k->tex);
  if (k->tex_gen) put(&t, " texgen %u", k->tex_gen);
  if (k->tex_transform) put(&t, " texture matrix (%u)", k->tex_transform);
  if (k->lighting && !k->pretransformed) {
    // (a source out of range: a key from a damaged record, described here before ffp_vertex_wgsl refuses it)
    static const char *const src[4] = {"material", "diffuse", "specular", "?"};
#define SRC(x) src[(x) < 3 ? (x) : 3]
    put(&t, "; lit by %u, sources %s/%s/%s/%s%s%s", k->lights, SRC(k->diffuse_source), SRC(k->ambient_source), SRC(k->specular_source), SRC(k->emissive_source),
        k->specular_on ? ", specular" : "", k->specular_on && k->local_viewer ? " (local viewer)" : "");
#undef SRC
  }
  if (k->fog) put(&t, "; fog %s%s", k->fog == FFP_FOG_LINEAR ? "linear" : k->fog == FFP_FOG_EXP ? "exp" : "exp2", k->range_fog ? " by range" : "");
  if (k->flat) put(&t, "; flat");
  if (k->point) put(&t, "; points%s%s", k->point_scale ? " scaled" : "", k->point_sprite ? " as sprites" : "");
}
void ffp_fragment_describe(const FfpFragmentKey *k, char *out, size_t cap) {
  static const char *const tex[4] = {"no texture", "?", "2D texture", "volume texture"};
  Text t = {out, 0, cap, 0};
  put(&t, "colour op %u(0x%x, 0x%x) alpha op %u(0x%x, 0x%x), %s%s", k->color_op, k->color_arg1, k->color_arg2, k->alpha_op, k->alpha_arg1, k->alpha_arg2,
      tex[k->texture & 3], k->texture && !ffp_fragment_samples(k) ? " (not read)" : k->texture_opaque ? " without alpha" : "");
  if (k->projected) put(&t, ", projected by %u", k->projected);
  if (k->alpha_test) put(&t, ", alpha test %u", k->alpha_test);
  if (k->specular_add) put(&t, ", specular added");
  if (k->fog) put(&t, ", %sfog%s", k->fog > 1 ? "table " : "", k->fog & FFP_FOG_TABLE_W ? " by w" : k->fog > 1 ? " by z" : "");
  for (int i = 0; i < FFP_MORE && k->more[i].color_op > TOP_DISABLE; i++) { const FfpFragmentMore *m = &k->more[i];
    put(&t, "; stage %d: %u(0x%x, 0x%x) %u(0x%x, 0x%x), %s", i + 1, m->color_op, m->color_arg1, m->color_arg2, m->alpha_op, m->alpha_arg1, m->alpha_arg2, tex[m->texture & 3]); }
  if (k->flat) put(&t, "; flat");
  if (k->app_vertex) put(&t, "; after a vertex shader");
}
