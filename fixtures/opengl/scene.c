// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/opengl/scene.c: an OpenGL program of our own for rt/windows-x86/opengl32.c: what an id Tech 4 engine asks
// of it past OpenGL 1.1. A 128x128 window; no C runtime of its own (build.sh), every C function from msvcrt.dll.
// Everything is drawn on whole pixels with colours a byte holds exactly, then read back with glReadPixels: one line
// a part, the pixels as rrggbb. What each must print follows from OpenGL's rules alone (expected.txt, worked out by
// hand in the comments here), so the lines are the same on any OpenGL.
//   flat      a clear and a square
//   combine   GL_ARB_texture_env_combine: modulate with a scale of 2; interpolate by the environment colour's alpha
//   cube      GL_ARB_texture_cube_map: the +x face, the -y face
//   texgen    GL_OBJECT_LINEAR over a texture of four texels: the first, the third
//   s3tc      GL_EXT_texture_compression_s3tc: a DXT1 block's two colours and the two between
//   program   GL_ARB_vertex_program and GL_ARB_fragment_program with vertices and indices in buffer objects
//             (GL_ARB_vertex_buffer_object): the square; the same where the alpha test refuses it
//   a mistake only with --mistake (a run that stops at what the runtime is unsure of stops there): what a program
//             text with a mistake gives: the error, its position
//   stencil   a square written to the stencil buffer and a draw where it is; a clear of the stencil cut by the
//             scissor; GL_EXT_stencil_two_side with GL_EXT_stencil_wrap: front faces count down, back faces up; the test
//             on glDrawPixels
//   draw.c    vertices and indices from buffer objects, mapped ones too, clears under a mask
//   arb.c     a pixel for each instruction of the two program extensions
//   textures.c what a texture is given, stores and gives back: parts, S3TC, levels, formats, copies
//   records.c the texture environment's functions, the alpha test at its reference, the stencil test's operations
//   glsl.c    what OpenGL 2.1 and GL_EXT_framebuffer_object add: GLSL programs, textures drawn into, blend equations
//   copy      glCopyTexImage2D of a part of the window, drawn: its rows are not turned over; glCopyTexSubImage2D
//             into a texture that had pixels: the part copied, and a texel it kept
#include "scene.h"

static void fail(const char *what) { sprintf(line, "opengl: %s\n", what); out(line); ExitProcess(1); }
static LRESULT CALLBACK window_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) { return DefWindowProcA(w, m, wp, lp); }

// the extensions' functions
static void (APIENTRY *glBindBufferARB_)(GLenum, GLuint);
static void (APIENTRY *glGenBuffersARB_)(GLsizei, GLuint *);
static void (APIENTRY *glBufferDataARB_)(GLenum, int, const void *, GLenum);
static void (APIENTRY *glVertexAttribPointerARB_)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void *);
static void (APIENTRY *glEnableVertexAttribArrayARB_)(GLuint);
static void (APIENTRY *glDisableVertexAttribArrayARB_)(GLuint);
static void (APIENTRY *glGenProgramsARB_)(GLsizei, GLuint *);
static void (APIENTRY *glBindProgramARB_)(GLenum, GLuint);
static void (APIENTRY *glProgramStringARB_)(GLenum, GLenum, GLsizei, const void *);
static void (APIENTRY *glProgramEnvParameter4fARB_)(GLenum, GLuint, GLfloat, GLfloat, GLfloat, GLfloat);
static void (APIENTRY *glProgramLocalParameter4fARB_)(GLenum, GLuint, GLfloat, GLfloat, GLfloat, GLfloat);
static void (APIENTRY *glCompressedTexImage2DARB_)(GLenum, GLint, GLenum, GLsizei, GLsizei, GLint, GLsizei, const void *);
static void (APIENTRY *glActiveStencilFaceEXT_)(GLenum);
static void quad_back(float x0, float y0, float x1, float y1) {   // clockwise
  glBegin(GL_QUADS); glVertex2f(x0, y0); glVertex2f(x0, y1); glVertex2f(x1, y1); glVertex2f(x1, y0); glEnd();
}
static int length(const char *s) { int n = 0; while (s[n]) n++; return n; }

