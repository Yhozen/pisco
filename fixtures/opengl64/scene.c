// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/opengl64/scene.c: an OpenGL program of our own for rt/windows-x64/opengl32.c: what a 64-bit program that draws
// with GLSL shaders asks of it. A 64x48 window; no C runtime of its own (build.sh), every C function from msvcrt.dll.
// Everything is drawn on whole pixels with colours a byte holds exactly, then read back with glReadPixels: one line a
// part, the pixels as rrggbb, the bottom row first as OpenGL counts. What each must print follows from OpenGL's rules alone (expected.txt,
// worked out by hand in the comments here), so the lines are the same on any OpenGL. On the command line:
//   --mistake  only what a program with mistakes is told: a shader that is not GLSL, a varying no vertex shader writes, errors
//              (a run that stops at what the runtime is unsure of stops there)
//   --frames n the last picture is shown n times
#include <windows.h>
#include <GL/gl.h>
enum { W = 64, H = 48 };
int sprintf(char *, const char *, ...); int strcmp(const char *, const char *); int atoi(const char *); char *strstr(const char *, const char *); void *memcpy(void *, const void *, size_t); void *memset(void *, int, size_t);
int _fltused = 0;

static char line[1024];
static void out(const char *s) { DWORD n, l = 0; while (s[l]) l++; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, l, &n, 0); }
static void fail(const char *what) { sprintf(line, "opengl64: %s\n", what); out(line); ExitProcess(1); }
static LRESULT CALLBACK window_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) { return DefWindowProcA(w, m, wp, lp); }

#define FUNCTIONS(F) \
  F(void, glActiveTexture, (GLenum)) F(void, glAttachShader, (GLuint, GLuint)) F(void, glBindAttribLocation, (GLuint, GLuint, const char *)) F(void, glBindBuffer, (GLenum, GLuint)) \
  F(void, glBindFramebuffer, (GLenum, GLuint)) F(void, glBindRenderbuffer, (GLenum, GLuint)) F(void, glBlendFuncSeparate, (GLenum, GLenum, GLenum, GLenum)) \
  F(void, glBufferData, (GLenum, LONG_PTR, const void *, GLenum)) F(void, glBufferSubData, (GLenum, LONG_PTR, LONG_PTR, const void *)) F(GLenum, glCheckFramebufferStatus, (GLenum)) F(void, glCompileShader, (GLuint)) \
  F(GLuint, glCreateProgram, (void)) F(GLuint, glCreateShader, (GLenum)) F(void, glDeleteBuffers, (GLsizei, const GLuint *)) F(void, glDeleteFramebuffers, (GLsizei, const GLuint *)) F(void, glDeleteProgram, (GLuint)) \
  F(void, glDeleteShader, (GLuint)) F(void, glDisableVertexAttribArray, (GLuint)) F(void, glEnableVertexAttribArray, (GLuint)) F(void, glFramebufferRenderbuffer, (GLenum, GLenum, GLenum, GLuint)) \
  F(void, glFramebufferTexture2D, (GLenum, GLenum, GLenum, GLuint, GLint)) F(void, glGenBuffers, (GLsizei, GLuint *)) F(void, glGenFramebuffers, (GLsizei, GLuint *)) F(void, glGenRenderbuffers, (GLsizei, GLuint *)) \
  F(GLint, glGetAttribLocation, (GLuint, const char *)) F(void, glGetProgramInfoLog, (GLuint, GLsizei, GLsizei *, char *)) F(void, glGetProgramiv, (GLuint, GLenum, GLint *)) F(void, glGetShaderInfoLog, (GLuint, GLsizei, GLsizei *, char *)) \
  F(void, glGetShaderiv, (GLuint, GLenum, GLint *)) F(GLint, glGetUniformLocation, (GLuint, const char *)) F(void, glLinkProgram, (GLuint)) F(void, glRenderbufferStorage, (GLenum, GLenum, GLsizei, GLsizei)) \
  F(void, glShaderSource, (GLuint, GLsizei, const char *const *, const GLint *)) F(void, glUniform1i, (GLint, GLint)) F(void, glUniform4f, (GLint, GLfloat, GLfloat, GLfloat, GLfloat)) F(void, glUniform4fv, (GLint, GLsizei, const GLfloat *)) \
  F(void, glUniformMatrix4fv, (GLint, GLsizei, GLboolean, const GLfloat *)) F(void, glUseProgram, (GLuint)) F(void, glVertexAttrib4f, (GLuint, GLfloat, GLfloat, GLfloat, GLfloat)) \
  F(void, glDetachShader, (GLuint, GLuint)) F(void, glDrawRangeElements, (GLenum, GLuint, GLuint, GLsizei, GLenum, const void *)) F(void, glGenerateMipmap, (GLenum)) F(void, glGetActiveAttrib, (GLuint, GLuint, GLsizei, GLsizei *, GLint *, GLenum *, char *)) \
  F(void, glGetActiveUniform, (GLuint, GLuint, GLsizei, GLsizei *, GLint *, GLenum *, char *)) F(void *, glMapBuffer, (GLenum, GLenum)) F(GLboolean, glUnmapBuffer, (GLenum)) F(void, glUniform1f, (GLint, GLfloat)) F(void, glUniform2f, (GLint, GLfloat, GLfloat)) \
  F(void, glUniform3f, (GLint, GLfloat, GLfloat, GLfloat)) F(void, glUniformMatrix2fv, (GLint, GLsizei, GLboolean, const GLfloat *)) F(void, glUniformMatrix3fv, (GLint, GLsizei, GLboolean, const GLfloat *)) F(void, glVertexAttrib3f, (GLuint, GLfloat, GLfloat, GLfloat)) \
  F(GLboolean, glIsRenderbuffer, (GLuint)) F(GLboolean, glIsFramebuffer, (GLuint)) F(void, glGetRenderbufferParameteriv, (GLenum, GLenum, GLint *)) F(void, glGetFramebufferAttachmentParameteriv, (GLenum, GLenum, GLenum, GLint *)) \
  F(void, glFramebufferTexture1D, (GLenum, GLenum, GLenum, GLuint, GLint)) F(void, glFramebufferTexture3D, (GLenum, GLenum, GLenum, GLuint, GLint, GLint)) F(void, glFramebufferTextureLayer, (GLenum, GLenum, GLuint, GLint, GLint)) \
  F(void, glVertexAttribPointer, (GLuint, GLint, GLenum, GLboolean, GLsizei, const void *)) F(BOOL, wglSwapIntervalEXT, (int)) F(const char *, wglGetExtensionsStringARB, (HDC))
#define F(R, n, A) static R (APIENTRY *n##_) A;
FUNCTIONS(F)
#undef F
#define F(R, n, A) {#n, (void **)&n##_},
static const struct { const char *name; void **at; } functions[] = {FUNCTIONS(F)};
#undef F

// ---- what everything is drawn with: a place in pixels from the target's bottom left, a colour, a texture's coordinate ----
typedef struct { float tex[2], color[4], pos[3]; } Vertex;   // 36 bytes
static const char vs_text[] =
  "#version 120\n"
  "attribute vec3 aPlace;\nattribute vec4 aColor;\nattribute vec2 aTex;\nuniform mat4 uTurn;\nvarying vec4 color;\nvarying vec2 at;\n"
  "void main() { gl_Position = uTurn * vec4(aPlace, 1.0); color = aColor; at = aTex; }\n";
static const char fs_text[] =
  "#version 120\n"
  "varying vec4 color;\nvarying vec2 at;\nuniform sampler2D uImage;\nuniform vec4 uTint;\n"
  "void main() { gl_FragColor = texture2D(uImage, at) * color * uTint; }\n";
static GLint u_turn, u_image, u_tint; static GLuint white; static HWND hwnd; static HDC dc;
static GLuint shader(GLenum kind, const char *text) {
  GLuint s = glCreateShader_(kind); GLint ok = 0; glShaderSource_(s, 1, &text, 0); glCompileShader_(s); glGetShaderiv_(s, 0x8B81, &ok);
  if (!ok) { char log[300]; glGetShaderInfoLog_(s, sizeof log, 0, log); out(log); fail("a shader does not compile"); }
  return s;
}
static void size_is(int w, int h) {   // the target's size: a place in pixels to -1 .. 1, the depth 0 .. 1 nearer first
  float m[16] = {2.0f / w, 0, 0, 0, 0, 2.0f / h, 0, 0, 0, 0, 2, 0, -1, -1, -1, 1};
  glUniformMatrix4fv_(u_turn, 1, GL_FALSE, m); glViewport(0, 0, w, h);
}
static Vertex vertex(float x, float y, float z, unsigned rgba, float s, float t) {
  Vertex v = {{s, t}, {(rgba >> 24) / 255.0f, (rgba >> 16 & 255) / 255.0f, (rgba >> 8 & 255) / 255.0f, (rgba & 255) / 255.0f}, {x, y, z}}; return v;
}
static void arrays(const Vertex *v) { glVertexAttribPointer_(0, 3, GL_FLOAT, GL_FALSE, sizeof *v, v->pos); glVertexAttribPointer_(1, 4, GL_FLOAT, GL_FALSE, sizeof *v, v->color); glVertexAttribPointer_(2, 2, GL_FLOAT, GL_FALSE, sizeof *v, v->tex); }
// a rectangle as a strip, counterclockwise; the texture's t = 0 at its bottom
static void rect(float x0, float y0, float x1, float y1, float z, unsigned rgba) {
  Vertex v[4] = {vertex(x0, y0, z, rgba, 0, 0), vertex(x1, y0, z, rgba, 1, 0), vertex(x0, y1, z, rgba, 0, 1), vertex(x1, y1, z, rgba, 1, 1)};
  arrays(v); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}
