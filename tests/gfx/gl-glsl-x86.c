// SPDX-License-Identifier: GPL-2.0-or-later
// tests/gfx/gl-glsl-x86.sh's program: writes the WGSL stages rt/windows-x86/gl_glsl.c makes of the shaders below (each
// feature of GLSL 1.20 that is translated) and of the files named after the output folder, checks where the program's
// variables were put, and that what is not translated is refused at its line.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gl_glsl.h"

#define PLAIN_VS "attribute vec4 a_position; attribute vec2 a_uv; varying vec2 v_uv; varying vec4 v_color; varying float v_one; varying vec3 v_three;\n"
#define PLAIN_MAIN "void main() { gl_Position = a_position; v_uv = a_uv; v_color = vec4(1); v_one = 0.5; v_three = vec3(a_uv, 1); }\n"
#define FS "varying vec2 v_uv; varying vec4 v_color; varying float v_one; varying vec3 v_three; uniform sampler2D tex; uniform samplerCube cube;\n"
static const struct { const char *vs, *fs; } programs[] = {
  // matrices, uniforms of every type, arrays read by an index that is computed
  {"#version 120\nuniform mat4 mvp, bones[4]; uniform mat3 normals; uniform mat2 turn, turns[3]; uniform float f, fs[5]; uniform vec2 v2, v2s[2]; uniform vec3 v3; uniform int i, is[3]; uniform ivec2 iv; uniform bool b; uniform bvec3 bv;\n"
   "attribute highp vec4 a_position, a_bones; attribute vec3 a_normal; attribute float a_weight; varying mediump vec4 v_color; varying vec3 v_normal; varying vec2 v_uv;\n"
   "void main() {\n  mat4 m = bones[int(a_bones.x)] * a_weight + bones[i] * (1.0 - a_weight); mat4 k = m * mvp; k[3] = a_position; k[3].x += 1; k[1][2] = f;\n"
   "  gl_Position = mvp * (m * a_position); gl_PointSize = 2.0; v_normal = normals * a_normal * mat3(m); v_uv = turn * v2 + turns[1] * v2s[i] + vec2(iv) * fs[2];\n"
   "  v_color = vec4(v3 * fs[is[1]], b ? 1.0 : 0.5); if (bv.y || any(bv) && !b) v_color.a = float(is[2] + iv.y); mat2 q = mat2(1.0); q /= 2.0; mat3 z = mat3(q); v_uv *= q; v_normal += z[2];\n}\n",
   "varying vec4 v_color; varying vec3 v_normal; uniform float f; void main() { gl_FragColor = v_color * f + vec4(normalize(v_normal), 0); }"},
  // the preprocessor
  {PLAIN_VS PLAIN_MAIN,
   "#define A 1\n#define TWICE(x) ((x) * 2.0)\n#define PAIR(a, b) vec2(a, \\\n  b)\n#ifndef B\n#define B TWICE(0.25)\n#endif\n#if defined(A) && (A + 1 == 2) && !defined C\n#elif A\nbroken\n#else\nbroken\n#endif\n#if 0\n'\"@\n#endif\n#undef A\n#ifdef A\nbroken\n#endif\n"
   "#extension GL_ARB_texture_rectangle : enable\n#pragma optimize(on)\n" FS "/* a comment\n over lines */ void main() { gl_FragColor = vec4(PAIR(B, TWICE(v_one)), TWICE(\n v_uv)); // the end\n}"},
  // statements
  {PLAIN_VS PLAIN_MAIN, FS "uniform int n; const int N = 3; const float half_ = 0.5; float total = 0.25; vec4 sums[2];\n"
   "void add(vec4 c, inout vec4 to, out float w) { c *= half_; to += c; w = c.a; total += w; }\nfloat part(float x) { if (x > 0.5) return x; else if (x < 0.1) { return 0.0; } return x * x; }\nfloat part(vec2 x) { return part(x.x) + part(x.y); }\nvec4 later(int);\n"
   "void main() {\n  vec4 c = vec4(0), d; float w[N], one; for (int i = 0; i < N; ++i) { w[i] = part(float(i)); if (i == 1) continue; c += texture2D(tex, v_uv + vec2(i) * half_); }\n"
   "  int k = 0; while (k < n) { k++; if (k > 4) break; } do { k--; c.xy = c.yx * w[0]; } while (k > 0); for (int i = 0, j = 4; i < j; i++, j--) c.zw -= vec2(j, i); for (;;) { break; }\n"
   "  add(c, d, one); if (d.a < 0.0) discard; { float c = 1.0; one *= c; } sums[1] = c; sums[1].bgr = d.rgb; d.xy.yx = v_uv; c = sums[1].abgr + later(2) + total * one; gl_FragColor = c / (N * 2 + 1);\n}\nvec4 later(int i) { return vec4(i, i, i, 1); }\n"},
  // conversions, constructors and the operators between scalars, vectors and matrices
  {PLAIN_VS PLAIN_MAIN, FS "uniform ivec3 iv; uniform mat3 m;\nvoid main() {\n  float a = 1; a = 2 * v_one + 1 / 2; vec3 v = 1 + v_three; v = v_three - 1; v = 1 / v_three; v = v / 2; v *= 2; v = -v + (+v); ivec3 i = iv * 2 + 1 - iv; i /= 2; vec3 f = v * iv; int whole = int(a) + 3;\n"
   "  mat3 n = m * 2 + mat3(v, v, f) - m / 2.0; n = -n; n = mat3(1, 2, 3, 4, 5, 6, 7, 8, 9) * n; n *= m; v *= n; v = n * v; n = matrixCompMult(n, transpose(m)); mat4 big = mat4(n); mat4x3 odd = mat4x3(big); v += odd * v_color;\n"
   "  bool b = v == f || iv != i ^^ a >= 1; vec2 two = vec2(v_color); vec4 four = vec4(two, v); four = vec4(b, whole, 1e-2, .5); four = vec4(m[0][1], m[1]).wzyx; b = bool(whole); gl_FragColor = b ? four : vec4(vec2(m), two.ts); gl_FragData[0].a += float(b);\n}\n"},
  // a global of the fragment shader's own with a varying's name, of the same type and of another; FLT_MAX; a loop left by discard
  {PLAIN_VS PLAIN_MAIN, "varying vec2 v_uv; const vec4 v_color = vec4(1.0, 0.0, 0.0, 1.0); vec2 v_three; float v_one = 0.5;\n#define FLT_MAX 3.402823466e+38\n"
   "float seek(float x) { for (;;) { if (x > 0.5) discard; if (x < 0.1) return x; for (;;) { x -= 0.1; break; } } return 1.0; }\n"
   "void main() { v_three = v_uv; int i, j; for (i = 0, j = 3; i < j; i++, j--) v_three += 0.1, v_three.x *= 2.0; v_three /= 1.0 + 0.0; v_three.y = v_uv.x / 0; for (;;) if (v_uv.x > 0.5) discard; gl_FragColor = v_color * v_one + vec4(v_three, min(FLT_MAX * v_uv.x, 3.4028235e38), seek(v_uv.y)) / vec4(1.0, 2.0, 3.0, 4.0); }"},
  // the built-in functions
  {PLAIN_VS PLAIN_MAIN, FS "void main() {\n  vec3 v = v_three, w = vec3(0.5); float f = v_one; vec4 c = v_color;\n"
   "  v = radians(v) + degrees(w) + sin(v) + cos(v) + tan(v) + asin(w) + acos(w) + atan(v) + atan(v, w) + pow(w, v) + exp(v) + log(w) + exp2(v) + log2(w) + sqrt(w) + inversesqrt(w);\n"
   "  v += abs(v) + sign(v) + floor(v) + ceil(v) + fract(v) + mod(v, 2.0) + mod(v, w) + min(v, 1.0) + max(v, w) + clamp(v, 0, 1) + clamp(v, w, v) + mix(v, w, f) + mix(v, w, v) + step(0.5, v) + step(w, v) + smoothstep(0.0, 1.0, v);\n"
   "  f += length(v) + distance(v, w) + dot(v, w) + length(f) + distance(f, 1.0) + dot(f, f) + mod(f, 2) + min(f, 1) + normalize(f) + reflect(f, 1.0) + faceforward(f, f, f);\n"
   "  v += cross(v, w) + normalize(v) + faceforward(v, w, v) + reflect(v, w) + refract(v, w, 0.7) + dFdx(v) + dFdy(v) + fwidth(v);\n"
   "  bvec3 b = lessThan(v, w); if (any(b) || all(not(b))) f = 1.0; b = greaterThanEqual(v, w); b = equal(b, bvec3(true, false, true)); b = notEqual(ivec3(v), ivec3(1)); if (all(b)) c = texture2D(tex, v.xy, -1.0);\n"
   "  c += texture2DProj(tex, v) + texture2DProj(tex, c, 0.5) + textureCube(cube, v) + texture2DLod(tex, v.xy, 0.0); gl_FragColor = c * f + v.xyzz;\n}\n"},
  // where a pixel is, a sampler given to a function, two samplers, a function with an effect
  {PLAIN_VS "invariant gl_Position;\n" PLAIN_MAIN, FS "uniform sampler2D other; int calls; vec4 read(sampler2D s, vec2 at) { calls++; return texture2D(s, at); }\n"
   "void main() { vec4 c = read(tex, gl_FragCoord.xy / 128.0) + read(other, v_uv); if (gl_FrontFacing) c = c.bgra; gl_FragColor = c * float(calls); }\n"},
  {"void main() { gl_Position = vec4(0, 0, 0, 1); }", "void main() { gl_FragColor = vec4(1, 0.5, 0, 1); }"},
  // the fixed function's inputs beside an attribute of the program's own, in a function too; a varying no code reads
  {"attribute vec3 own; varying vec4 v; vec4 sum() { return gl_MultiTexCoord7 + gl_Color; } void main() { gl_Position = gl_Vertex; v = sum() + gl_MultiTexCoord0 + vec4(gl_Normal + own, gl_Vertex.w); }",
   "varying vec4 v; varying vec3 nowhere; void main() { gl_FragColor = v; }"},
  // an argument is computed once wherever WGSL needs it more than once; a local variable that hides a parameter
  {PLAIN_VS PLAIN_MAIN, FS "uniform mat2 turns[3]; uniform mat4 m4; uniform bool b; float n; vec4 next4() { n += 1.0; return vec4(n); } int next() { n += 1.0; return int(n); } float hide(float x, float) { float unnamed1 = x; float x = x + 1.0; { float x = x * 2.0; unnamed1 += x; } return x + unnamed1; }\n"
   "void main() { vec3 v = vec3(next4()) + vec3(texture2D(tex, v_uv)); v += mod(next4().xyz, 2.0) + texture2DProj(tex, next4()).rgb; mat2 t = turns[next()] * mat2(mat4(mat3(mat4(mat3(mat4(mat3(mat4(mat3(m4 * n)))))))));\n"
   "  mat4 k = b ? m4 * 2.0 : m4 * n; k = matrixCompMult(m4 * next4().x, k); gl_FragColor = k * vec4(v, hide(n, 1.0) + t[1].x) + mat2(next4()[1]) [0].xyxy + 2147483647 + 1; }"},
  // a constant of the function's own in what is computed once; a macro in its own argument; long sums, which are written flat
  {PLAIN_VS PLAIN_MAIN, FS "uniform float bias; uniform mat4 m4;\n#define SAME(a) (a)\n#define bias (bias + 1.0)\n#define T8(x) x + x + x + x + x + x + x + x\n#define T64(x) T8(x) + T8(x) + T8(x) + T8(x) + T8(x) + T8(x) + T8(x) + T8(x)\n"
   "void main() { const float k = 0.5; const vec3 k3 = vec3(0.5, k, 0.1); const int n = 2; float a = mod(v_uv.x * 4.0 + 1.0, k) + mod(v_uv.y * 2.0, k3.x);\n"
   "  vec3 v = mod(v_color.rgb * 4.0 + a, k3) + vec3(k, v_uv * 2.0) + vec3(v_color * float(n)); mat4 m = mat4(vec4(v_uv * 2.0, k3.xy), v_color * 2.0, vec4(k3, 1.0), vec4(k)); mat3 q = mat3(m4 * k) * k3[0];\n"
   "  { const float k = 0.25; v += mod(v * 2.0, k); } a += SAME(bias) + T64(v_uv.x) + T64(v_uv.x * v_uv.y) - T64(a); bool b = a > 1.0 && a > 2.0 && (a < 3.0 || a > 4.0 || a > 5.0);\n"
   "  if (a < 1.0) a = 1.0; else if (a < 2.0) a = 2.0; else if (b) a = 3.0; else a = a * 2.0 * a / 3.0 / a; gl_FragColor = m * vec4(q * v, a); }"},
  // what no code names is not in the program: an attribute, a sampler, a uniform, one a local variable hides; `both` is
  {"attribute vec4 spare, a; uniform vec4 both, nowhere; void main() { gl_Position = a; }",
   "uniform vec4 nowhere, both, hidden; uniform sampler2D none; void main() { float hidden = 1.0; gl_FragColor = both * hidden; }"},
};
// (a fragment shader where the first word is not "V", and the line where it must stop)
static const struct { const char *text; int line; } refused[] = {
  {"", 1}, {"void main() { gl_FragColor = vec4(1) }", 1}, {"\nvoid main() {\n  gl_FragColor = colour;\n}", 3}, {"void main() {\n  float f = vec2(1);\n}", 2}, {"void main() {\n int i = 1.5;\n}", 2},
  {"void main() {\n  vec3 v = vec2(1) + vec3(1);\n}", 2}, {"void main() {\n  gl_FragColor = vec4(1, 2, 3);\n}", 2}, {"void main() {\n  gl_FragColor.xx = vec2(1);\n}", 2}, {"void main() {\n  vec2 v; v.z = 1.0;\n}", 2},
  {"uniform float u;\nvoid main() {\n  u = 1.0;\n}", 3}, {"void main() {\n  const float f = 1.0; f = 2.0;\n}", 2}, {"void main() {\n  float f; float f;\n}", 2}, {"void main() {\n  float f, g; f = g = 1.0;\n}", 2},
  {"struct S { float f; };\nvoid main() {}", 1}, {"void main() {\n  gl_FragColor = gl_Color;\n}", 2}, {"void main() {\n  gl_FragDepth = 1.0;\n}", 2}, {"#version 330\nvoid main() {}", 1}, {"#if 1\nvoid main() {}", 2},
  {"\n#error no\nvoid main() {}", 2}, {"/* no end", 1}, {"void main() {\n  if (1) discard;\n}", 2}, {"void main() {\n  break;\n}", 2}, {"float f() { return 1.0; }", 1}, {"void f();\nvoid main() { f(); }", 2},
  {"void f() {\n  f(); }\nvoid main() {}", 2}, {"attribute vec4 a;\nvoid main() {}", 1}, {"uniform sampler3D s;\nvoid main() {}", 1}, {"uniform sampler2D s[2];\nvoid main() {}", 1}, {"void main() {\n  float f[2]; f[2] = 1.0;\n}", 2},
  {"int n; float f() { n++; return 1.0; }\nvoid main() {\n  gl_FragColor = vec4(n > 0 ? f() : 0.0);\n}", 3}, {"void main() {\n  gl_FragColor = vec4(noise(1.0));\n}", 2}, {"void main() {\n  gl_FragColor = vec4(1 % 2);\n}", 2},
  {"#define F(a) a\nvoid main() {\n  gl_FragColor = vec4(F(1, 2));\n}", 3}, {"#define F F G\n#define G F\nvoid main() {\n  F;\n}", 4}, {"void main() {\n  `\n}", 2}, {"void main() {}\ninvariant v_uv", 2}, {"int n; int f() { n++; return 0; }\nvoid main() {\n  float a[2]; a[f()] += 1.0;\n}", 3}, {"void f(out float a, out float b) { a = b = 1.0; }", 1},
  {"void f(out float a, out float b) { a = 1.0; b = 1.0; }\nvoid main() {\n  float x; f(x, x);\n}", 3}, {"void main() {\n  gl_FragColor = vec4(1.0 / 0.0);\n}", 2}, {"void main() {\n  gl_FragColor = vec4(1e39);\n}", 2},
  {"void main() {\n  vec3 v = refract(vec3(1), vec3(1), vec3(1));\n}", 2}, {"#if -2147483648 / -1 == 0 || 1\n#error reached\n#endif", 2}, {"uniform int n; void main() {\n  int i = n / 0;\n}", 2}, {"void main() {\n  float f = 1.0 / -0.0;\n}", 2}, {"uniform sampler2D s; void main() {\n  s;\n}", 2},
  {"void f() {}\nvoid main() {\n  f().x;\n}", 3}, {"float f(float);\nfloat g(float x) { return f(x); }\nfloat f(float x) { return g(x); }\nvoid main() { g(1.0); }", 4}, {"float f();\nfloat g = f();\nvoid main() {}", 3},
  {"// a line that ends in a return alone\rvoid main() {\r  nothing;\r}", 3}, {"void main() {\n  {\n", 3}, {"void main() {\n  texture2D(1.0, vec2(1));\n}", 2},
  {"/* lines that end in\ra return alone */ void main() {\r  nothing;\r}", 3}, {"void f() {}\nvoid main() {\n  f()[0];\n}", 3}, {"void main() {\n  gl_FragColor = vec4(3.4028236e38);\n}", 2},
  {"varying vec2 uv;\nvoid main() {\n  ivec2 i = ivec2(uv) / ivec2(1, 0);\n}", 3}, {"void main() {\n  vec2 v = vec2(1.0) / vec2(0.0);\n}", 2}, {"uniform mat3 m;\nvoid main() {\n  mat3 n = m / 0;\n}", 3}, {"void main() {\n  for (;;) { for (;;) break; }\n}", 2},
  {"varying vec2 uv;\nvoid main() {\n  float s = uv.x; for (;;) { while (s < 2.0) { s += 1.0; break; } }\n}", 3}, {"varying vec2 uv;\nvoid main() {\n  for (;;) { if (uv.x > 0.5) break; for (;;) {} }\n}", 3},
  {"float g(float x);\nint g(float x) { return 1; }\nvoid main() {}", 2}, {"void g(float x);\nvoid g(out float x) { x = 1.0; }\nvoid main() {}", 2},
};

