// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/opengl/draw.c: where a draw's vertices and indices come from, and what a mask leaves of a clear (scene.c
// calls draw_part, build.sh links the two). What each part must print follows from OpenGL's rules, as scene.c's:
//   buffer    a buffer object written with glBufferSubDataARB between two draws: the first keeps the colours it was
//             drawn with; the same bytes seen, then written, through glMapBufferARB; a second map of it is refused
//   indices   bytes, shorts and ints, each from its place in one index buffer; positions as shorts in a buffer,
//             colours as floats in the program's memory
//   normal    glNormalPointer with GL_BYTE: a vertex program reads 100 / 127 (or 201 / 255, the older rule: the same byte)
//   alpha     glAlphaFunc of no function is GL_INVALID_ENUM, and the test stays the one it was
//   masked    a clear of the colours, of the depth and of the stencil under a mask, and of the depth in a scissor's
//             rectangle
//   large     a draw of 161,319 vertices, of which the last three are seen
//   states    only with --states (tests/gfx/opengl.sh compares the pipelines made with a run without): state that has
//             no effect, and a program given the text it has
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>
__declspec(dllimport) int sprintf(char *, const char *, ...);

static char line[512];
static void out(const char *s) { DWORD n = 0, w; while (s[n]) n++; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, n, &w, 0); }
static unsigned px(int x, int y) { unsigned char p[4] = {0}; glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, p); return (unsigned)p[0] << 16 | (unsigned)p[1] << 8 | p[2]; }
static void quad(float x0, float y0, float x1, float y1, float z) { glBegin(GL_QUADS); glVertex3f(x0, y0, z); glVertex3f(x1, y0, z); glVertex3f(x1, y1, z); glVertex3f(x0, y1, z); glEnd(); }
static void clear(void) { glClearColor(32 / 255.0f, 64 / 255.0f, 128 / 255.0f, 1); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT); }
static void *ext(const char *name) { void *p = (void *)wglGetProcAddress(name); if (!p) { sprintf(line, "opengl: no %s\n", name); out(line); ExitProcess(1); } return p; }
static int length(const char *s) { int n = 0; while (s[n]) n++; return n; }

static const char vp_normal[] =
  "!!ARBvp1.0\n"
  "PARAM mvp[4] = { state.matrix.mvp };\n"
  "DP4 result.position.x, mvp[0], vertex.position;\n"
  "DP4 result.position.y, mvp[1], vertex.position;\n"
  "DP4 result.position.z, mvp[2], vertex.position;\n"
  "DP4 result.position.w, mvp[3], vertex.position;\n"
  "MOV result.color, vertex.normal;\n"
  "END\n";
static short many[161319][2];   // (as fixed-function vertices of ours, 4 bytes more than a record of the ring holds)