static unsigned pixel(int x, int y) { unsigned char p[4] = {1, 2, 3, 4}; glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, p); return (unsigned)p[0] << 16 | p[1] << 8 | p[2]; }
static void pixels(const char *part, int n, const int (*at)[2]) {
  int k = sprintf(line, "opengl64: %s:", part); for (int i = 0; i < n; i++) k += sprintf(line + k, " %06x", pixel(at[i][0], at[i][1])); sprintf(line + k, "\n"); out(line);
}
#define PIXELS(part, ...) do { static const int at_[][2] = {__VA_ARGS__}; pixels(part, sizeof at_ / sizeof *at_, at_); } while (0)
static GLuint texture(int w, int h, GLint internal, GLenum format, const void *data, GLint filter) {
  GLuint t; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t); glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, 0x812F); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, 0x812F);
  glTexImage2D(GL_TEXTURE_2D, 0, internal, w, h, 0, format, GL_UNSIGNED_BYTE, data); return t;
}
static void clear(float r, float g, float b) { glClearColor(r, g, b, 1); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT); }

static GLuint link(const char *vt, const char *ft);
static void mistakes(void) {
  char log[200] = ""; GLint ok = 7, n = 0; GLuint s = glCreateShader_(0x8B30), v = shader(0x8B31, "void main() { gl_Position = vec4(0.0); }"), p = glCreateProgram_(), f; const char *bad = "void main() {\n  gl_FragColor = nothing;\n}\n";
  glShaderSource_(s, 1, &bad, 0); glCompileShader_(s); glGetShaderiv_(s, 0x8B81, &ok); glGetShaderiv_(s, 0x8B84, &n); glGetShaderInfoLog_(s, sizeof log, 0, log);
  sprintf(line, "opengl64: a mistake: compiled %d, a log %d, line 2 %d\n", ok, n > 1, strstr(log, "0:2:") != 0); out(line);
  f = shader(0x8B30, "varying vec2 lost;\nvoid main() { gl_FragColor = vec4(lost, 0.0, 1.0); }"); glAttachShader_(p, v); glAttachShader_(p, f); glLinkProgram_(p); ok = 7; glGetProgramiv_(p, 0x8B82, &ok); glGetProgramInfoLog_(p, sizeof log, &n, log);
  glUseProgram_(p); GLenum e = glGetError(); sprintf(line, "opengl64: a program that does not link: linked %d, a log %d, used %04x\n", ok, n > 0, e); out(line);
  static float none[12]; Vertex *nowhere = (Vertex *)none; arrays(nowhere); for (int i = 0; i < 3; i++) glEnableVertexAttribArray_(i); glUseProgram_(link(vs_text, fs_text)); glDrawArrays(GL_TRIANGLES, 0, 60000000); GLenum large = glGetError();
  sprintf(line, "opengl64: a draw too large: %04x, then %04x\n", large, glGetError()); out(line);
  glEnable(0x1234); glDepthFunc(1); GLenum a = glGetError(); glViewport(0, 0, -1, 1); GLenum b = glGetError(); glUseProgram_(0); glUniform1i_(0, 0); GLenum d = glGetError(), z = glGetError();
  sprintf(line, "opengl64: errors %04x %04x %04x %04x; no function %d\n", a, b, d, z, wglGetProcAddress("glNoSuchThing") == 0); out(line);
}

// ---- --more: what a second look found (expected-more.txt) ----
static GLuint link(const char *vt, const char *ft) {   // the attributes at 0, 1, 2; 0: refused
  GLuint p = glCreateProgram_(), v = glCreateShader_(0x8B31), f = glCreateShader_(0x8B30); GLint ok = 0; glShaderSource_(v, 1, &vt, 0); glCompileShader_(v); glShaderSource_(f, 1, &ft, 0); glCompileShader_(f);
  glAttachShader_(p, v); glAttachShader_(p, f); glBindAttribLocation_(p, 0, "aPlace"); glBindAttribLocation_(p, 1, "aColor"); glBindAttribLocation_(p, 2, "aTex"); glLinkProgram_(p); glGetProgramiv_(p, 0x8B82, &ok); glDeleteShader_(v); glDeleteShader_(f);
  if (!ok) { char log[300]; glGetProgramInfoLog_(p, sizeof log, 0, log); sprintf(line, "opengl64: not linked: %s", log); out(line); glDeleteProgram_(p); return 0; }
  return p;
}
static void use(GLuint p) {
  glUseProgram_(p); u_turn = glGetUniformLocation_(p, "uTurn"); u_image = glGetUniformLocation_(p, "uImage"); u_tint = glGetUniformLocation_(p, "uTint"); glUniform1i_(u_image, 0); glUniform4f_(u_tint, 1, 1, 1, 1); for (int i = 0; i < 3; i++) glEnableVertexAttribArray_(i);
}
static unsigned rgba(int x, int y) { unsigned char p[4] = {1, 2, 3, 4}; glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, p); return (unsigned)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static void filter(GLint min, GLint mag) { glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, min); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, mag); }
#define SAY(...) do { sprintf(line, "opengl64: " __VA_ARGS__); out(line); } while (0)
enum { NEAREST_LEVEL = 0x2700, BETWEEN_LEVELS = 0x2703, FBO = 0x8D40 };
static const unsigned char one[4] = {255, 255, 255, 255};

