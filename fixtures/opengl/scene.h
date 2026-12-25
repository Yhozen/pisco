// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/opengl/scene.h: what the parts of the OpenGL fixture share: the window's size, a line of output, a pixel
// read back, squares, a clear, a texture. Each file has its own copy.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>
__declspec(dllimport) int sprintf(char *, const char *, ...);

#define N 128
static char line[512];
static void out(const char *s) { DWORD n = 0, w; while (s[n]) n++; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, n, &w, 0); }
static void *ext(const char *name) { void *p = (void *)wglGetProcAddress(name); if (!p) { sprintf(line, "opengl: no %s\n", name); out(line); ExitProcess(1); } return p; }

static unsigned px(int x, int y) { unsigned char p[4] = {0}; glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, p); return (unsigned)p[0] << 16 | (unsigned)p[1] << 8 | p[2]; }
// the pixels x0..x1-1, y0..y1-1 (OpenGL's pixel centres are at halves), counter-clockwise: front faces
static void quad(float x0, float y0, float x1, float y1) {
  glBegin(GL_QUADS); glTexCoord2f(0, 0); glVertex2f(x0, y0); glTexCoord2f(1, 0); glVertex2f(x1, y0); glTexCoord2f(1, 1); glVertex2f(x1, y1); glTexCoord2f(0, 1); glVertex2f(x0, y1); glEnd();
}
static void clear(void) { glClearColor(32 / 255.0f, 64 / 255.0f, 128 / 255.0f, 1); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT); }
// a w x h texture of one colour each texel (rgb[3 * i]), nearest, bound to GL_TEXTURE_2D
static GLuint texture(int w, int h, const unsigned char *rgb) {
  static unsigned char p[64 * 64 * 4]; GLuint t;
  for (int i = 0; i < w * h; i++) { p[4 * i] = rgb[3 * i]; p[4 * i + 1] = rgb[3 * i + 1]; p[4 * i + 2] = rgb[3 * i + 2]; p[4 * i + 3] = 255; }
  glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, p);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  return t;
}

// the parts, each in a file of its own
void draw_part(void);        // draw.c
void arb(void);              // arb.c
void state(void);            // state.c
void textures(void);         // textures.c
void records(int mistake);   // records.c
void glsl(int mistake);             // glsl.c