void draw_part(void) {
  void (APIENTRY *bind_buffer)(GLenum, GLuint) = ext("glBindBufferARB"), (APIENTRY *gen_buffers)(GLsizei, GLuint *) = ext("glGenBuffersARB");
  void (APIENTRY *buffer_data)(GLenum, int, const void *, GLenum) = ext("glBufferDataARB"), (APIENTRY *buffer_sub_data)(GLenum, int, int, const void *) = ext("glBufferSubDataARB");
  void *(APIENTRY *map_buffer)(GLenum, GLenum) = ext("glMapBufferARB"); GLboolean (APIENTRY *unmap_buffer)(GLenum) = ext("glUnmapBufferARB");
  void (APIENTRY *gen_programs)(GLsizei, GLuint *) = ext("glGenProgramsARB"), (APIENTRY *bind_program)(GLenum, GLuint) = ext("glBindProgramARB"), (APIENTRY *program_string)(GLenum, GLenum, GLsizei, const void *) = ext("glProgramStringARB");
  enum { ARRAY = 0x8892, ELEMENTS = 0x8893, STATIC = 0x88E4 };
  GLuint b[3], program;
  gen_buffers(3, b);

  // buffer: four positions, then four colours. Red at 0, green at 32 once the colours are written again, blue at 64
  static const float at[4][2] = {{0, 0}, {32, 0}, {32, 32}, {0, 32}};
  static const unsigned char red[16] = {255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255}, green[16] = {0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255};
  clear();
  bind_buffer(ARRAY, b[0]); buffer_data(ARRAY, sizeof at + sizeof red, 0, STATIC); buffer_sub_data(ARRAY, 0, sizeof at, at); buffer_sub_data(ARRAY, sizeof at, sizeof red, red);
  glVertexPointer(2, GL_FLOAT, 0, (void *)0); glColorPointer(4, GL_UNSIGNED_BYTE, 0, (void *)sizeof at);
  glEnableClientState(GL_VERTEX_ARRAY); glEnableClientState(GL_COLOR_ARRAY);
  glDrawArrays(GL_QUADS, 0, 4);
  buffer_sub_data(ARRAY, sizeof at, sizeof green, green); glTranslatef(32, 0, 0); glDrawArrays(GL_QUADS, 0, 4);
  unsigned char *m = map_buffer(ARRAY, 0x88BA);                                // GL_READ_WRITE_ARB
  if (!m) { out("opengl: no buffer is mapped\n"); ExitProcess(1); }
  unsigned seen = (unsigned)m[sizeof at] << 16 | (unsigned)m[sizeof at + 1] << 8 | m[sizeof at + 2];
  void *twice = map_buffer(ARRAY, 0x88BA); GLenum refused = glGetError();
  for (int i = 0; i < 16; i++) m[sizeof at + i] = i % 4 < 2 ? 0 : 255;
  int unmapped = unmap_buffer(ARRAY); glTranslatef(32, 0, 0); glDrawArrays(GL_QUADS, 0, 4); glLoadIdentity();
  sprintf(line, "opengl: buffer %06x %06x, mapped %06x %06x, again %d %04x, unmapped %d\n", px(16, 16), px(48, 16), seen, px(80, 16), twice != 0, refused, unmapped); out(line);

  // indices: twelve vertices, a square each four; each square by indices of another type, past four bytes of another square
  static const short xy[12][2] = {{0, 0}, {32, 0}, {32, 32}, {0, 32}, {32, 0}, {64, 0}, {64, 32}, {32, 32}, {64, 0}, {96, 0}, {96, 32}, {64, 32}};
  static float rgb[12][3]; for (int i = 0; i < 12; i++) { rgb[i][i / 4] = 1; rgb[i][(i / 4 + 2) % 3] = 0.2f; }
  static const struct { unsigned char pad[4], bytes[6], pad2[2]; unsigned short shorts[6]; unsigned ints[6]; } list = {{8, 9, 10, 11}, {0, 1, 2, 0, 2, 3}, {0, 0}, {4, 5, 6, 4, 6, 7}, {8, 9, 10, 8, 10, 11}};
  clear();
  bind_buffer(ARRAY, b[1]); buffer_data(ARRAY, sizeof xy, xy, STATIC); glVertexPointer(2, GL_SHORT, 0, (void *)0);
  bind_buffer(ARRAY, 0); glColorPointer(3, GL_FLOAT, 0, rgb);
  bind_buffer(ELEMENTS, b[2]); buffer_data(ELEMENTS, sizeof list, &list, STATIC);
  glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_BYTE, (void *)4); glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, (void *)12); glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT, (void *)24);
  bind_buffer(ELEMENTS, 0); glDisableClientState(GL_COLOR_ARRAY);
  sprintf(line, "opengl: indices %06x %06x %06x\n", px(16, 16), px(48, 16), px(80, 16)); out(line);

  // normal: (100, 127, 100) of 127 is c9ffc9
  static const signed char normals[4][4] = {{100, 127, 100, 0}, {100, 127, 100, 0}, {100, 127, 100, 0}, {100, 127, 100, 0}};
  clear();
  gen_programs(1, &program); bind_program(0x8620, program); program_string(0x8620, 0x8875, length(vp_normal), vp_normal); glEnable(0x8620);   // GL_VERTEX_PROGRAM_ARB
  glVertexPointer(2, GL_FLOAT, 0, at); glNormalPointer(GL_BYTE, 4, normals); glEnableClientState(GL_NORMAL_ARRAY);
  glDrawArrays(GL_QUADS, 0, 4);
  glDisable(0x8620); glDisableClientState(GL_NORMAL_ARRAY);
  sprintf(line, "opengl: normal %06x\n", px(16, 16)); out(line);

  // alpha: greater than 0.5 stays the test: an alpha of 64 / 255 is refused, one of 192 / 255 passes
  clear(); glEnable(GL_ALPHA_TEST); glAlphaFunc(GL_GREATER, 0.5f); glAlphaFunc(0, 0.1f); refused = glGetError();
  glColor4ub(255, 255, 0, 64); quad(0, 0, 32, 32, 0); glColor4ub(0, 255, 255, 192); quad(32, 0, 64, 32, 0); glDisable(GL_ALPHA_TEST);
  sprintf(line, "opengl: alpha %04x %06x %06x\n", refused, px(16, 16), px(48, 16)); out(line);

  // masked: white cleared into red alone, over 204080: ff4080. Then a white square at depth 0.5; a clear of the depth
  // with writing it off, which does nothing; one in the square's left half; and green behind, at 0.75: it is seen in
  // the left half and beside the square. A clear of the stencil to 255 with the mask 15, over 0, leaves 15
  clear(); glColorMask(1, 0, 0, 0); glClearColor(1, 1, 1, 1); glClear(GL_COLOR_BUFFER_BIT); glColorMask(1, 1, 1, 1);
  sprintf(line, "opengl: masked %06x", px(16, 16)); out(line);
  clear(); glEnable(GL_DEPTH_TEST); glColor3ub(255, 255, 255); quad(0, 0, 32, 32, 0);
  glDepthMask(0); glClear(GL_DEPTH_BUFFER_BIT); glDepthMask(1);
  glEnable(GL_SCISSOR_TEST); glScissor(0, 0, 16, 32); glClear(GL_DEPTH_BUFFER_BIT); glDisable(GL_SCISSOR_TEST);
  glColor3ub(0, 255, 0); quad(0, 0, 64, 64, -0.5f); glDisable(GL_DEPTH_TEST);
  sprintf(line, ", depth %06x %06x %06x", px(8, 16), px(24, 16), px(48, 16)); out(line);
  clear(); glClearStencil(0); glClear(GL_STENCIL_BUFFER_BIT); glStencilMask(15); glClearStencil(255); glClear(GL_STENCIL_BUFFER_BIT); glStencilMask(~0u);
  glEnable(GL_STENCIL_TEST); glStencilFunc(GL_EQUAL, 15, 255); glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP); glColor3ub(255, 0, 255); quad(0, 0, 32, 32, 0); glDisable(GL_STENCIL_TEST);
  sprintf(line, ", stencil %06x\n", px(16, 16)); out(line);

  // large: triangles of no size, then one whose corner is seen
  clear(); many[161317][0] = 64; many[161318][1] = 64;
  glVertexPointer(2, GL_SHORT, 0, many); glColor3ub(255, 128, 0); glDrawArrays(GL_TRIANGLES, 0, 161319); glDisableClientState(GL_VERTEX_ARRAY);
  sprintf(line, "opengl: large %06x %06x\n", px(16, 16), px(80, 80)); out(line);

  // states: green under each state that changes nothing, then red that no colour is written of
  const char *args = GetCommandLineA(); int states = 0;
  for (int i = 0; args[i]; i++) if (args[i] == '-' && args[i + 1] == '-' && args[i + 2] == 's') states = 1;
  clear(); glColor3ub(0, 255, 0); quad(0, 0, 32, 32, 0); glColorMask(0, 0, 0, 0); glColor3ub(255, 0, 0); quad(0, 0, 32, 32, 0);
  if (states) {
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE); quad(0, 0, 32, 32, 0); glColorMask(1, 1, 1, 1); glColor3ub(0, 255, 0);
    glBlendFunc(GL_ONE, GL_ZERO); quad(0, 0, 32, 32, 0); glDisable(GL_BLEND);
    glEnable(GL_STENCIL_TEST); glStencilFunc(GL_ALWAYS, 1, 255); quad(32, 0, 64, 32, 0); glDisable(GL_STENCIL_TEST);
    glEnable(GL_POLYGON_OFFSET_FILL); glPolygonOffset(1, 2); quad(64, 0, 96, 32, 0); glDisable(GL_POLYGON_OFFSET_FILL);
    glEnable(GL_ALPHA_TEST); glAlphaFunc(GL_ALWAYS, 1); quad(96, 0, 128, 32, 0); glDisable(GL_ALPHA_TEST);
    glFrontFace(GL_CW); quad(0, 32, 32, 64, 0); glFrontFace(GL_CCW);
    // a program given the text it has, as an engine does when its video restarts: the draw of "normal" again
    program_string(0x8620, 0x8875, length(vp_normal), vp_normal); glEnable(0x8620);
    glVertexPointer(2, GL_FLOAT, 0, at); glNormalPointer(GL_BYTE, 4, normals); glEnableClientState(GL_VERTEX_ARRAY); glEnableClientState(GL_NORMAL_ARRAY);
    glDrawArrays(GL_QUADS, 0, 4); glDisable(0x8620); glDisableClientState(GL_NORMAL_ARRAY); glDisableClientState(GL_VERTEX_ARRAY);
    sprintf(line, "opengl: states %06x %06x %06x %06x %06x\n", px(16, 16), px(48, 16), px(80, 16), px(112, 16), px(16, 48)); out(line);
  }
  // the window as the part before left it: "copy" reads it
  glColorMask(1, 1, 1, 1); clear(); glColor3ub(255, 0, 0); quad(32, 32, 64, 64, 0); glColor3ub(0, 0, 255); quad(64, 32, 96, 64, 0);
}