// Statements that set `ok`, each a program of its own that draws green when it is so. f, i, on, v2 to v4 and the matrices are uniforms
// whose values no compiler knows: 2.0, 3, true, (1, 2), (1, 2, 3), (1, 2, 3, 4), and the matrices' numbers from 1 on, column by column.
// The coordinate `at` is (17/32, 17/32) at the middle of the pixel read, and within 1/64 of that where the host draws it larger
static const struct { const char *name, *text; } shaders[] = {
  {"precedence", "ok = 8.0 - 4.0 - f == 2.0 && f + 3.0 * f == 8.0 && 16.0 / 4.0 / f == 2.0 && -f * 3.0 == -6.0;"}, {"ints", "ok = i / 2 == 1 && -i / 2 == -1 && i * 2 - 1 == 5;"}, {"int to float", "float a = i; ok = a / 2 == 1.5 && f * 3 == 6.0 && vec2(i, 1) == vec2(3.0, 1.0);"},
  {"and before xor before or", "bool a = on || on ^^ on && !on, b = !on && on || on; ok = a && b && !(on ^^ on);"}, {"compared", "ok = f < 3.0 && f <= 2.0 && !(f > 2.0) && f >= 2.0 && f != 1.0 && v2 == vec2(1.0, 2.0) && v2 != vec2(1.0, 1.0);"},
  {"chosen", "ok = (on ? f : 1.0) == 2.0 && (!on ? 1 : f) == 2.0 && (f > 3.0 ? 1.0 : f > 1.0 ? 5.0 : 6.0) == 5.0;"}, {"swizzles", "vec4 a = v4.wzyx; ok = a == vec4(4.0, 3.0, 2.0, 1.0) && v4.rgba == v4.stpq && v3.zz == vec2(3.0) && v2.yxyx == vec4(2.0, 1.0, 2.0, 1.0);"},
  {"swizzles of swizzles", "vec4 a = v4; ok = v4.wzy.zx == vec2(2.0, 4.0) && v4.bgr.rgb.g == 2.0 && (v4.yzw).yx == vec2(3.0, 2.0); a.zyx.xz = vec2(7.0, 8.0); a.xyzw.w = 9.0; ok = ok && a == vec4(8.0, 2.0, 7.0, 9.0);"},
  {"a swizzle assigned", "vec4 a = v4; a.xy = a.yx; a.zw *= 2.0; a.w -= f; a[1] = 5.0; a[i] += 1.0; ok = a == vec4(2.0, 5.0, 6.0, 7.0);"}, {"made of parts", "ok = vec4(v2, v3) == vec4(1.0, 2.0, 1.0, 2.0) && vec3(f) == vec3(2.0, 2.0, 2.0) && vec2(v4) == v2 && vec3(v4.yz, 7).z == 7.0 && float(v3) == 1.0 && int(2.75 * f) == 5 && int(-f * 0.75) == -1 && float(on) == 1.0 && !bool(0.0);"},
  {"a matrix's columns", "ok = m2[0] == vec2(1.0, 2.0) && m2[1][0] == 3.0 && m3[2] == vec3(7.0, 8.0, 9.0) && m4[3].x == 13.0 && m4[i][i] == 16.0;"}, {"a matrix and a vector", "ok = m2 * vec2(1.0, 0.0) == vec2(1.0, 2.0) && vec2(1.0, 0.0) * m2 == vec2(1.0, 3.0) && m2 * v2 == vec2(7.0, 10.0) && v2 * m2 == vec2(5.0, 11.0);"},
  {"matrices multiplied", "mat2 a = m2 * mat2(0.0, 1.0, 1.0, 0.0), b = m2; b *= mat2(2.0); ok = a[0] == vec2(3.0, 4.0) && a[1] == vec2(1.0, 2.0) && b[1] == vec2(6.0, 8.0);"}, {"matrices and numbers", "mat2 a = m2 + m2, b = m2 / f, c = -m2, d = m2 - mat2(1.0); ok = a[1].y == 8.0 && b[0] == vec2(0.5, 1.0) && c[1].x == -3.0 && d[0] == vec2(0.0, 2.0) && d[1] == vec2(3.0, 3.0);"},
  {"a matrix of numbers and vectors", "mat2 a = mat2(f, v2, 5), b = mat2(v3, 4.0), g = mat2(v3, v3), h = mat2(v2, f, v2); mat3 d = mat3(1.0, 0.0, 0.0, v3, v2, f); mat4 e = mat4(f, 0, 0, 0, v4, v4, v3, on); ok = a[0] == vec2(2.0, 1.0) && a[1] == vec2(2.0, 5.0) && b[1] == vec2(3.0, 4.0) && g[1] == vec2(3.0, 1.0) && h[1] == vec2(2.0, 1.0) && d[1] == v3 && d[2] == vec3(1.0, 2.0, 2.0) && e[1] == v4 && e[3] == vec4(1.0, 2.0, 3.0, 1.0);"},
  {"a matrix of a matrix", "mat3 a = mat3(m4); mat2 b = mat2(m3); ok = a[1] == vec3(5.0, 6.0, 7.0) && b[1] == vec2(4.0, 5.0);"}, {"a matrix's part assigned", "mat3 a = m3; a[1] = v3; a[2][0] = 0.0; a[0].yz = v2; ok = a[0] == vec3(1.0, 1.0, 2.0) && a[1] == v3 && a[2] == vec3(0.0, 8.0, 9.0);"},
  {"mod, floor, fract", "ok = mod(-1.0, 3.0) == 2.0 && mod(v2, f) == vec2(1.0, 0.0) && mod(-f, vec2(3.0)[0]) == 1.0 && floor(-0.5 * f - 0.5) == -2.0 && ceil(f + 0.5) == 3.0 && fract(-0.25 * f) == 0.5;"}, {"min, max, clamp, step", "ok = min(v2, 1.5) == vec2(1.0, 1.5) && max(v3, f) == vec3(2.0, 2.0, 3.0) && clamp(v4, 2.0, 3.0) == vec4(2.0, 2.0, 3.0, 3.0) && step(f, v3) == vec3(0.0, 1.0, 1.0) && step(2.0, f) == 1.0 && abs(-f) == 2.0 && sign(-f) == -1.0;"},
  {"mix, smoothstep", "ok = mix(v2, v2 * 3.0, 0.5) == vec2(2.0, 4.0) && mix(1.0, 3.0, f) == 5.0 && smoothstep(1.0, 3.0, f) == 0.5 && smoothstep(0.0, 1.0, f) == 1.0;"}, {"near", "ok = near(sin(radians(90.0) * f * 0.5), 1.0) && near(cos(f * 0.0), 1.0) && near(degrees(atan(f, f)) / 45.0, 1.0) && near(degrees(atan(-f, -f)) / 45.0, -3.0) && near(degrees(atan(f * 0.5)) / 45.0, 1.0) && near(degrees(acos(f - 2.0)) / 45.0, 2.0);"},
  {"powers", "ok = near(pow(f, 3.0), 8.0) && near(exp2(f), 4.0) && near(log2(f * 4.0), 3.0) && near(exp(log(f)), 2.0) && near(sqrt(f * 8.0), 4.0) && near(inversesqrt(f * 2.0), 0.5);"}, {"geometry", "ok = dot(v3, v3) == 14.0 && near(length(vec2(3.0, 2.0 * f)), 5.0) && near(distance(v2, vec2(4.0, 6.0)), 5.0) && cross(vec3(1.0, 0.0, 0.0), vec3(0.0, f, 0.0)) == vec3(0.0, 0.0, 2.0) && near(normalize(vec2(0.0, f)).y, 1.0) && reflect(vec2(f, -1.0), vec2(0.0, 1.0)) == vec2(2.0, 1.0);"},
  {"loops", "int n = 0; float a = 0.0; for (int k = 0; k < 10; k++) { if (k == i) continue; if (k > 5) break; a += float(k); } while (n < 4) n += 2; for (n = n; n > 1; --n) a *= 2.0; ok = a == 96.0 && n == 1;"}, {"names in blocks", "float a = 1.0; { float a = 2.0; a = 3.0; } if (on) { float a = a + 1.0; ok = a == 2.0; } ok = ok && a == 1.0;"},
  {"if, else", "ok = false; if (!on) ok = false; else if (f > 5.0) ok = false; else ok = true; if (f < 0.0) discard;"}, {"names of WGSL's", "float let = 1.0, fn = 2.0, var = 3.0, loop = 4.0, vec2f = 5.0, ptr = 6.0; ok = let + fn + var + loop + vec2f + ptr == 21.0;"},
  {"constants outside", "ok = HALF * 4.0 == TWO && half_ + THREE == 3.5 && up.y == 1.0 && later == 4.0;"}, {"constants WGSL refuses", "float a = 1.0 / 0.0, b = clamp(f, 3.0, 1.0), c = smoothstep(1.0, 0.0, at.x), d = log(0.0) + pow(0.0, -1.0), e = 1e38 * 1e38, g = 1.0 / none + 1.0 / (true ? 0.0 : 1.0) + 1.0 / float(1.0 < 0.5) + 1.0 / float(false && on); mat2 h = mat2(1e30) * 1e30; ok = 3.4028235e38 > f && 1.0 / 4.0 == 0.25 && (a > 1.0 || a <= 1.0 || b > c || d > e || g > 0.0 || on);"},
  {"never written", "ok = true; /* `lost` is declared, and nothing reads it */"}, {"derived", "vec2 a = fract(at * 64.0 + v2); ok = texture2D(uImage, at) == vec4(1.0) && texture2D(uImage, a, 1.0).a == 1.0;"},
  {"interpolated", "vec3 d = abs(vec3(at, color.r) - 0.53125); ok = max(d.x, max(d.y, d.z)) < 0.016 && color.a == 1.0;"}, {"through the vertex stage", "ok = near(sent.x, 7.0) && near(sent.y, 10.0) && near(sent.z, 2.0) && near(sent.w, 6.0);"},
};
static const char more_vs[] =
  "#version 120\n#ifdef GL_ES\nprecision mediump float;\n#endif\n#define ONE 1.0\n"
  "attribute vec3 aPlace;\nattribute vec4 aColor;\nattribute vec2 aTex;\nuniform mat4 uTurn, m4;\nuniform mat2 m2;\nuniform vec2 v2;\nuniform float f;\nvarying vec4 color;\nvarying vec2 at;\nvarying vec4 sent;\n"
  "void main() { gl_Position = uTurn * vec4(aPlace, ONE); color = vec4(aTex.x, aColor.gba); at = aTex; sent.xy = m2 * v2; sent.wz = vec2(m4[1].y, f); }\n";
static const char more_fs[] =
  "#version 120\n#define TWO (HALF * float(FOUR))\n#define HALF 0.5\n#define FOUR 4\n#if FOUR == 4 && defined(TWO) && __VERSION__ == 120\nvarying vec4 color;\nvarying vec2 at;\n#else\n#error no\n#endif\n"
  "varying vec4 sent; varying vec3 lost;\nuniform sampler2D uImage;\nuniform vec4 uTint;\nuniform float f; uniform int i; uniform bool on; uniform vec2 v2; uniform vec3 v3; uniform vec4 v4; uniform mat2 m2; uniform mat3 m3; uniform mat4 m4;\n"
  "const float half_ = 0.5, THREE = 3, none = 0.0; const vec3 up = vec3(0, 1, 0); float later = f * 2.0;\n";
