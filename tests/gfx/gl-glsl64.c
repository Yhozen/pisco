// SPDX-License-Identifier: GPL-2.0-or-later
// gl-glsl64 <out folder> [vertex file fragment file]...: writes the WGSL of GLSL 1.10 and 1.20 programs
// (rt/windows-x64/gl_glsl.c): the programs below, which between them have every statement, operator, constructor and
// function that is translated, then those of the files given (an app's own). One file a stage; a line each on stdout.
// Then the texts that must be refused, each at the line named here. tests/gfx/gl-glsl64.sh validates the files with naga.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gl_glsl.h"

static const struct { const char *vertex, *fragment; } programs[] = {
  // sprites: matrices, a colour and a texture; names that WGSL keeps for itself
  { "#version 120\n"
    "uniform mat4 view, loop;\n"
    "attribute vec4 position; attribute vec2 vec2f; attribute vec4 var;\n"
    "varying vec2 sampler; varying vec4 fn;\n"
    "void main() { sampler = vec2f; fn = var; gl_Position = view * loop * position; }\n",
    "#version 120\n"
    "uniform sampler2D texture; uniform bool on, override;\n"
    "varying vec4 fn; varying vec2 sampler;\n"
    "void main() {\n"
    "  vec4 let = fn;\n"
    "  if (on) let *= texture2D(texture, sampler);\n"
    "  if (override && let.a < 1.0 / 255.0) discard;\n"
    "  gl_FragColor = let;\n"
    "}\n" },
  // every statement and operator, scopes, conversions
  { "// a comment\n#version 110\n#extension GL_ARB_foo : enable\n/* one\n over lines */\n"
    "uniform float f; uniform int count; uniform bool b; uniform vec2 v2; uniform vec3 v3; uniform vec4 v4;\n"
    "uniform mat2 m2; uniform mat3 m3; uniform mat4 m4;\n"
    "attribute float a1; attribute vec3 a3; attribute vec4 unused;\n"
    "invariant varying vec4 o; varying float o1; varying vec3 o3; varying vec2 o2;\n"
    "const float half_ = 0.5, three = 3; const vec3 up = vec3(0, 1, 0);\n"
    "float outside = f * 2; vec2 plain;\n"
    "void main(void) {\n"
    "  int i = 3, k; k = i / 2 + 7 - 1; k++; --k; k += 2; k *= i;\n"
    "  float x = 1, y = i, z = -a1 + +f; x += 1; x *= 2; x /= three; x -= half_;\n"
    "  vec4 p = vec4(a3, 1); vec3 n = vec3(p), s = vec3(2); vec2 q = vec2(p.x, 1.); vec4 r = vec4(q, q.yx);\n"
    "  p.x = 1.; p.xy = p.yx; p.zw *= 2.; r.rgb += n; r.stpq = r.qpts; p[1] = 4.; p[i] = 2.0f;\n"
    "  mat3 m = mat3(m4); mat2 d = mat2(1), e = mat2(q, q), g = mat2(1, 2, 3., 4.); m[0] = n; m[1][2] = 5.; mat4 w = mat4(1.0);\n"
    "  n = m3 * n * m; n = n * m3; m = m3 * m; m = m * 2; m = 2. * m; m = m / 2.; m = m + m3; m = m - m3; m = -m;\n"
    "  q = m2 * d * e * g * q; w *= m4;\n"
    "  bool t = b && !(x < y) || x >= z ^^ i == k, u = q == v2, l = n != v3, on = bool(i), a = i != k; t = x > float(i) && y <= z;\n"
    "  if (t) { float x = 2.0; y = x; { int y = 1; k = y; } } else if (u) y = 3.; else { y = 4.; }\n"
    "  for (int j = 0; j < count; j++) { if (j == 2) continue; y += float(j); if (y > 9.) break; }\n"
    "  for (k = 0; k < 3; k += 1) y *= 2.; while (y > 100.) y /= 2.;\n"
    "  y = t ? x : 1; q = l ? q : v2; i = int(y); x = float(on); x = float(b) + vec4(b, i, 1., x).y;\n"
    "  o = w * (p + r) + v4 * outside + vec4(up, a); o1 = y; o3 = n + s + v3; o2 = q + plain; gl_PointSize = 2.;\n"
    "  gl_Position = m4 * p; if (a) return; gl_Position.z = 0.;\n"
    "}\n",
    // every function, for a float and for vectors
    "precision mediump float;\n"
    "varying vec4 o; varying vec3 o3; varying vec2 o2; varying float o1; uniform sampler2D one, two; uniform vec4 v4; uniform float f;\n"
    "void main() {\n"
    "  float x = radians(o1) + degrees(o1) + sin(o1) + cos(o1) + tan(o1) + asin(o1) + acos(o1) + atan(o1) + atan(o1, 2.0) + pow(o1, 2) + exp(o1) + log(o1);\n"
    "  x += exp2(o1) + log2(o1) + sqrt(o1) + inversesqrt(o1) + abs(o1) + sign(o1) + floor(o1) + ceil(o1) + fract(o1) + mod(o1, 3.) + min(o1, 1) + max(o1, 0.);\n"
    "  x += clamp(o1, 0., 1.) + mix(o1, 1., .5) + step(.5, o1) + smoothstep(0., 1., o1) + length(o1) + distance(o1, 1.) + dot(o1, o1) + normalize(o1);\n"
    "  vec3 c = clamp(o3, 0., 1.) + mix(o3, o3, x) + step(.5, o3) + smoothstep(0., 1., o3) + mod(o3, 2.) + min(o3, 1.) + max(o3, o3) + pow(o3, vec3(2.)) + cross(o3, v4.xyz) + reflect(o3, normalize(o3));\n"
    "  highp vec2 uv = fract(o2 * 1e1 + 1.5e-3);\n"
    "  gl_FragColor = texture2D(two, uv, 1.) * f + texture2D(one, vec2(length(c), dot(o, v4))) + vec4(c, distance(o, v4));\n"
    "}\n" },
  // the preprocessor; a varying the vertex stage does not make and nothing reads; swizzles of swizzles; constants that WGSL would refuse
  { "#version 120\n#ifdef GL_ES\nprecision mediump float;\n#endif\n#define LIGHTS 2 // two\n#define SCALE (float(LIGHTS) * HALF)\n#define HALF 0.5\n"
    "#if LIGHTS > 1 && !defined(NONE) || (__VERSION__ < 110)\nattribute vec4 place;\n#elif LIGHTS\nattribute nothing;\n#else\n#error no lights\n#endif\n#undef HALF\n#define HALF 0.25\nvarying vec4 a;\n"
    "void main() { a = place.wzyx.yx.xyxy * SCALE; a.zyx.xy = place.xy; a.xy.y = 1.0; gl_Position = place; }\n",
    "#version 120\nvarying vec4 a, never; varying vec2 lost;\nconst float none = 0.0, big = 1.0 / none; const vec3 up = vec3(0, 1, 0) / 0.0; const int i = 7 / 2;\n"
    "void main() {\n  float x = 1.0 / 0.0 + log(0.0) + smoothstep(1.0, 0.0, a.x) + clamp(a.x, 1.0, 0.0) + pow(0.0, -1.0) + sqrt(-1.0) + big + mod(1.0, 0.0) + mod(a.x, 0.0) + 1e38 * 1e38 + acos(2.0) + float(i / 0) + mod(5.0, 3.0);\n"
    "  mat2 m = mat2(1.0) / 0.0; vec2 y = normalize(vec2(0.0)) + m[1] + a.xy / 0.0 + vec2(1.0) / vec2(0.0, 1.0); gl_FragColor = vec4(x, y, up.y) + clamp(a, 0.0, 1.0) / 255.0 + step(0.5, 0.25) + mix(1.0, 2.0, 0.5);\n}\n" },
  // matrices of numbers and vectors mixed, of other vectors than columns; constants chosen and compared; the largest float
  { "attribute vec4 p; attribute vec3 never; varying vec4 t; void main() { t = p; gl_Position = p; }",
    "varying vec4 t; void main() { mat2 a = mat2(1.0, t.xy, 1), b = mat2(t.xyz, true), i = mat2(t), k = mat2(t.xyz, t.xyz), l = mat2(t.xy, t.x, t.xy) / 1e-46; mat3 m = mat3(t, t, t); mat3 d = mat3(1.0, 0.0, 0.0, t.xyz, t.zyx), e = mat3(t, t, t.x); mat4 f = mat4(1, 0, 0, 0, t, t, t);\n"
    "  float x = 1.0 / (true ? 0.0 : 1.0) + 1.0 / float(1.0 < 0.5) + clamp(t.x, false ? 0.0 : 2.0, 1.0) + log(true && !false ? 0.0 : 1.0) + pow(1.0 == 1.0 ? 0.0 : 2.0, -1.0) + 3.4028235e38 + 1.0 / float(false && t.x > 0.0) + 1.0 / float(true || t.x > 0.0) + t.x / 1e-46; mat2 g = mat2(1e30) * 1e30, h = 1e30 * mat2(1e30), j = mat2(1.0) + mat2(2.0);\n"
    "  gl_FragColor = vec4(a[0] + b[0] + i[1] + g[0] + h[0] + j[1] + k[1] + l[0] + m[2].xy, d[1].x + e[2].y, x) + f[3]; }" },
  // nothing between the stages, no attribute, no uniform
  { "void main() { gl_Position = vec4(0.0); }", "void main() { gl_FragColor = vec4(1, 0, 0, 1); }" },
};
#define V "attribute vec4 p; varying vec2 t; void main() { gl_Position = p; t = p.xy; }\n"
static const struct { const char *vertex, *fragment; int line; } refused[] = {   // a fragment text: refused after V
  {"#version 330\nvoid main() {}", 0, 1}, {"void main() {\n  gl_Position = gl_Vertex;\n}", 0, 2}, {"void main() {\n  gl_Position = ftransform();\n}", 0, 2},
  {"uniform mat4 m;\n\nvoid main() { gl_Position = m * vec3(1.0); }", 0, 3}, {"void main() { gl_Position = vec4(1.0) }", 0, 1}, {"uniform float a[4];\nvoid main() {}", 0, 1},
  {"float twice(float x) { return x * 2.0; }\nvoid main() {}", 0, 1}, {"void helper() {}\nvoid main() {}", 0, 1}, {"attribute vec4 p;\nvoid main() { p = p; }", 0, 2}, {"\n#ifdef GL_ES\nvoid main() {}", 0, 3}, {"#define F(x) x\nvoid main() {}", 0, 1}, {"\n#else\nvoid main() {}", 0, 2}, {"#if 1 / 0\n#endif\nvoid main() {}", 0, 1}, {"#if twice(2)\n#endif", 0, 1}, {"#ifdef A\n#error no\n#else\n\n#error yes\n#endif", 0, 5},
  {"#define a b\n#define b a a\nvoid main() {\n  a = 1.0;\n}", 0, 4}, {"void main() {\n  vec2 a = vec2(1.0), b = a.xy.yx.z;\n}", 0, 2}, {"void main() {\n  vec2 a; a.xy.xx = a;\n}", 0, 2}, {"void main() {\n  vec2 a; a[2] = 1.0;\n}", 0, 2}, {"void main() {\n  float a = 1e99;\n}", 0, 2},
  {"void main() {\n  int i = 1.0;\n}", 0, 2}, {"void main() {\n  if (1) discard;\n}", 0, 2}, {"void main() {\n  float a; float a;\n}", 0, 2}, {"uniform mat4 m;", 0, 1}, {"void main() {\n  gl_Position = vec4(1.0);\n", 0, 3},
  {"void main() {\n  vec2 a = vec2(1.0).xz;\n}", 0, 2}, {"void main() {\n  vec4 a = vec4(1.0, 2.0);\n}", 0, 2}, {"void main() {\n  nothing = 1.0;\n}", 0, 2}, {"void main() { ((((", 0, 1}, {"void main() { /*", 0, 1}, {"", 0, 1},
  {0, "varying vec3 t;\nvoid main() {}", 1}, {0, "varying vec2 other;\nvoid main() { gl_FragColor = vec4(other, other); }", 2}, {0, "void main() {\n  gl_FragColor = gl_FragCoord;\n}", 2}, {0, "varying vec2 t;\nvoid main() { t = t; }", 2},
  {0, "uniform samplerCube s;\nvoid main() {}", 1}, {0, "varying vec2 t;\nvoid main() { gl_FragColor = vec4(dFdx(t), t); }", 2},
};