static char out[1 << 18]; static int written, failed;
static void write_stage(const char *dir, const char *name, int stage, const char *text, int alpha, GlGlslProgram *p) {
  size_t n = gl_glsl_wgsl(stage, text, strlen(text), alpha, p, out, sizeof out); char path[600], tested[16] = "";
  if (!n) { printf("%s FAILED: %s\n", name, p->log); failed++; return; }
  if (alpha) snprintf(tested, sizeof tested, "-alpha%d", alpha);
  snprintf(path, sizeof path, "%s/%s-%s%s.wgsl", dir, name, stage ? "fs" : "vs", tested);
  FILE *f = fopen(path, "w"); if (!f) { perror(path); exit(2); }
  fwrite(out, 1, n, f); fclose(f); written++;
}
static int both(const char *dir, const char *name, const char *vt, const char *ft, int alphas, GlGlslProgram *p, int quiet) {
  static GlGlslShader v, f; GlGlslBinding bound[1] = {{"a_uv", 5}};
  int ok = gl_glsl_read(GL_GLSL_VERTEX, vt, strlen(vt), &v) & gl_glsl_read(GL_GLSL_FRAGMENT, ft, strlen(ft), &f);
  if (!ok || !gl_glsl_link(&v, &f, bound, 1, p)) { if (!quiet) { printf("%s FAILED: %s%s%s\n", name, v.log, f.log, ok ? p->log : ""); failed++; } return 0; }
  write_stage(dir, name, GL_GLSL_VERTEX, vt, 0, p); for (int a = 0; a <= alphas; a++) write_stage(dir, name, GL_GLSL_FRAGMENT, ft, a, p);
  printf("%s: %d uniforms in %u rows, %d samplers, attributes 0x%x, %d varyings\n", name, p->uniforms.count, p->rows, p->samplers.count, p->attribs, p->varyings.count);
  return 1;
}
static char *file(const char *path) {
  FILE *f = fopen(path, "rb"); if (!f) { perror(path); exit(2); }
  char *t = calloc(1, 1 << 20); size_t n = fread(t, 1, (1 << 20) - 1, f); t[n] = 0; fclose(f); return t;
}
static void check(int ok, const char *what) { if (!ok) { printf("%s FAILED\n", what); failed++; } }
int main(int argc, char **argv) {
  if (argc < 2) { fprintf(stderr, "usage: gl-glsl-x86 <out folder> [file.vert ... file.frag ...]\n"); return 2; }
  static GlGlslProgram p; char name[300];
  for (size_t i = 0; i < sizeof programs / sizeof *programs; i++) {
    snprintf(name, sizeof name, "own-%zu", i); both(argv[1], name, programs[i].vs, programs[i].fs, i == 1 ? 8 : 0, &p, 0);
    if (i == 0) {   // the places: mvp after the block's first two rows, four bones of four rows, three rows, two, six, one ...
      static const struct { const char *n; int at; } places[] = {{"mvp", 2}, {"bones", 6}, {"normals", 22}, {"turn", 25}, {"turns", 27}, {"f", 33}, {"fs", 34}, {"v2", 39}, {"v2s", 40}, {"v3", 42}, {"i", 43}, {"is", 44}, {"iv", 47}, {"b", 48}, {"bv", 49}};
      check(p.uniforms.count == 15 && p.rows == 50, "the rows of the block");
      for (int k = 0; k < 15 && k < p.uniforms.count; k++) check(!strcmp(p.uniforms.v[k].name, places[k].n) && p.uniforms.v[k].at == places[k].at, places[k].n);
    }
    if (i == sizeof programs / sizeof *programs - 4) {   // `own` was bound nowhere: gl_Vertex has 0 all the same
      int found = 0; for (int k = 0; k < p.attributes.count; k++) { const GlGlslVar *v = &p.attributes.v[k]; found |= 1 << v->fixed; if (v->fixed == GLSL_FIXED_VERTEX) check(!v->at, "gl_Vertex at 0"); }
      check(p.attributes.count == 6 && p.attribs == 0x3f && found == (0x1f | 1 << (GLSL_FIXED_TEXCOORD + 7)), "the fixed function's inputs");
    }
    if (i == sizeof programs / sizeof *programs - 1) check(p.uniforms.count == 1 && !strcmp(p.uniforms.v[0].name, "both") && p.rows == 3 && !p.samplers.count && p.attributes.count == 1 && p.attribs == 1, "what the code names");
    if (i == 1) check(p.attribs == 0x21 && p.attributes.v[1].at == 5, "an attribute where it was bound");
  }
  // the app's: every fragment shader with each vertex shader it links with
  for (int a = 2; a < argc; a++) {
    const char *base = strrchr(argv[a], '/'), *dot = strrchr(argv[a], '.'); base = base ? base + 1 : argv[a];
    if (!dot || strcmp(dot, ".frag")) continue;
    char *ft = file(argv[a]); int done = 0;
    for (int b = 2; b < argc; b++) {
      const char *d = strrchr(argv[b], '.'), *q = strrchr(argv[b], '/'); if (!d || strcmp(d, ".vert")) continue;
      char *vt = file(argv[b]); snprintf(name, sizeof name, "%.100s+%.100s", q ? q + 1 : argv[b], base); done += both(argv[1], name, vt, ft, 0, &p, 1); free(vt);
    }
    if (!done) { static GlGlslShader s; gl_glsl_read(GL_GLSL_FRAGMENT, ft, strlen(ft), &s); printf("%s FAILED: no vertex shader goes with it: %s\n", base, s.ok ? p.log : s.log); failed++; }
    free(ft);
  }
  int refusals = 0;
  for (size_t i = 0; i < sizeof refused / sizeof *refused; i++) {
    static GlGlslShader s; int ok = gl_glsl_read(GL_GLSL_FRAGMENT, refused[i].text, strlen(refused[i].text), &s), line = -1;
    if (ok || sscanf(s.log, "0:%d:", &line) != 1 || line != refused[i].line) { printf("refused-%zu FAILED: %s \"%s\", not at line %d\n", i, ok ? "translated" : "refused", s.log, refused[i].line); failed++; }
    else { printf("refused-%zu %s\n", i, s.log); refusals++; }
  }
  // text that would take a program past its log, its stack or its memory: refused, each at its line
  static char big[1 << 20]; static GlGlslShader bs; int line = 0;
  size_t n = 0; memcpy(big, "#if 0\n", 6); n = 6; memset(big + n, '\n', 10000); n += 10000; n += (size_t)sprintf(big + n, "#error don't\n#endif\nvoid main() { gl_FragColor = vec4(1); }");
  check(gl_glsl_read(GL_GLSL_FRAGMENT, big, n, &bs), "a directive that is skipped, far down");
  n = (size_t)sprintf(big, "void main() {\n float f = "); memset(big + n, '(', 200000); n += 200000;
  check(!gl_glsl_read(GL_GLSL_FRAGMENT, big, n, &bs) && sscanf(bs.log, "0:%d: more than", &line) == 1 && line == 2, "200,000 parentheses");
  n = (size_t)sprintf(big, "#if "); memset(big + n, '(', 200000); n += 200000; check(!gl_glsl_read(GL_GLSL_FRAGMENT, big, n, &bs), "200,000 parentheses after #if");
  n = 0; memcpy(big, "void main() ", 12); n = 12; memset(big + n, '{', 200000); n += 200000; check(!gl_glsl_read(GL_GLSL_FRAGMENT, big, n, &bs), "200,000 blocks");
  n = (size_t)sprintf(big, "#define A0 1.0 +\n"); for (int i = 1; i < 31; i++) n += (size_t)sprintf(big + n, "#define A%d A%d A%d\n", i, i - 1, i - 1); n += (size_t)sprintf(big + n, "void main() { gl_FragColor = vec4(A30 1.0); }");
  check(!gl_glsl_read(GL_GLSL_FRAGMENT, big, n, &bs) && (strstr(bs.log, "words") || strstr(bs.log, "MB")), "macros that double");
  n = (size_t)sprintf(big, "void main() { float f = 1.0"); for (int i = 0; i < 240; i++) n += (size_t)sprintf(big + n, " + 1.0"); size_t half = n; n += (size_t)sprintf(big + n, "; gl_FragColor = vec4(f); }"); check(gl_glsl_read(GL_GLSL_FRAGMENT, big, n, &bs), "a long sum");
  // what a browser refuses (Chrome: 512 terms, 127 else ifs, 128 things inside each other)
  n = half; for (int i = 0; i < 20; i++) n += (size_t)sprintf(big + n, " + 1.0"); n += (size_t)sprintf(big + n, "; }"); check(!gl_glsl_read(GL_GLSL_FRAGMENT, big, n, &bs) && strstr(bs.log, "terms"), "a longer sum");
  n = (size_t)sprintf(big, "varying float x; void main() { if (x < 0.0) discard; "); for (int i = 0; i < 130; i++) n += (size_t)sprintf(big + n, "else if (x < %d.0) discard; ", i); n += (size_t)sprintf(big + n, "}"); check(!gl_glsl_read(GL_GLSL_FRAGMENT, big, n, &bs) && strstr(bs.log, "else ifs"), "130 else ifs");
  n = (size_t)sprintf(big, "varying float x; void main() { float f = "); for (int i = 0; i < 70; i++) n += (size_t)sprintf(big + n, "sin("); n += (size_t)sprintf(big + n, "x"); for (int i = 0; i < 70; i++) n += (size_t)sprintf(big + n, ")"); n += (size_t)sprintf(big + n, "; }"); check(!gl_glsl_read(GL_GLSL_FRAGMENT, big, n, &bs) && strstr(bs.log, "parentheses"), "70 parentheses");
  n = (size_t)sprintf(big, "void main() { "); for (int i = 0; i < 14; i++) n += (size_t)sprintf(big + n, "for (;;) "); n += (size_t)sprintf(big + n, "discard; }"); check(!gl_glsl_read(GL_GLSL_FRAGMENT, big, n, &bs) && strstr(bs.log, "blocks"), "14 loops inside each other");
  n = (size_t)sprintf(big, "void main() { "); while (n < 4 * 4080) n += (size_t)sprintf(big + n, ";   "); for (int i = 0; i < 16; i++) { n += (size_t)sprintf(big + n, "; for (a."); check(!gl_glsl_read(GL_GLSL_FRAGMENT, big, n, &bs), "a text that ends in a for"); n -= 7; }
  // what would take gigabytes or minutes
  n = (size_t)sprintf(big, "varying float x; void main() { float s;\n"); for (int i = 0; i < 300; i++) { n += (size_t)sprintf(big + n, "s = x"); for (int k = 0; k < 200; k++) n += (size_t)sprintf(big + n, "+x*x"); n += (size_t)sprintf(big + n, ";\n"); } n += (size_t)sprintf(big + n, "}"); check(!gl_glsl_read(GL_GLSL_FRAGMENT, big, n, &bs) && strstr(bs.log, "MB"), "300 long sums");
  n = (size_t)sprintf(big, "#define F(x)"); for (int i = 0; i < 60000; i++) n += (size_t)sprintf(big + n, " x"); n += (size_t)sprintf(big + n, "\n"); for (int i = 0; i < 60000; i++) n += (size_t)sprintf(big + n, "F()\n"); check(!gl_glsl_read(GL_GLSL_FRAGMENT, big, n, &bs) && strstr(bs.log, "words"), "60,000 empty arguments, 60,000 times");
  const char *st = "uniform sampler2D t;\nfloat g(sampler2D s) { return 1.0; }\nvoid main() {\n  gl_Position = gl_Vertex * g(t);\n}";
  check(!gl_glsl_read(GL_GLSL_VERTEX, st, strlen(st), &bs) && strstr(bs.log, "0:4: t: a texture"), "a sampler in a vertex shader");
  static GlGlslShader v, f; const char *vt = "varying vec2 a; void main() { gl_Position = vec4(a, 0, 1); }", *ft = "varying vec3 a; void main() { gl_FragColor = a.xyzz; }";
  gl_glsl_read(GL_GLSL_VERTEX, vt, strlen(vt), &v); gl_glsl_read(GL_GLSL_FRAGMENT, ft, strlen(ft), &f);
  check(!gl_glsl_link(&v, &f, 0, 0, &p) && strstr(p.log, "two types"), "a varying of two types"); check(!gl_glsl_link(&v, 0, 0, 0, &p), "a program without a fragment shader");
  fprintf(stderr, "%d stages written, %d shaders refused where they should be, %d failures\n", written, refusals, failed);
  return failed != 0;
}