static char text[8192];
static void meaning(void) {
  float m[16]; for (int k = 0; k < 16; k++) m[k] = (float)(k + 1);
  int right = 0, n = sizeof shaders / sizeof *shaders; char wrong[600] = "";
  for (int k = 0; k < n; k++) {
    char *q = text + sprintf(text, "%s", more_fs); q += sprintf(q, "void main() {\n  bool ok = false;\n  ");
    for (const char *a = shaders[k].text; *a; ) {   // near(a, b) is written out: functions are not translated
      if (strncmp(a, "near(", 5)) { *q++ = *a++; continue; }
      const char *s = a += 5, *comma = 0; int deep = 1; for (; deep; a++) { if (*a == '(') deep++; else if (*a == ')') deep--; else if (*a == ',' && deep == 1) comma = a; }
      q += sprintf(q, "(abs((%.*s) - (%.*s)) < 0.001)", (int)(comma - s), s, (int)(a - 1 - comma - 1), comma + 1);
    }
    sprintf(q, "\n  gl_FragColor = (ok ? vec4(0.0, 1.0, 0.0, 1.0) : vec4(1.0, 0.0, 0.0, 1.0)) * uTint;\n}\n");
    GLuint p = link(more_vs, text); unsigned got = 0;
    if (p) {
      use(p); size_is(W, H); glUniform1f_(glGetUniformLocation_(p, "f"), 2); glUniform1i_(glGetUniformLocation_(p, "i"), 3); glUniform1i_(glGetUniformLocation_(p, "on"), 1);
      glUniform2f_(glGetUniformLocation_(p, "v2"), 1, 2); glUniform3f_(glGetUniformLocation_(p, "v3"), 1, 2, 3); glUniform4f_(glGetUniformLocation_(p, "v4"), 1, 2, 3, 4);
      glUniformMatrix2fv_(glGetUniformLocation_(p, "m2"), 1, 0, m); glUniformMatrix3fv_(glGetUniformLocation_(p, "m3"), 1, 0, m); glUniformMatrix4fv_(glGetUniformLocation_(p, "m4"), 1, 0, m);
      clear(0, 0, 1); rect(0, 0, 16, 16, 0, 0xFFFFFFFF); got = pixel(8, 8); glUseProgram_(0); glDeleteProgram_(p);
    }
    if (got == 0x00FF00) right++; else if (strlen(wrong) < 500) sprintf(wrong + strlen(wrong), " [%s: %06x]", shaders[k].name, got);
  }
  SAY("shaders: %d of %d right%s\n", right, n, wrong);
}
static HGLRC rc_b; static HDC dc_b;
static DWORD WINAPI beside(void *p) {   // the other context, on a thread of its own at the same time
  (void)p; int bad = !wglMakeCurrent(dc_b, rc_b); for (int k = 0; k < 12; k++) { clear(0, 0, 0); for (int j = 0; j < 8; j++) rect((float)j * 2, 0, (float)j * 2 + 2, 8, 0, 0x00FF00FF); bad += pixel(4, 4) != 0x00FF00 || pixel(20, 20) != 0; }
  wglMakeCurrent(0, 0); return (DWORD)bad;
}
static DWORD WINAPI leaves(void *rc) { return !wglMakeCurrent(dc, rc); }   // ends with the context current
static DWORD WINAPI shows(void *d) { return SwapBuffers(d); }   // a thread with no context: the DC says which picture
static void second(HINSTANCE hi, HWND other, HGLRC rc_a) {
  PIXELFORMATDESCRIPTOR pfd = {0}; pfd.nSize = sizeof pfd; pfd.nVersion = 1; pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER; pfd.cColorBits = 24;
  GLuint pa = link(vs_text, fs_text); use(pa); white = texture(1, 1, GL_RGBA, GL_RGBA, one, GL_NEAREST);
  // two contexts, each with a window, on this thread in turn: neither draws into the other's
  dc_b = GetDC(other); SetPixelFormat(dc_b, 1, &pfd); rc_b = wglCreateContext(dc_b); size_is(W, H); clear(0, 0, 0); rect(0, 0, 16, 16, 0, 0xFF0000FF); GLint ta = u_turn, ia = u_image, na = u_tint;
  wglMakeCurrent(dc_b, rc_b); GLuint pb = link(vs_text, fs_text); use(pb); texture(1, 1, GL_RGBA, GL_RGBA, one, GL_NEAREST); size_is(32, 32); clear(0, 0, 0); rect(0, 0, 8, 8, 0, 0x00FF00FF);
  wglMakeCurrent(dc, rc_a); rect(32, 32, 48, 48, 0, 0xFFFFFFFF); PIXELS("one context", {8, 8}, {40, 40}, {60, 10}, {4, 40}); wglMakeCurrent(dc_b, rc_b); PIXELS("the other", {4, 4}, {20, 20}, {8, 8}); rect(8, 8, 16, 16, 0, 0x0000FFFF);
  { HANDLE t = CreateThread(0, 0, shows, dc_b, 0, 0); DWORD shown = 7; WaitForSingleObject(t, INFINITE); GetExitCodeThread(t, &shown); CloseHandle(t); SAY("shown by a thread without a context: %d\n", (int)shown); }
  wglMakeCurrent(dc, rc_a); rect(0, 32, 16, 48, 0, 0xFFFF00FF); PIXELS("after a swap", {8, 8}, {40, 40}, {8, 40}); wglMakeCurrent(dc_b, rc_b); PIXELS("the other's", {4, 4}, {12, 12}, {20, 20}); wglMakeCurrent(dc, rc_a);
  u_turn = ta; u_image = ia; u_tint = na; DWORD bad = 99; HANDLE h = CreateThread(0, 0, beside, 0, 0, 0); int mine = 0;
  for (int k = 0; k < 12; k++) { clear(0, 0, 0); for (int j = 0; j < 8; j++) rect((float)(32 + 2 * j), 32, (float)(34 + 2 * j), 48, 0, 0xFFFFFFFF); mine += pixel(40, 40) != 0xFFFFFF || pixel(4, 4) != 0; }
  WaitForSingleObject(h, INFINITE); GetExitCodeThread(h, &bad); SAY("on two threads: wrong %d and %d\n", mine, (int)bad);
  // a third context on the first one's window: they share the window's picture, not each other's; one context on two windows leaves each its own
  { HGLRC third = wglCreateContext(dc); clear(1, 0, 0); wglMakeCurrent(dc, third); unsigned a = pixel(1, 1); glClearColor(0, 1, 0, 1); glClear(GL_COLOR_BUFFER_BIT); wglMakeCurrent(dc, rc_a); unsigned b = pixel(1, 1); wglMakeCurrent(dc_b, rc_a); glClearColor(0, 0, 1, 1); glClear(GL_COLOR_BUFFER_BIT); unsigned d = pixel(1, 1);
    wglMakeCurrent(dc, rc_a); unsigned e = pixel(1, 1); wglMakeCurrent(0, 0); HANDLE left = CreateThread(0, 0, leaves, third, 0, 0); WaitForSingleObject(left, INFINITE); int again = wglMakeCurrent(dc, third); wglMakeCurrent(dc, rc_a); SAY("one window: %06x %06x, two: %06x %06x; from a thread that ended %d, deleted %d\n", a, b, d, e, again, wglDeleteContext(third)); }
  // the far end of the depth range first: what was farther is nearer
  glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LESS); clear(0, 0, 0); glDepthRange(1, 0); rect(0, 0, 8, 8, 0.75f, 0x00FF00FF); rect(0, 0, 8, 8, 0.25f, 0xFF0000FF); glDepthRange(0.75, 0.5); rect(8, 0, 16, 8, 1, 0x00FF00FF); glDepthRange(0, 1); rect(8, 0, 16, 8, 0.5625f, 0xFF0000FF); rect(12, 0, 16, 8, 0.4375f, 0x0000FFFF);
  PIXELS("depth turned", {4, 4}, {9, 4}, {13, 4}); glDisable(GL_DEPTH_TEST);
  // a GL_RGB texture has no alpha: it reads as 1 whatever is drawn or cleared
  GLuint fbo, im = texture(8, 8, GL_RGB, GL_RGB, 0, GL_NEAREST); glGenFramebuffers_(1, &fbo); glBindFramebuffer_(FBO, fbo); glFramebufferTexture2D_(FBO, 0x8CE0, GL_TEXTURE_2D, im, 0); unsigned none = rgba(0, 0) & 255; glClearColor(1, 0, 0, 0); glClear(GL_COLOR_BUFFER_BIT); unsigned cleared = rgba(1, 1);
  glBindTexture(GL_TEXTURE_2D, white); size_is(8, 8); rect(0, 0, 4, 8, 0, 0x00FF0033); unsigned drawn = rgba(1, 1); glEnable(GL_BLEND); glBlendFunc(0x304, GL_ZERO); rect(4, 0, 8, 8, 0, 0x0000FFFF); glDisable(GL_BLEND); SAY("no alpha: %02x %08x %08x %08x\n", none, cleared, drawn, rgba(5, 1));
  glBindFramebuffer_(FBO, 0); glBindTexture(GL_TEXTURE_2D, im); size_is(W, H); clear(1, 1, 1); glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); rect(0, 0, 8, 8, 0, 0xFFFFFFFF); glDisable(GL_BLEND); PIXELS("no alpha, blended", {1, 1}, {5, 1});
  // a scissor to the end of all numbers; a texture's name given again is not in the framebuffer the first was in; an attribute nothing reads needs no array
  { clear(0, 0, 0); glEnable(GL_SCISSOR_TEST); glScissor(8, 8, 0x7FFFFFFF, 0x7FFFFFFF); glClearColor(1, 1, 1, 1); glClear(GL_COLOR_BUFFER_BIT); glDisable(GL_SCISSOR_TEST); unsigned a = pixel(7, 7), b = pixel(60, 40); GLuint gone = texture(2, 2, GL_RGBA, GL_RGBA, 0, GL_NEAREST), fresh; glBindFramebuffer_(FBO, fbo); glFramebufferTexture2D_(FBO, 0x8CE0, GL_TEXTURE_2D, gone, 0); glBindFramebuffer_(FBO, 0);
    glDeleteTextures(1, &gone); fresh = texture(2, 2, GL_RGBA, GL_RGBA, 0, GL_NEAREST); glBindFramebuffer_(FBO, fbo); GLenum st = glCheckFramebufferStatus_(FBO); glBindFramebuffer_(FBO, 0); GLuint p = link("attribute vec3 aPlace; attribute vec4 aColor; uniform mat4 uTurn; void main() { gl_Position = uTurn * vec4(aPlace, 1.0); }", "void main() { gl_FragColor = vec4(1.0, 0.0, 1.0, 1.0); }"), small;
    use(p); while (glGetError()) {} size_is(W, H); Vertex v[3] = {vertex(0, 0, 0, 0, 0, 0), vertex(16, 0, 0, 0, 0, 0), vertex(0, 16, 0, 0, 0, 0)}; arrays(v); glGenBuffers_(1, &small); glBindBuffer_(0x8892, small); glBufferData_(0x8892, 4, v, 0x88E4); glVertexAttribPointer_(1, 4, GL_FLOAT, GL_FALSE, 0, 0); glBindBuffer_(0x8892, 0); glDrawArrays(GL_TRIANGLES, 0, 3);
    SAY("edges: %06x %06x, a name given again %d %04x, unread %d %06x\n", a, b, fresh == gone, st, glGetAttribLocation_(p, "aColor"), pixel(2, 2)); use(pa); size_is(W, H); }
  // luminance keeps the red; a framebuffer of it is not supported
  static const unsigned char l4[4] = {10, 20, 30, 40}; GLuint lum = texture(1, 1, GL_LUMINANCE, GL_RGBA, l4, GL_NEAREST); clear(0, 0, 1); rect(0, 0, 8, 8, 0, 0xFFFFFFFF); glBindFramebuffer_(FBO, fbo); glFramebufferTexture2D_(FBO, 0x8CE0, GL_TEXTURE_2D, lum, 0); GLenum st = glCheckFramebufferStatus_(FBO); glBindFramebuffer_(FBO, 0); SAY("luminance: %06x, into it %04x\n", pixel(1, 1), st);
  // a texture given pixels, read and drawn into: they stay
  static const unsigned char four[16] = {255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 51}; GLuint q = texture(2, 2, GL_RGBA, GL_RGBA, four, GL_NEAREST); glBindFramebuffer_(FBO, fbo); glFramebufferTexture2D_(FBO, 0x8CE0, GL_TEXTURE_2D, q, 0);
  unsigned r0 = rgba(0, 0), r1 = rgba(1, 0), r2 = rgba(0, 1), r3 = rgba(1, 1); glBindTexture(GL_TEXTURE_2D, white); size_is(2, 2); rect(0, 0, 1, 1, 0, 0x808080FF); SAY("a texture read: %08x %08x %08x %08x, drawn into %08x %08x\n", r0, r1, r2, r3, rgba(0, 0), rgba(1, 1)); glBindFramebuffer_(FBO, 0);
  // mipmaps: 4x4 red, 2x2 green, 1x1 blue; a rectangle of as many pixels reads each. Without the last level it is not complete: black, but complete to level 1
  unsigned char red[64], green[16]; for (int i = 0; i < 64; i++) red[i] = i % 4 == 0 || i % 4 == 3 ? 255 : 0; for (int i = 0; i < 16; i++) green[i] = i % 4 == 1 || i % 4 == 3 ? 255 : 0; static const unsigned char blue[4] = {0, 0, 255, 255};
  texture(4, 4, GL_RGBA, GL_RGBA, red, GL_NEAREST); filter(NEAREST_LEVEL, GL_NEAREST); glTexImage2D(GL_TEXTURE_2D, 1, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, green); size_is(W, H); clear(1, 1, 1); rect(0, 0, 4, 4, 0, 0xFFFFFFFF); glTexParameteri(GL_TEXTURE_2D, 0x813D, 1); rect(8, 0, 10, 2, 0, 0xFFFFFFFF); rect(12, 0, 13, 1, 0, 0xFFFFFFFF);
  glTexParameteri(GL_TEXTURE_2D, 0x813D, 1000); glTexImage2D(GL_TEXTURE_2D, 2, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, blue); rect(16, 0, 20, 4, 0, 0xFFFFFFFF); rect(24, 0, 26, 2, 0, 0xFFFFFFFF); rect(28, 0, 29, 1, 0, 0xFFFFFFFF); rect(32, 0, 48, 16, 0, 0xFFFFFFFF); PIXELS("levels", {1, 1}, {8, 0}, {12, 0}, {17, 1}, {24, 0}, {28, 0}, {40, 8});
  // made here: columns of 0, 40, 80, 120 are 20 and 100, then 60. As a program asks once, and with GL_GENERATE_MIPMAP at each write. (A filter without mipmaps reads the first
  // level: made smaller by GL_NEAREST the third column, 80, whatever makes it larger)
  unsigned char col[64]; for (int i = 0; i < 64; i++) col[i] = i % 4 == 3 ? 255 : (unsigned char)(i / 4 % 4 * 40); texture(4, 4, GL_RGBA, GL_RGBA, col, GL_NEAREST); filter(NEAREST_LEVEL, GL_NEAREST); glGenerateMipmap_(GL_TEXTURE_2D); clear(1, 1, 1); rect(0, 0, 4, 4, 0, 0xFFFFFFFF); rect(8, 0, 10, 2, 0, 0xFFFFFFFF); rect(12, 0, 13, 1, 0, 0xFFFFFFFF); filter(GL_NEAREST, GL_LINEAR); rect(14, 0, 15, 1, 0, 0xFFFFFFFF);
  PIXELS("made", {0, 0}, {3, 3}, {8, 0}, {9, 1}, {12, 0}, {14, 0}); GLuint own = texture(4, 4, GL_RGB, GL_RGBA, 0, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, 0x8191, 1); filter(NEAREST_LEVEL, GL_NEAREST); glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 4, 4, GL_RGBA, GL_UNSIGNED_BYTE, red); rect(16, 0, 18, 2, 0, 0xFFFFFFFF); glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 4, 4, GL_RGBA, GL_UNSIGNED_BYTE, col); rect(20, 0, 22, 2, 0, 0xFFFFFFFF); PIXELS("made at a write", {16, 0}, {20, 0}, {21, 0});
  // of a texture that was drawn into, and of 5x3 texels
  glBindFramebuffer_(FBO, fbo); glFramebufferTexture2D_(FBO, 0x8CE0, GL_TEXTURE_2D, own, 0); glClearColor(0.2f, 0.4f, 0.6f, 1); glClear(GL_COLOR_BUFFER_BIT); glBindFramebuffer_(FBO, 0); glGenerateMipmap_(GL_TEXTURE_2D); size_is(W, H); clear(1, 1, 1); rect(0, 0, 1, 1, 0, 0xFFFFFFFF);
  unsigned char odd[60]; for (int i = 0; i < 60; i++) odd[i] = (unsigned char)(i % 4 * 51); texture(5, 3, GL_RGB, GL_RGBA, odd, GL_LINEAR); filter(BETWEEN_LEVELS, GL_LINEAR); glGenerateMipmap_(GL_TEXTURE_2D); rect(8, 0, 9, 1, 0, 0xFFFFFFFF); rect(12, 0, 15, 2, 0, 0xFFFFFFFF); PIXELS("made of others", {0, 0}, {8, 0}, {13, 1});
  // many: 180,000 vertices, then 1,200,000 indices, more than the buffers begin with
  glBindTexture(GL_TEXTURE_2D, white); clear(0, 0, 0); { int n = 180000; Vertex *v = HeapAlloc(GetProcessHeap(), 8, (size_t)n * sizeof *v); for (int i = 0; i < n; i++) v[i] = vertex(i % 3 == 1 ? 16 : 0, i % 3 == 2 ? 16 : 0, 0, i < n - 3 ? 0xFF0000FF : 0x00FF00FF, 0, 0); arrays(v); glDrawArrays(GL_TRIANGLES, 0, n); unsigned a = pixel(2, 2);
    int m = 1200000; unsigned *ix = HeapAlloc(GetProcessHeap(), 8, (size_t)m * 4); for (int i = 0; i < m; i++) ix[i] = (unsigned)(i < m - 3 ? n - 3 + i % 3 : i % 3); glDrawRangeElements_(GL_TRIANGLES, 0, (GLuint)n - 1, m, GL_UNSIGNED_INT, ix); SAY("many: %06x %06x\n", a, pixel(2, 2)); }
  // a link that fails leaves the program in use as it was, and one that is deleted while in use draws until another is
  { GLuint p = glCreateProgram_(), v = shader(0x8B31, vs_text), f = shader(0x8B30, fs_text), wrong = shader(0x8B30, "varying vec3 at;\nvoid main() { gl_FragColor = vec4(at, 1.0); }"); GLint l = 7, l2 = 7, gone = 0; glAttachShader_(p, v); glAttachShader_(p, f); glBindAttribLocation_(p, 0, "aPlace"); glBindAttribLocation_(p, 1, "aColor"); glBindAttribLocation_(p, 2, "aTex"); glLinkProgram_(p); use(p); size_is(W, H);
    glDetachShader_(p, f); glAttachShader_(p, wrong); glLinkProgram_(p); glGetProgramiv_(p, 0x8B82, &l); clear(0, 0, 0); glUniform4f_(u_tint, 1, 0, 1, 1); rect(0, 0, 8, 8, 0, 0xFFFFFFFF); unsigned kept = pixel(4, 4);
    glDetachShader_(p, wrong); glAttachShader_(p, f); glLinkProgram_(p); glGetProgramiv_(p, 0x8B82, &l2); use(p); size_is(W, H); glDeleteProgram_(p); glGetProgramiv_(p, 0x8B80, &gone); rect(8, 0, 16, 8, 0, 0xFFFF00FF); unsigned del = pixel(12, 4); use(pa); glGetProgramiv_(p, 0x8B80, &gone); GLenum e = glGetError(); SAY("linked again: %d %06x, %d %06x, gone %04x\n", l, kept, l2, del, e); }
  // a link takes the text that was compiled, not one given since
  { GLuint p = glCreateProgram_(), v = shader(0x8B31, vs_text), f = shader(0x8B30, "void main() { gl_FragColor = vec4(0.0, 1.0, 1.0, 1.0); }"); static const char *const since = "no shader"; GLint l = 7; glShaderSource_(f, 1, &since, 0); glAttachShader_(p, v); glAttachShader_(p, f);
    glBindAttribLocation_(p, 0, "aPlace"); glBindAttribLocation_(p, 1, "aColor"); glBindAttribLocation_(p, 2, "aTex"); glLinkProgram_(p); glGetProgramiv_(p, 0x8B82, &l); use(p); size_is(W, H); clear(0, 0, 0); rect(0, 0, 8, 8, 0, 0xFFFFFFFF); SAY("compiled, then given another text: linked %d, %06x\n", l, pixel(4, 4)); use(pa); glDeleteProgram_(p); }
  // what a framebuffer and its parts are asked
  { GLuint f, r, t = texture(8, 4, GL_RGBA, GL_RGBA, 0, GL_NEAREST); GLint w = 0, h = 0, depth = 0, a = 0, b = 0, d = 0, e = 0; glGenFramebuffers_(1, &f); glGenRenderbuffers_(1, &r); glBindFramebuffer_(0x8D40, f); glBindRenderbuffer_(0x8D41, r); glRenderbufferStorage_(0x8D41, 0x81A6, 8, 4);
    glFramebufferTexture2D_(0x8D40, 0x8CE0, GL_TEXTURE_2D, t, 0); glFramebufferRenderbuffer_(0x8D40, 0x8D00, 0x8D41, r); glGetRenderbufferParameteriv_(0x8D41, 0x8D42, &w); glGetRenderbufferParameteriv_(0x8D41, 0x8D43, &h); glGetRenderbufferParameteriv_(0x8D41, 0x8D54, &depth);
    glGetFramebufferAttachmentParameteriv_(0x8D40, 0x8CE0, 0x8CD0, &a); glGetFramebufferAttachmentParameteriv_(0x8D40, 0x8CE0, 0x8CD1, &b); glGetFramebufferAttachmentParameteriv_(0x8D40, 0x8D00, 0x8CD0, &d); glGetFramebufferAttachmentParameteriv_(0x8D40, 0x8D00, 0x8CD1, &e);
    GLuint f2, r2, t2; glGenTextures(1, &t2); glGenFramebuffers_(1, &f2); glGenRenderbuffers_(1, &r2); int is = glIsFramebuffer_(f) && glIsRenderbuffer_(r) && glIsTexture(t), no = glIsFramebuffer_(f + 50) || glIsRenderbuffer_(r + 50), only = glIsFramebuffer_(f2) || glIsRenderbuffer_(r2) || glIsTexture(t2); glDeleteFramebuffers_(1, &f2);
    GLint left = 7; glFramebufferTexture1D_(0x8D40, 0x8D00, 0, 0, 0); glFramebufferTexture3D_(0x8D40, 0x8D00, 0, 0, 0, 0); glFramebufferTextureLayer_(0x8D40, 0x8D00, 0, 0, 0); GLenum still = glCheckFramebufferStatus_(0x8D40); glGetFramebufferAttachmentParameteriv_(0x8D40, 0x8D00, 0x8CD0, &left); glFramebufferTexture1D_(0x8D40, 0x8CE0, 0, 0, 0); GLenum none = glCheckFramebufferStatus_(0x8D40); glBindFramebuffer_(0x8D40, 0); glDeleteFramebuffers_(1, &f); glDeleteTextures(1, &t); glBindTexture(GL_TEXTURE_2D, white);
    SAY("a framebuffer's: are %d, are not %d, named but never bound %d, %dx%d of depth %d; colour %04x %d, depth %04x %d; without its depth %d, complete %d; without its texture %d\n", is, no, only, w, h, depth, a, b == (GLint)t, d, e == (GLint)r, left, still == 0x8CD5, none == 0x8CD5); }
  // names and sizes of what a program has; a buffer written where it is
  { char n[40]; GLint size = 0, longest = 0; GLsizei len = 0; GLenum type = 0; glGetProgramiv_(pa, 0x8B87, &longest); int k = sprintf(line, "opengl64: a program's: longest %d", longest); for (GLuint i = 0; i < 3; i++) { glGetActiveUniform_(pa, i, sizeof n, &len, &size, &type, n); k += sprintf(line + k, ", %s %d %d %04x", n, len, size, type); } glGetActiveAttrib_(pa, 0, 4, &len, &size, &type, n); sprintf(line + k, "; %s %d %04x\n", n, len, type); out(line);
    GLuint b; use(pa); size_is(W, H); glGenBuffers_(1, &b); glBindBuffer_(0x8892, b); glBufferData_(0x8892, 3 * sizeof(Vertex), 0, 0x88E4); Vertex *v = glMapBuffer_(0x8892, 0x88B9); v[0] = vertex(0, 0, 0, 0x00FFFFFF, 0, 0); v[1] = vertex(16, 0, 0, 0x00FFFFFF, 0, 0); v[2] = vertex(0, 16, 0, 0x00FFFFFF, 0, 0); int done = glUnmapBuffer_(0x8892); glDisableVertexAttribArray_(1); glVertexAttrib3f_(1, 1, 0, 1);
    glVertexAttribPointer_(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void *)24); glVertexAttribPointer_(2, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), 0); clear(0, 0, 0); glDrawArrays(GL_TRIANGLES, 0, 3); glBindBuffer_(0x8892, 0); glEnableVertexAttribArray_(1); SAY("mapped: %d %06x\n", done, pixel(2, 2)); }
  // 80 windows, each gone before the next: each has a DC of its own to draw with
  { int bad_ = 0; for (int i = 0; i < 80; i++) { HWND w = CreateWindowExA(0, "opengl64fixture", "t", WS_POPUP, 0, 0, 16, 16, 0, 0, hi, 0); HDC d = GetDC(w); if (GetPixelFormat(d) || !SetPixelFormat(d, 1, &pfd)) bad_++; ReleaseDC(w, d); DestroyWindow(w); } GLint s = -7; float r[2] = {0, 0}; glGetIntegerv(0x80A9, &s); glGetFloatv(0x846E, r); SAY("windows: %d without a DC; samples %d, lines %d to %d wide\n", bad_, s, (int)r[0], (int)r[1]); }
  // a window that goes under its context: what is drawn then is shown nowhere, and nothing fails
  { HWND w = CreateWindowExA(0, "opengl64fixture", "g", WS_POPUP, 0, 0, 16, 16, 0, 0, hi, 0); HDC d = GetDC(w); SetPixelFormat(d, 1, &pfd); int on = wglMakeCurrent(d, rc_b); DestroyWindow(w); clear(1, 0, 0); int shown = SwapBuffers(d); wglMakeCurrent(dc, rc_a); SAY("a window that goes: %d, shown %d\n", on, shown); }
  meaning(); SAY("error %04x\n", glGetError()); wglMakeCurrent(0, 0); wglDeleteContext(rc_b); wglDeleteContext(rc_a);
}

