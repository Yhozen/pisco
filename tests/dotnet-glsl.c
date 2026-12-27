// SPDX-License-Identifier: GPL-2.0-or-later
// rt/dotnet/glsl.c on its own, for tests/dotnet.sh: each fragment shader below is linked with one vertex shader. One
// that must be translated is written to <folder>/<name>.wgsl, for Chrome to compile (tests/wgsl-chrome.mjs); one that must be refused has to be.
//   dotnet-glsl <folder> [<vertex file> <fragment file>]     with two files: those, written to <folder>/given.*.wgsl
#include "../rt/dotnet/glsl.c"
static const char *const vertex = "varying vec2 at; varying vec4 color; void main() { at = gl_MultiTexCoord0.xy; color = gl_Color; gl_Position = ftransform(); }";
#define HEAD "uniform sampler2D tex; uniform float f; uniform vec2 v; uniform int n; varying vec2 at; varying vec4 color;\n"
static const struct { const char *name; int fine; const char *text; } all[] = {
  {"clamp", 1, HEAD "void main() { gl_FragColor = clamp(color * 2.0, 0.0, 1.0); }"},
  {"clamp_vectors", 1, HEAD "void main() { gl_FragColor = clamp(color, vec4(0.0), vec4(1.0)); }"},
  {"min_max", 1, HEAD "void main() { gl_FragColor = vec4(max(color.rgb, 0.5), min(color.a, max(f, 0.1))); }"},
  {"step", 1, HEAD "void main() { gl_FragColor = vec4(step(0.5, at), smoothstep(0.0, 1.0, at)); }"},
  {"atan", 1, HEAD "void main() { gl_FragColor = vec4(atan(at.y, at.x), atan(f), atan(at, v)); }"},
  {"cut", 1, HEAD "void main() { vec3 a = vec3(color); vec2 b = vec2(texture2D(tex, at)); gl_FragColor = vec4(a, b.x) + vec4(b, b); }"},
  {"splat", 1, HEAD "void main() { gl_FragColor = vec4(f) + vec4(n) + vec4(at, 0, 1) + vec4(vec3(float(1) - f) + color.rgb * f, 1); }"},
  {"matrix", 1, HEAD "void main() { mat2 m = mat2(f, 0.0, 0.0, f); vec2 p = m * at; gl_FragColor = vec4(max(m * p, 0.0), clamp(m[0], 0.0, 1.0)); }"},
  {"own_function", 1, HEAD "vec3 twice(vec3 a) { a *= 2.0; return a; }\nvoid main() { gl_FragColor = vec4(min(twice(color.rgb), 1.0), 1.0); }"},
  {"equal", 1, HEAD "void main() { if (f == 1.0 && at.x * 2.0 != f || n == 2) { gl_FragColor = color; } else { discard; } }"},
  {"logic", 1, HEAD "void main() { bool a = f > 0.5, b = n == 1, d = a && b || a; if ((a || b && d) != (f < 1.0) || f < 2.0 == at.x < 0.5) discard; gl_FragColor = color; }"},
  {"mixed", 1, HEAD "void main() { ivec2 i = ivec2(n, 1.0); ivec3 k = ivec3(f, 1.0, n); gl_FragColor = vec4(i, 0.0, 1.0) + vec4(vec3(k), 1); }"},
  {"mod", 1, HEAD "void main() { gl_FragColor = vec4(mod(at, 0.5), mod(f, 2.0), mix(at.x, at.y, f)); }"},
  {"bool", 1, HEAD "void main() { bool b = f > 0.5; if (!b) discard; gl_FragColor = max(-color, 0.0); }"},
  {"exclusive", 1, HEAD "void main() { bool a = f > 0.5, b = n == 1; if (a ^^ b) discard; if (a || b ^^ a && !b ^^ f < 1.0 == b) discard; gl_FragColor = color; }"},
  {"two_comparisons", 1, HEAD "bool a(int i) { return i > 0; }\nfloat g(bool a, bool b) { if (a) return 1.0; return float(b); }\nvoid main() { gl_FragColor = vec4(g(f < 1.0, at.x > 0.5), g(n < 1, f >= 1.0), g(f < 1.0 && a(n), at.y > 0.5), 1); }"},
  {"vectors_equal", 0, HEAD "void main() { if (at == v) discard; gl_FragColor = color; }"},
  {"number_matrix", 0, HEAD "void main() { mat2 m = mat2(1.0); gl_FragColor = vec4(m * at, 0.0, 1.0); }"},
  {"overloaded", 0, HEAD "float g(float a) { return a; }\nfloat g(vec2 a) { return a.x; }\nvoid main() { gl_FragColor = vec4(g(f) + g(at)); }"},
  {"too_few", 0, HEAD "void main() { gl_FragColor = vec4(at, 1.0); }"},
  {"comma", 0, HEAD "void main() { gl_FragColor = vec4(f); float a = (f, at.x); gl_FragColor *= a; }"},
  {"comma_assigned", 0, HEAD "void main() { float a; a = f, at.x; gl_FragColor = vec4(a); }"},
  {"comma_returned", 0, HEAD "float g() { return f, at.x; }\nvoid main() { gl_FragColor = vec4(g()); }"},
  {"comma_index", 0, HEAD "void main() { gl_FragColor = vec4(min(color, 1.0)[0, 1]); }"},
  {"loop", 0, HEAD "void main() { for (int i = 0; i < 4; i++) { } gl_FragColor = color; }"},
  {"not_declared", 0, HEAD "void main() { gl_FragColor = colour; }"},
};
static char *slurp(const char *path) { FILE *f = fopen(path, "rb"); if (!f) { perror(path); exit(2); } static char b[1 << 20]; b[fread(b, 1, sizeof b - 1, f)] = 0; fclose(f); return strdup(b); }
static void save(const char *folder, const char *name, const char *text) { char p[600]; snprintf(p, sizeof p, "%s/%s.wgsl", folder, name); FILE *f = fopen(p, "wb"); if (!f) { perror(p); exit(2); } fputs(text, f); fclose(f); }
int main(int argc, char **argv) {
  static GlslProgram p; int wrong = 0;
  if (argc == 4) { if (!glsl_link(slurp(argv[2]), slurp(argv[3]), &p)) { printf("refused: %s\n", p.error); return 1; } save(argv[1], "given.vs", p.vs); save(argv[1], "given.fs", p.fs); return 0; }
  for (size_t i = 0; i < sizeof all / sizeof all[0]; i++) {
    int ok = glsl_link(vertex, all[i].text, &p);
    if (ok != all[i].fine) { wrong++; printf("%s: %s\n", all[i].name, ok ? "translated, and must be refused" : p.error); }
    if (ok) { save(argv[1], all[i].name, p.fs); if (!i) save(argv[1], "vertex", p.vs); }
  }
  return wrong != 0;
}