static const char vp_text[] =
  "!!ARBvp1.0\n"
  "PARAM mvp[4] = { state.matrix.mvp };\n"
  "TEMP p;\n"
  "DP4 p.x, mvp[0], vertex.position;\n"
  "DP4 p.y, mvp[1], vertex.position;\n"
  "DP4 p.z, mvp[2], vertex.position;\n"
  "DP4 p.w, mvp[3], vertex.position;\n"
  "MOV result.position, p;\n"
  "MOV result.color, vertex.color;\n"
  "MOV result.texcoord[0], vertex.attrib[8];\n"
  "END\n";
static const char fp_text[] =
  "!!ARBfp1.0\n"
  "TEMP t;\n"
  "TEX t, fragment.texcoord[0], texture[0], 2D;\n"
  "MAD t, t, program.local[0], program.env[1];\n"
  "MUL result.color, t, fragment.color;\n"
  "END\n";
static const char bad_text[] = "!!ARBvp1.0\nFOO result.position, vertex.position;\nEND\n";   // FOO is at 11

void start(void) {   // (the entry point: build.sh)
  const char *args = GetCommandLineA(); int mistake = 0;
  for (int i = 0; args[i]; i++) if (args[i] == '-' && args[i + 1] == '-' && args[i + 2] == 'm') mistake = 1;
  WNDCLASSA wc = {0}; wc.style = CS_OWNDC; wc.lpfnWndProc = window_proc; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "openglfixture";
  RegisterClassA(&wc);
  RECT wr = {0, 0, N, N}; AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);
  HWND hwnd = CreateWindowExA(0, "openglfixture", "openglscene", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, wr.right - wr.left, wr.bottom - wr.top, 0, 0, wc.hInstance, 0);
  if (!hwnd) fail("no window");
  HDC dc = GetDC(hwnd);
  PIXELFORMATDESCRIPTOR pfd = {0}; pfd.nSize = sizeof pfd; pfd.nVersion = 1; pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
  pfd.iPixelType = PFD_TYPE_RGBA; pfd.cColorBits = 32; pfd.cDepthBits = 24; pfd.cStencilBits = 8;
  int format = ChoosePixelFormat(dc, &pfd);
  if (!format || !SetPixelFormat(dc, format, &pfd)) fail("no pixel format");
  HGLRC rc = wglCreateContext(dc);
  if (!rc || !wglMakeCurrent(dc, rc)) fail("no context");
  glBindBufferARB_ = ext("glBindBufferARB"); glGenBuffersARB_ = ext("glGenBuffersARB"); glBufferDataARB_ = ext("glBufferDataARB");
  glVertexAttribPointerARB_ = ext("glVertexAttribPointerARB"); glEnableVertexAttribArrayARB_ = ext("glEnableVertexAttribArrayARB"); glDisableVertexAttribArrayARB_ = ext("glDisableVertexAttribArrayARB");
  glGenProgramsARB_ = ext("glGenProgramsARB"); glBindProgramARB_ = ext("glBindProgramARB"); glProgramStringARB_ = ext("glProgramStringARB");
  glProgramEnvParameter4fARB_ = ext("glProgramEnvParameter4fARB"); glProgramLocalParameter4fARB_ = ext("glProgramLocalParameter4fARB");
  glCompressedTexImage2DARB_ = ext("glCompressedTexImage2DARB"); glActiveStencilFaceEXT_ = ext("glActiveStencilFaceEXT");

  glViewport(0, 0, N, N);
  glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(0, N, 0, N, -1, 1);
  glMatrixMode(GL_MODELVIEW); glLoadIdentity();
  glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE);

  // flat: the square is ff8000, the rest the clear's 204080
  clear(); glColor3ub(255, 128, 0); quad(16, 16, 48, 48);
  sprintf(line, "opengl: flat %06x %06x\n", px(20, 20), px(60, 60)); out(line);

  // combine: the texture is (200, 100, 50). Modulate by (102, 102, 102), twice: 2 * 200 * 102 / 255 = 160, then 80
  // and 40. Interpolate by 51 / 255 = 0.2 from the texture to (255, 0, 0): 200 * 0.2 + 255 * 0.8 = 244, 20, 10
  static const unsigned char one[3] = {200, 100, 50};
  clear(); texture(1, 1, one); glEnable(GL_TEXTURE_2D);
  glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, 0x8570);                      // GL_COMBINE
  glTexEnvi(GL_TEXTURE_ENV, 0x8571, GL_MODULATE);                              // GL_COMBINE_RGB
  glTexEnvi(GL_TEXTURE_ENV, 0x8580, GL_TEXTURE); glTexEnvi(GL_TEXTURE_ENV, 0x8581, 0x8577);   // GL_SOURCE0_RGB, GL_SOURCE1_RGB: GL_PRIMARY_COLOR
  glTexEnvf(GL_TEXTURE_ENV, 0x8573, 2.0f);                                     // GL_RGB_SCALE
  glColor3ub(102, 102, 102); quad(0, 0, 64, 64);
  glTexEnvf(GL_TEXTURE_ENV, 0x8573, 1.0f);
  glTexEnvi(GL_TEXTURE_ENV, 0x8571, 0x8575);                                   // GL_INTERPOLATE
  glTexEnvi(GL_TEXTURE_ENV, 0x8582, 0x8576);                                   // GL_SOURCE2_RGB: GL_CONSTANT (its operand is GL_SRC_ALPHA)
  static const float env_color[4] = {0, 0, 0, 51 / 255.0f}; glTexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, env_color);
  glColor3ub(255, 0, 0); quad(64, 0, 128, 64);
  sprintf(line, "opengl: combine %06x %06x\n", px(20, 20), px(100, 20)); out(line);
  glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);

  // cube: face i is (20 + 40 i, 255 - 40 i, 100); +x is face 0, -y face 3
  clear(); glDisable(GL_TEXTURE_2D);
  GLuint cube; glGenTextures(1, &cube); glBindTexture(0x8513, cube);           // GL_TEXTURE_CUBE_MAP
  for (int i = 0; i < 6; i++) {
    unsigned char p[16]; for (int k = 0; k < 4; k++) { p[4 * k] = (unsigned char)(20 + 40 * i); p[4 * k + 1] = (unsigned char)(255 - 40 * i); p[4 * k + 2] = 100; p[4 * k + 3] = 255; }
    glTexImage2D(0x8515 + i, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, p);
  }
  glTexParameteri(0x8513, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(0x8513, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glEnable(0x8513); glColor3ub(255, 255, 255);
  glBegin(GL_QUADS); glTexCoord3f(1, 0.1f, 0.1f); glVertex2f(0, 0); glVertex2f(64, 0); glVertex2f(64, 64); glVertex2f(0, 64); glEnd();
  glBegin(GL_QUADS); glTexCoord3f(0.1f, -1, 0.1f); glVertex2f(64, 0); glVertex2f(128, 0); glVertex2f(128, 64); glVertex2f(64, 64); glEnd();
  sprintf(line, "opengl: cube %06x %06x\n", px(20, 20), px(100, 20)); out(line);
  glDisable(0x8513);

  // texgen: s = x / 128 over four texels: the pixel at 16 reads the first, the one at 80 the third
  static const unsigned char four[12] = {250, 10, 10, 10, 250, 10, 10, 10, 250, 250, 250, 10};
  clear(); texture(4, 1, four); glEnable(GL_TEXTURE_2D);
  static const float plane[4] = {1.0f / N, 0, 0, 0};
  glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR); glTexGenfv(GL_S, GL_OBJECT_PLANE, plane); glEnable(GL_TEXTURE_GEN_S);
  quad(0, 0, N, 32);
  sprintf(line, "opengl: texgen %06x %06x\n", px(16, 8), px(80, 8)); out(line);
  glDisable(GL_TEXTURE_GEN_S);

  // s3tc: a DXT1 block of red (f800) and blue (001f), the first the greater: its rows are red, blue, two thirds red
  // (170, 0, 85) and one third red (85, 0, 170). 16 pixels a texel, the first row at the bottom
  static const unsigned char block[8] = {0x00, 0xF8, 0x1F, 0x00, 0x00, 0x55, 0xAA, 0xFF};
  GLuint dxt; glGenTextures(1, &dxt); glBindTexture(GL_TEXTURE_2D, dxt);
  glCompressedTexImage2DARB_(GL_TEXTURE_2D, 0, 0x83F1, 4, 4, 0, 8, block);     // GL_COMPRESSED_RGBA_S3TC_DXT1_EXT
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  clear(); quad(0, 0, 64, 64);
  sprintf(line, "opengl: s3tc %06x %06x %06x %06x\n", px(8, 8), px(8, 24), px(8, 40), px(8, 56)); out(line);

  // program: the texture is (100, 150, 200), times the local parameter's 0.5, plus the environment's (51, 0, 0) / 255:
  // (101, 75, 100). Its alpha is 0.25: an alpha test of greater than 0.5 leaves the clear's colour
  static const unsigned char blue[3] = {100, 150, 200};
  clear(); texture(1, 1, blue);
  static const struct { float x, y, z; unsigned char c[4]; float s, t; } verts[4] = {
    {16, 16, 0, {255, 255, 255, 255}, 0, 0}, {48, 16, 0, {255, 255, 255, 255}, 1, 0}, {48, 48, 0, {255, 255, 255, 255}, 1, 1}, {16, 48, 0, {255, 255, 255, 255}, 0, 1}};
  static const unsigned short indices[6] = {0, 1, 2, 0, 2, 3};
  GLuint buffers[2], programs[3];
  glGenBuffersARB_(2, buffers);
  glBindBufferARB_(0x8892, buffers[0]); glBufferDataARB_(0x8892, sizeof verts, verts, 0x88E4);       // GL_ARRAY_BUFFER, GL_STATIC_DRAW
  glBindBufferARB_(0x8893, buffers[1]); glBufferDataARB_(0x8893, sizeof indices, indices, 0x88E4);   // GL_ELEMENT_ARRAY_BUFFER
  glVertexPointer(3, GL_FLOAT, sizeof verts[0], (void *)0); glColorPointer(4, GL_UNSIGNED_BYTE, sizeof verts[0], (void *)12);
  glVertexAttribPointerARB_(8, 2, GL_FLOAT, 0, sizeof verts[0], (void *)16);
  glEnableClientState(GL_VERTEX_ARRAY); glEnableClientState(GL_COLOR_ARRAY); glEnableVertexAttribArrayARB_(8);
  glGenProgramsARB_(3, programs);
  glBindProgramARB_(0x8620, programs[0]); glProgramStringARB_(0x8620, 0x8875, length(vp_text), vp_text);   // GL_VERTEX_PROGRAM_ARB, GL_PROGRAM_FORMAT_ASCII_ARB
  if (glGetError()) fail("the vertex program is refused");
  glBindProgramARB_(0x8804, programs[1]); glProgramStringARB_(0x8804, 0x8875, length(fp_text), fp_text);   // GL_FRAGMENT_PROGRAM_ARB
  if (glGetError()) fail("the fragment program is refused");
  glProgramLocalParameter4fARB_(0x8804, 0, 0.5f, 0.5f, 0.5f, 0.25f); glProgramEnvParameter4fARB_(0x8804, 1, 51 / 255.0f, 0, 0, 0);
  glEnable(0x8620); glEnable(0x8804);
  glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, (void *)0);
  glTranslatef(64, 0, 0); glEnable(GL_ALPHA_TEST); glAlphaFunc(GL_GREATER, 0.5f);
  glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, (void *)0);
  glLoadIdentity(); glDisable(GL_ALPHA_TEST); glDisable(0x8620); glDisable(0x8804);
  glDisableClientState(GL_VERTEX_ARRAY); glDisableClientState(GL_COLOR_ARRAY); glDisableVertexAttribArrayARB_(8);
  glBindBufferARB_(0x8892, 0); glBindBufferARB_(0x8893, 0);
  sprintf(line, "opengl: program %06x %06x\n", px(20, 20), px(84, 20)); out(line);
  if (mistake) {
    glBindProgramARB_(0x8620, programs[2]); glProgramStringARB_(0x8620, 0x8875, length(bad_text), bad_text);
    GLint at = -2; GLenum error = glGetError(); glGetIntegerv(0x864B, &at);   // GL_PROGRAM_ERROR_POSITION_ARB
    sprintf(line, "opengl: a mistake: error %04x at %d\n", error, (int)at); out(line);
    glBindProgramARB_(0x8620, 0);
  }

  // stencil: 1 where the square is, and green drawn where the stencil is 1
  glDisable(GL_TEXTURE_2D); glClearStencil(0); glClear(GL_STENCIL_BUFFER_BIT); clear();
  glEnable(GL_STENCIL_TEST); glColorMask(0, 0, 0, 0);
  glStencilFunc(GL_ALWAYS, 1, 255); glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE); quad(16, 16, 80, 80);
  glColorMask(1, 1, 1, 1); glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
  glStencilFunc(GL_EQUAL, 1, 255); glColor3ub(0, 255, 0); quad(0, 0, N, N);
  // 5 inside the scissor's rectangle, and magenta where the stencil is 5: the rest of the square is still green
  glEnable(GL_SCISSOR_TEST); glScissor(32, 32, 16, 16); glClearStencil(5); glClear(GL_STENCIL_BUFFER_BIT); glDisable(GL_SCISSOR_TEST);
  glStencilFunc(GL_EQUAL, 5, 255); glColor3ub(255, 0, 255); quad(0, 0, N, N);
  sprintf(line, "opengl: stencil %06x %06x, cut %06x %06x", px(20, 20), px(100, 100), px(36, 36), px(60, 60)); out(line);
  // two sides: from 128, a front face counts down and a back face up; red where it is 127, blue where 129
  glClearStencil(128); glClear(GL_STENCIL_BUFFER_BIT); clear();
  glEnable(0x8910); glColorMask(0, 0, 0, 0);                                   // GL_STENCIL_TEST_TWO_SIDE_EXT
  // (the two faces' references differ, as an engine leaves them: neither face reads its own here)
  glActiveStencilFaceEXT_(GL_BACK); glStencilFunc(GL_ALWAYS, 0, ~0u); glStencilOp(GL_KEEP, GL_KEEP, 0x8507);    // GL_INCR_WRAP_EXT
  glActiveStencilFaceEXT_(GL_FRONT); glStencilFunc(GL_ALWAYS, 1, 255); glStencilOp(GL_KEEP, GL_KEEP, 0x8508);   // GL_DECR_WRAP_EXT
  quad(32, 32, 64, 64); quad_back(64, 32, 96, 64);
  glDisable(0x8910); glColorMask(1, 1, 1, 1); glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
  glStencilFunc(GL_EQUAL, 127, 255); glColor3ub(255, 0, 0); quad(0, 0, N, N);
  glStencilFunc(GL_EQUAL, 129, 255); glColor3ub(0, 0, 255); quad(0, 0, N, N);
  sprintf(line, ", two sides %06x %06x %06x", px(40, 40), px(80, 40), px(40, 80)); out(line);
  // glDrawPixels goes through the test as well: yellow where the stencil is 7, the clear's colour beside it
  static unsigned char yellow[16 * 8][4]; for (int i = 0; i < 16 * 8; i++) { yellow[i][0] = yellow[i][1] = 255; yellow[i][3] = 255; }
  glEnable(GL_SCISSOR_TEST); glScissor(104, 0, 8, 8); glClearStencil(7); glClear(GL_STENCIL_BUFFER_BIT); glDisable(GL_SCISSOR_TEST);
  glStencilFunc(GL_EQUAL, 7, 255); glRasterPos2i(96, 0); glDrawPixels(16, 8, GL_RGBA, GL_UNSIGNED_BYTE, yellow);
  sprintf(line, ", pixels %06x %06x\n", px(108, 4), px(100, 4)); out(line);
  glDisable(GL_STENCIL_TEST);

  draw_part();
  arb();
  state();
  textures();
  records(mistake);

  // copy: the window's 64x64 at (32, 32) has red and blue in its lower half and the clear's colour above. Drawn at
  // (0, 64): red, blue, and the clear's colour above them
  GLuint copy; glGenTextures(1, &copy); glBindTexture(GL_TEXTURE_2D, copy);
  glCopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, 32, 32, 64, 64, 0);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glEnable(GL_TEXTURE_2D); glColor3ub(255, 255, 255); clear(); quad(0, 64, 64, 128);
  sprintf(line, "opengl: copy %06x %06x %06x", px(8, 70), px(56, 70), px(8, 120)); out(line);
  // into a texture of (10, 20, 30): its texels 16..31 take the window's 16x16 at (0, 64), red; drawn at (64, 64)
  static unsigned char solid[64 * 64 * 3]; for (int i = 0; i < 64 * 64; i++) { solid[3 * i] = 10; solid[3 * i + 1] = 20; solid[3 * i + 2] = 30; }
  texture(64, 64, solid);
  glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 16, 16, 0, 64, 16, 16);
  quad(64, 64, 128, 128);
  sprintf(line, ", into a part %06x %06x\n", px(84, 84), px(68, 68)); out(line);

  glsl(mistake);

  SwapBuffers(dc);
  wglMakeCurrent(0, 0); wglDeleteContext(rc);
  out("opengl: done\n");
  ExitProcess(0);
}