static char out[1 << 18]; static int written, failed;
static size_t emit(const char *dir, const char *name, const char *text, size_t len, int stage, GlslProgram *p) {
  char path[600]; size_t n = gl_glsl_wgsl(text, len, stage, p, out, sizeof out); const char *what = stage == GL_GLSL_VERTEX ? "vertex" : "fragment";
  if (!n) { printf("%s-%s FAILED at line %d: %s\n", name, what, p->error_line, p->error); failed++; return 0; }
  snprintf(path, sizeof path, "%s/%s-%s.wgsl", dir, name, what);
  FILE *f = fopen(path, "w"); if (!f) { perror(path); exit(2); }
  fwrite(out, 1, n, f); fclose(f); written++;
  printf("%s-%s.wgsl: %d uniforms in %d slots, %d samplers, %d attributes, %d varyings\n", name, what, p->uniform_count, p->slot_count, p->sampler_count, p->attrib_count, p->varying_count);
  return n;
}
static char *slurp(const char *path) { FILE *f = fopen(path, "rb"); if (!f) { perror(path); exit(2); } char *t = calloc(1, 1 << 20); size_t n = fread(t, 1, (1 << 20) - 1, f); t[n] = 0; fclose(f); return t; }
int main(int argc, char **argv) {
  if (argc < 2 || argc % 2) { fprintf(stderr, "usage: gl-glsl64 <out folder> [vertex file fragment file]...\n"); return 2; }
  char name[64]; int refusals = 0;
  for (size_t i = 0; i < sizeof programs / sizeof *programs; i++) {
    GlslProgram p; memset(&p, 0, sizeof p); snprintf(name, sizeof name, "own-%zu", i);
    if (emit(argv[1], name, programs[i].vertex, strlen(programs[i].vertex), GL_GLSL_VERTEX, &p)) emit(argv[1], name, programs[i].fragment, strlen(programs[i].fragment), GL_GLSL_FRAGMENT, &p);
    memset(&p, 0, sizeof p); p.alone = 1;   // as glCompileShader reads it, without its vertex stage
    if (!gl_glsl_wgsl(programs[i].fragment, strlen(programs[i].fragment), GL_GLSL_FRAGMENT, &p, out, sizeof out)) { printf("own-%zu alone FAILED at line %d: %s\n", i, p.error_line, p.error); failed++; }
  }
  for (int a = 2; a + 1 < argc; a += 2) {
    GlslProgram p; memset(&p, 0, sizeof p); snprintf(name, sizeof name, "given-%d", a / 2 - 1); char *v = slurp(argv[a]), *f = slurp(argv[a + 1]);
    if (emit(argv[1], name, v, strlen(v), GL_GLSL_VERTEX, &p)) emit(argv[1], name, f, strlen(f), GL_GLSL_FRAGMENT, &p);
    free(v); free(f);
  }
  {   // the locations glBindAttribLocation gave stay, and the others take the lowest free ones
    GlslProgram p; memset(&p, 0, sizeof p); const char *t = "attribute vec4 a, b, c, d; void main() { gl_Position = a + b + c + d; }";
    p.bound_count = 2; strcpy(p.bound[0].name, "c"); p.bound[0].place = 0; strcpy(p.bound[1].name, "a"); p.bound[1].place = 2;
    size_t n = gl_glsl_wgsl(t, strlen(t), GL_GLSL_VERTEX, &p, out, sizeof out);
    if (!n || p.attribs[0].place != 2 || p.attribs[1].place != 1 || p.attribs[2].place != 0 || p.attribs[3].place != 3) { printf("locations FAILED\n"); failed++; }
  }
  for (size_t i = 0; i < sizeof refused / sizeof *refused; i++) {
    GlslProgram p; memset(&p, 0, sizeof p); size_t n;
    if (refused[i].vertex) n = gl_glsl_wgsl(refused[i].vertex, strlen(refused[i].vertex), GL_GLSL_VERTEX, &p, out, sizeof out);
    else if (!gl_glsl_wgsl(V, strlen(V), GL_GLSL_VERTEX, &p, out, sizeof out)) { printf("refused-%zu FAILED: its vertex stage\n", i); failed++; continue; }
    else n = gl_glsl_wgsl(refused[i].fragment, strlen(refused[i].fragment), GL_GLSL_FRAGMENT, &p, out, sizeof out);
    if (n || p.error_line != refused[i].line || !p.error[0]) { printf("refused-%zu FAILED: %s, line %d (%s), not line %d\n", i, n ? "translated" : "refused", p.error_line, p.error, refused[i].line); failed++; }
    else { printf("refused-%zu line %d: %s\n", i, p.error_line, p.error); refusals++; }
  }
  // cut anywhere, a text is refused or translated: nothing is read or written past an end (the sanitizers of gl-glsl64.sh)
  for (size_t i = 0; i < sizeof programs / sizeof *programs; i++) for (size_t n = 0; n <= strlen(programs[i].vertex); n++) {
    GlslProgram p; memset(&p, 0, sizeof p); char *cut = malloc(n + 1); memcpy(cut, programs[i].vertex, n); gl_glsl_wgsl(cut, n, GL_GLSL_VERTEX, &p, out, n % 7 ? sizeof out : n); free(cut);
  }
  fprintf(stderr, "%d stages written, %d texts refused where they should be, %d failures\n", written, refusals, failed);
  return failed != 0;
}