void start(void) {   // (the entry point: build.sh)
  const char *args = GetCommandLineA(), *more = strstr(args, "--frames "); int frames = more ? atoi(more + 9) : 1;
  WNDCLASSA wc = {0}; wc.style = CS_OWNDC; wc.lpfnWndProc = window_proc; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "opengl64fixture"; RegisterClassA(&wc);
  // two windows: the picture is the second's, whose DC must not be the first's
  HWND other = CreateWindowExA(0, "opengl64fixture", "other", WS_POPUP, 0, 0, 32, 32, 0, 0, wc.hInstance, 0);
  hwnd = CreateWindowExA(0, "opengl64fixture", "opengl64scene", WS_POPUP | WS_VISIBLE, 0, 0, W, H, 0, 0, wc.hInstance, 0); if (!hwnd || !other) fail("no window");
  dc = GetDC(hwnd); HDC other_dc = GetDC(other);
  PIXELFORMATDESCRIPTOR pfd = {0}, got; pfd.nSize = sizeof pfd; pfd.nVersion = 1; pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER; pfd.iPixelType = PFD_TYPE_RGBA; pfd.cColorBits = 24; pfd.cDepthBits = 16;
  int format = ChoosePixelFormat(dc, &pfd), many = DescribePixelFormat(dc, format, sizeof got, &got), before = GetPixelFormat(dc), set = SetPixelFormat(dc, format, &pfd);
  sprintf(line, "opengl64: a pixel format: %d; before %d, set %d, kept %d, the other window's %d; %d bits, depth %d, two buffers %d; DCs apart %d\n", format > 0 && many >= format, before, set, GetPixelFormat(dc) == format, GetPixelFormat(other_dc),
          got.cColorBits, got.cDepthBits, (got.dwFlags & pfd.dwFlags) == pfd.dwFlags, dc != other_dc && GetDC(hwnd) == dc); out(line);
  HGLRC rc = wglCreateContext(dc); if (!rc || !wglMakeCurrent(dc, rc)) fail("no context");
  for (unsigned i = 0; i < sizeof functions / sizeof *functions; i++) if (!(*functions[i].at = (void *)wglGetProcAddress(functions[i].name))) { sprintf(line, "opengl64: no %s\n", functions[i].name); out(line); ExitProcess(1); }
  const char *version = (const char *)glGetString(GL_VERSION);
  sprintf(line, "opengl64: at least 2.1 %d, framebuffer objects %d, swap control %d %d; current %d\n", version[0] > '2' || (version[0] == '2' && version[2] >= '1'), strstr((const char *)glGetString(GL_EXTENSIONS), "GL_ARB_framebuffer_object") != 0,
          strstr(wglGetExtensionsStringARB_(dc), "WGL_EXT_swap_control") != 0, wglSwapIntervalEXT_(1), wglGetCurrentContext() == rc && wglGetCurrentDC() == dc); out(line);
  if (strstr(args, "--more")) { second(wc.hInstance, other, rc); out("opengl64: done\n"); ExitProcess(0); }
  if (strstr(args, "--mistake")) { mistakes(); out("opengl64: done\n"); ExitProcess(0); }

  GLuint p = glCreateProgram_(), vs = shader(0x8B31, vs_text), fs = shader(0x8B30, fs_text); GLint linked = 0;
  glAttachShader_(p, vs); glAttachShader_(p, fs); glBindAttribLocation_(p, 0, "aPlace"); glBindAttribLocation_(p, 1, "aColor"); glBindAttribLocation_(p, 2, "aTex"); glLinkProgram_(p); glGetProgramiv_(p, 0x8B82, &linked);
  glDeleteShader_(vs); glDeleteShader_(fs); if (!linked) fail("the program does not link");
  u_turn = glGetUniformLocation_(p, "uTurn"); u_image = glGetUniformLocation_(p, "uImage"); u_tint = glGetUniformLocation_(p, "uTint");
  sprintf(line, "opengl64: places: %d %d %d, no such %d %d\n", glGetAttribLocation_(p, "aPlace"), glGetAttribLocation_(p, "aColor"), glGetAttribLocation_(p, "aTex"), glGetUniformLocation_(p, "none"), glGetAttribLocation_(p, "none")); out(line);
  static const unsigned char one[4] = {255, 255, 255, 255}; white = texture(1, 1, GL_RGBA, GL_RGBA, one, GL_NEAREST);
  glUseProgram_(p); glUniform1i_(u_image, 0); glUniform4f_(u_tint, 1, 1, 1, 1); size_is(W, H); for (int i = 0; i < 3; i++) glEnableVertexAttribArray_(i);

  // flat: blue, with a green rectangle from (8, 4) to (24, 12): its four corners' pixels, those just outside
  clear(0, 0, 1); rect(8, 4, 24, 12, 0, 0x00FF00FF); PIXELS("flat", {8, 4}, {23, 4}, {8, 11}, {23, 11}, {7, 4}, {24, 11}, {8, 3}, {8, 12}, {8, H - 5});
  // scissor: the bottom left 16x8 of a black window cleared red; then with a colour mask of green alone, white over 8x8 of it: yellow
  clear(0, 0, 0); glEnable(GL_SCISSOR_TEST); glScissor(0, 0, 16, 8); glClearColor(1, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT); glScissor(0, 0, 8, 8); glColorMask(0, 1, 0, 0); glClearColor(1, 1, 1, 1); glClear(GL_COLOR_BUFFER_BIT);
  glColorMask(1, 1, 1, 1); glDisable(GL_SCISSOR_TEST); PIXELS("scissor", {0, 0}, {7, 7}, {8, 0}, {15, 7}, {16, 0}, {0, 8}, {0, H - 1});
  // texture: 2x2 texels, the first row (red, green) at t = 0, drawn at the bottom: red green, then blue white over them
  static const unsigned char four[16] = {255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255}; GLuint quad = texture(2, 2, GL_RGBA, GL_RGBA, four, GL_NEAREST);
  clear(0, 0, 0); rect(0, 0, 16, 16, 0, 0xFFFFFFFF); PIXELS("texture", {0, 0}, {15, 0}, {0, 15}, {15, 15}, {16, 16});
  // its second column given again, turned over: red white, blue green. A tint of half red: 80 (128) of white
  static const unsigned char column[8] = {255, 255, 255, 255, 0, 255, 0, 255}; glTexSubImage2D(GL_TEXTURE_2D, 0, 1, 0, 1, 2, GL_RGBA, GL_UNSIGNED_BYTE, column); static const float half[4] = {128 / 255.0f, 1, 1, 1};
  rect(0, 0, 16, 16, 0, 0xFFFFFFFF); PIXELS("part", {0, 0}, {15, 0}, {0, 15}, {15, 15}); glUniform4fv_(u_tint, 1, half); rect(0, 0, 16, 16, 0, 0xFFFFFFFF); PIXELS("tint", {0, 0}, {15, 0}, {0, 15}, {15, 15}); glUniform4f_(u_tint, 1, 1, 1, 1);
  // formats: GL_RGB in rows of 2 texels padded to 8 bytes, GL_LUMINANCE, GL_ALPHA (black, its alpha blended: a fifth of white is left)
  static const unsigned char rgb[14] = {1, 2, 3, 4, 5, 6, 99, 99, 7, 8, 9, 10, 11, 12}, grey[1] = {0x40}, alpha[1] = {204};
  GLuint t[3]; t[0] = texture(1, 1, GL_RGB, GL_RGB, rgb, GL_NEAREST); glPixelStorei(GL_UNPACK_ALIGNMENT, 8); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 2, 2, 0, GL_RGB, GL_UNSIGNED_BYTE, rgb); t[1] = texture(1, 1, GL_LUMINANCE, GL_LUMINANCE, grey, GL_NEAREST); t[2] = texture(1, 1, GL_ALPHA, GL_ALPHA, alpha, GL_NEAREST);
  clear(1, 1, 1); glBindTexture(GL_TEXTURE_2D, t[0]); rect(0, 0, 2, 2, 0, 0xFFFFFFFF); glBindTexture(GL_TEXTURE_2D, t[1]); rect(2, 0, 4, 2, 0, 0xFFFFFFFF); glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); glBindTexture(GL_TEXTURE_2D, t[2]); rect(4, 0, 6, 2, 0, 0xFFFFFFFF);
  PIXELS("formats", {0, 0}, {1, 0}, {0, 1}, {1, 1}, {2, 0}, {4, 0}); glDeleteTextures(3, t); glBindTexture(GL_TEXTURE_2D, white);
  // blend: red of alpha 1/5 over blue is 33 and cc; then added: ff and cc
  clear(0, 0, 1); rect(0, 0, 8, 8, 0, 0xFF000033); PIXELS("blend", {0, 0}, {8, 0}); glBlendFunc(GL_ONE, GL_ONE); rect(0, 0, 8, 8, 0, 0xCC000033); PIXELS("added", {0, 0}, {8, 0});
  // the colour as it is, the alpha apart: 1/5 of the source's alpha goes to the window's, which nothing of the colour shows
  glBlendFuncSeparate_(GL_ONE, GL_ZERO, GL_ZERO, GL_ONE); rect(0, 0, 8, 8, 0, 0x01020300); PIXELS("apart", {0, 0}); glDisable(GL_BLEND);
  // depth: green at 1/4, then red at 1/2 over all of it: hidden there. Without writing, blue at 0 leaves the depth, so white at 1/8 is drawn; with GL_GREATER yellow at 3/16 is drawn where it is behind, over the white alone
  clear(0, 0, 0); glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); rect(0, 0, 8, 8, 0.25f, 0x00FF00FF); rect(0, 0, 16, 8, 0.5f, 0xFF0000FF); PIXELS("depth", {0, 0}, {8, 0}, {16, 0});
  glDepthMask(0); rect(0, 0, 8, 8, 0, 0x0000FFFF); glDepthMask(1); rect(0, 0, 4, 8, 0.125f, 0xFFFFFFFF); glDepthFunc(GL_GREATER); rect(0, 0, 16, 8, 0.1875f, 0xFFFF00FF); PIXELS("depth kept", {0, 0}, {4, 0}, {8, 0}); glDisable(GL_DEPTH_TEST);
  // cull: counterclockwise is the front: it stays with GL_BACK, goes with GL_FRONT; with GL_CW the other way round
  clear(0, 0, 0); glEnable(GL_CULL_FACE); rect(0, 0, 8, 8, 0, 0xFF0000FF); glCullFace(GL_FRONT); rect(8, 0, 16, 8, 0, 0xFF0000FF); glFrontFace(GL_CW); rect(16, 0, 24, 8, 0, 0xFF0000FF); glCullFace(GL_BACK); rect(24, 0, 32, 8, 0, 0xFF0000FF);
  PIXELS("cull", {0, 0}, {8, 0}, {16, 0}, {24, 0}); glFrontFace(GL_CCW); glDisable(GL_CULL_FACE);
  // viewport: one that begins at (32, 16) and reaches past the window on the right and the top: a place in it is moved by (32, 16), as if all of it were there
  clear(0, 0, 0); glViewport(32, 16, W, H); rect(0, 0, 8, 8, 0, 0xFF0000FF); rect(24, 24, 40, 40, 0, 0x00FF00FF); glViewport(-8, -8, W, H); rect(8, 8, 16, 16, 0, 0x0000FFFF); glViewport(0, 0, W, H);
  PIXELS("viewport", {32, 16}, {39, 23}, {40, 24}, {56, 40}, {55, 40}, {W - 1, H - 1}, {0, 0}, {7, 7}, {8, 8});
  // lists: a fan (a square), quads, a line's row of pixels, points
  clear(0, 0, 0); { Vertex v[8] = {vertex(0, 0, 0, 0xFF0000FF, 0, 0), vertex(8, 0, 0, 0xFF0000FF, 0, 0), vertex(8, 8, 0, 0xFF0000FF, 0, 0), vertex(0, 8, 0, 0xFF0000FF, 0, 0),
    vertex(16, 0, 0, 0x00FF00FF, 0, 0), vertex(24, 0, 0, 0x00FF00FF, 0, 0), vertex(24, 8, 0, 0x00FF00FF, 0, 0), vertex(16, 8, 0, 0x00FF00FF, 0, 0)}; arrays(v); glDrawArrays(GL_TRIANGLE_FAN, 0, 4); glDrawArrays(GL_QUADS, 4, 4);
    Vertex l[2] = {vertex(32, 2.5f, 0, 0x0000FFFF, 0, 0), vertex(40, 2.5f, 0, 0x0000FFFF, 0, 0)}, q[1] = {vertex(44.5f, 4.5f, 0, 0xFFFFFFFF, 0, 0)}; arrays(l); glDrawArrays(GL_LINES, 0, 2); arrays(q); glDrawArrays(GL_POINTS, 0, 1); }
  PIXELS("lists", {0, 7}, {7, 0}, {16, 7}, {23, 0}, {12, 4}, {36, 2}, {36, 3}, {44, 4}, {45, 4});
  // buffers: places as shorts and colours as normalized bytes in one buffer, 16-bit indices in another that begin at 2; the texture coordinate is one value for all
  { struct { short x, y; unsigned char c[4]; } v[6] = {{0, 0, {9}}, {1, 1, {9}}, {0, 0, {0, 0, 0, 255}}, {8, 0, {0, 0, 0, 255}}, {8, 8, {0, 0, 0, 255}}, {0, 8, {0, 0, 0, 255}}}; static const unsigned short ix[7] = {9, 2, 3, 4, 2, 4, 5}; GLuint b[2]; static const unsigned char orange[4] = {255, 128, 0, 255};
    glGenBuffers_(2, b); glBindBuffer_(0x8892, b[0]); glBufferData_(0x8892, sizeof v, v, 0x88E4); for (int i = 2; i < 6; i++) glBufferSubData_(0x8892, i * 8 + 4, 4, orange); glBindBuffer_(0x8893, b[1]); glBufferData_(0x8893, sizeof ix, ix, 0x88E4);
    glVertexAttribPointer_(0, 2, GL_SHORT, GL_FALSE, 8, 0); glVertexAttribPointer_(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, 8, (void *)4); glDisableVertexAttribArray_(2); glVertexAttrib4f_(2, 0.75f, 0.25f, 0, 1); glBindTexture(GL_TEXTURE_2D, quad); clear(0, 0, 0);
    glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, (void *)2); glBindBuffer_(0x8892, 0); glBindBuffer_(0x8893, 0); glDeleteBuffers_(2, b); glEnableVertexAttribArray_(2); }
  PIXELS("buffers", {0, 0}, {7, 7}, {7, 0}, {0, 7}, {8, 0});
  // into a texture of 32x16 with a depth buffer: red at the bottom left, green at its top right, and what is behind hidden. Its rows are read from the bottom, as drawn
  GLuint fbo, rb, image = texture(32, 16, GL_RGBA, GL_RGBA, 0, GL_NEAREST); glGenFramebuffers_(1, &fbo); glGenRenderbuffers_(1, &rb); glBindFramebuffer_(0x8D40, fbo); GLenum none = glCheckFramebufferStatus_(0x8D40);
  glBindRenderbuffer_(0x8D41, rb); glRenderbufferStorage_(0x8D41, 0x81A5, 32, 16); glFramebufferTexture2D_(0x8D40, 0x8CE0, GL_TEXTURE_2D, image, 0); glFramebufferRenderbuffer_(0x8D40, 0x8D00, 0x8D41, rb);
  sprintf(line, "opengl64: framebuffer: complete %d, before %d\n", glCheckFramebufferStatus_(0x8D40) == 0x8CD5, none == 0x8CD5); out(line);
  glBindTexture(GL_TEXTURE_2D, white); size_is(32, 16); clear(0, 0, 0); glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LESS); glEnable(GL_CULL_FACE); rect(0, 0, 8, 4, 0.25f, 0xFF0000FF); rect(24, 12, 32, 16, 0.25f, 0x00FF00FF); rect(0, 0, 16, 4, 0.5f, 0x0000FFFF);
  glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glEnable(GL_SCISSOR_TEST); glScissor(0, 12, 4, 4); glClearColor(1, 1, 1, 1); glClear(GL_COLOR_BUFFER_BIT); glDisable(GL_SCISSOR_TEST);
  PIXELS("into a texture", {0, 0}, {7, 3}, {8, 0}, {0, 4}, {31, 15}, {24, 12}, {23, 12}, {3, 12}, {0, 15}, {4, 15});
  // then the texture on the window, twice its size: the same way up
  glBindFramebuffer_(0x8D40, 0); glBindTexture(GL_TEXTURE_2D, image); size_is(W, H); clear(0.2f, 0.2f, 0.2f); rect(0, 0, 64, 32, 0, 0xFFFFFFFF); PIXELS("the texture", {0, 0}, {15, 7}, {16, 0}, {0, 8}, {63, 31}, {48, 24}, {47, 24}, {0, 31}, {0, 32});
  sprintf(line, "opengl64: error %04x\n", glGetError()); out(line);
  for (int i = 0; i < frames; i++) if (!SwapBuffers(dc)) fail("the picture is not shown");
  sprintf(line, "opengl64: shown %d, the other window's %d\n", 1, SwapBuffers(other_dc)); out(line);
  glDeleteFramebuffers_(1, &fbo); glDeleteTextures(1, &image); glDeleteProgram_(0); wglMakeCurrent(0, 0); sprintf(line, "opengl64: deleted %d, current %d\n", wglDeleteContext(rc), wglGetCurrentContext() != 0); out(line);
  out("opengl64: done\n"); ExitProcess(0);
}
