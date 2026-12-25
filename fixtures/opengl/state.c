// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/opengl/state.c: the state put aside and back (glPushAttrib, glPopAttrib), and textures read back
// (glGetTexImage). Each value follows from OpenGL 1.1's rules, worked out by hand beside it.
//   kept      every group put aside, then changed so that nothing more would be drawn, then put back
//   groups    a group put back alone: what the push did not name stays as it was changed; the stack's 16 places, one
//             push more (GL_STACK_OVERFLOW), a pop with none left (GL_STACK_UNDERFLOW)
//   read back a level as BGRA, RGB (rows padded to 4 bytes) and alpha; a later level; a level that was not given
//   read as   what each internal format gives back of (200, 100, 50, 25) as RGBA: a luminance and an intensity are the
//             red alone (table 6.1), and what has no alpha has 1
//   blocks    S3TC, its first row first; a copy of the window, its lowest row first; a cube map's face
#include "scene.h"

static void (APIENTRY *compressed)(GLenum, GLint, GLenum, GLsizei, GLsizei, GLint, GLsizei, const void *);
static unsigned char got[256];
static void read(GLenum target, int level, GLenum format) { for (int i = 0; i < 256; i++) got[i] = 0xEE; glGetTexImage(target, level, format, GL_UNSIGNED_BYTE, got); }
static unsigned at(int i) { return (unsigned)got[i] << 24 | (unsigned)got[i + 1] << 16 | (unsigned)got[i + 2] << 8 | got[i + 3]; }
static GLuint fresh(GLenum target) { GLuint t; glGenTextures(1, &t); glBindTexture(target, t); glTexParameteri(target, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_NEAREST); return t; }

void state(void) {
  compressed = ext("glCompressedTexImage2DARB"); glGetError();
  glDisable(GL_FOG); glDisable(GL_ALPHA_TEST); glPixelStorei(GL_UNPACK_ALIGNMENT, 1); glPixelStorei(GL_PACK_ALIGNMENT, 4);

  // kept: a texture of a red and a green texel over 64 pixels, nearest: 30 is red and 34 green (a linear filter would
  // mix them there). Then the colour (10, 20, 30), and the clear's
  static const unsigned char red_green[6] = {255, 0, 0, 0, 255, 0}, blue[3] = {0, 0, 255};
  GLuint other = texture(1, 1, blue); texture(2, 1, red_green);
  glEnable(GL_TEXTURE_2D); glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE); glColor3ub(10, 20, 30); clear();
  glPushAttrib(GL_ALL_ATTRIB_BITS);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glBindTexture(GL_TEXTURE_2D, other); glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE); glDisable(GL_TEXTURE_2D);
  glColor3ub(1, 2, 3); glClearColor(1, 1, 1, 1); glColorMask(0, 0, 0, 0); glMatrixMode(GL_PROJECTION);
  glEnable(GL_BLEND); glBlendFunc(GL_ZERO, GL_ZERO); glEnable(GL_ALPHA_TEST); glAlphaFunc(GL_NEVER, 0);
  glEnable(GL_DEPTH_TEST); glDepthFunc(GL_NEVER); glEnable(GL_STENCIL_TEST); glStencilFunc(GL_NEVER, 0, 255);
  glEnable(GL_CULL_FACE); glCullFace(GL_FRONT_AND_BACK); glEnable(GL_SCISSOR_TEST); glScissor(0, 0, 1, 1); glViewport(0, 0, 8, 8);
  glPopAttrib();
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT); quad(0, 0, 64, 64); glDisable(GL_TEXTURE_2D); quad(64, 0, 128, 64);
  GLint mode = 0; glGetIntegerv(GL_MATRIX_MODE, &mode);
  sprintf(line, "opengl: kept %06x %06x %06x %06x, matrix mode %04x\n", px(30, 8), px(34, 8), px(96, 8), px(8, 100), (int)mode); out(line);

  // groups: the colour comes back, the scissor stays: (10, 20, 30) inside it, the clear's colour outside. The test of
  // GL_BLEND comes back off, its function stays: drawn, then drawn again with GL_BLEND on, twice the colour
  clear(); glPushAttrib(GL_CURRENT_BIT); glColor3ub(200, 100, 50); glEnable(GL_SCISSOR_TEST); glScissor(0, 64, 32, 32); glPopAttrib();
  quad(0, 64, 64, 128); glDisable(GL_SCISSOR_TEST);
  sprintf(line, "opengl: groups %06x %06x", px(8, 72), px(40, 72)); out(line);
  glPushAttrib(GL_ENABLE_BIT); glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE); glPopAttrib();
  quad(64, 64, 128, 128); unsigned once = px(96, 96); glEnable(GL_BLEND); quad(64, 64, 128, 128); glDisable(GL_BLEND); glBlendFunc(GL_ONE, GL_ZERO);
  sprintf(line, ", %06x %06x", once, px(96, 96)); out(line);
  GLint most = 0, depth = 0; unsigned full, over; glGetIntegerv(GL_MAX_ATTRIB_STACK_DEPTH, &most);
  for (int i = 0; i < 16; i++) glPushAttrib(GL_CURRENT_BIT);
  full = glGetError(); glGetIntegerv(GL_ATTRIB_STACK_DEPTH, &depth); glPushAttrib(GL_CURRENT_BIT); over = glGetError();
  for (int i = 0; i < 16; i++) glPopAttrib();
  unsigned back = glGetError(); glPopAttrib(); unsigned empty = glGetError();
  sprintf(line, ", %d of %d %04x %04x, empty %04x\n", (int)depth, (int)most, full | back, over, empty); out(line);

  // read back: 3x2 texels, texel i is (10 i + 1, 10 i + 2, 10 i + 3, 10 i + 4): the last (51, 52, 53, 54), 33343536.
  // As RGB a row is 9 bytes and 3 left alone; as alpha 3 and 1. In rows of 5 (GL_PACK_ROW_LENGTH) the texel after the
  // third is left alone and the fourth, (31, 32, 33, 34), is at byte 20; so is the second row of the window's pixels
  unsigned char six[24]; for (int i = 0; i < 24; i++) six[i] = (unsigned char)(10 * (i / 4) + i % 4 + 1);
  static const unsigned char small[4] = {9, 8, 7, 6}, texel[4] = {200, 100, 50, 25};
  fresh(GL_TEXTURE_2D); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 3, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, six); glTexImage2D(GL_TEXTURE_2D, 1, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, small);
  read(GL_TEXTURE_2D, 0, 0x80E1); sprintf(line, "opengl: read back %08x", at(20)); out(line);   // GL_BGRA_EXT
  read(GL_TEXTURE_2D, 0, GL_RGB); sprintf(line, ", %06x %02x", at(18) >> 8, got[9]); out(line);
  read(GL_TEXTURE_2D, 0, GL_ALPHA); sprintf(line, ", %02x %02x", got[6], got[3]); out(line);
  glPixelStorei(0x0D02, 5); read(GL_TEXTURE_2D, 0, GL_RGBA); sprintf(line, ", rows of 5 %08x %08x", at(12), at(20)); out(line);
  glClearColor(1, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT); for (int i = 0; i < 256; i++) got[i] = 0xEE;
  glPixelStorei(0x0D02, 0); glPixelStoref(0x0D02, 5); glPixelStorei(0x0D02, -1); unsigned refused = glGetError();   // (GL_INVALID_VALUE, and 5 stays)
  glReadPixels(0, 0, 3, 2, GL_RGBA, GL_UNSIGNED_BYTE, got); glPixelStorei(0x0D02, 0); sprintf(line, " %08x %08x %04x", at(12), at(20), refused); out(line);
  read(GL_TEXTURE_2D, 1, GL_RGBA); sprintf(line, ", level %08x", at(0)); out(line);
  fresh(GL_TEXTURE_2D); read(GL_TEXTURE_2D, 0, GL_RGBA); sprintf(line, ", none %08x\n", at(0)); out(line);

  static const struct { GLenum internal; const char *name; } formats[] = {{0x8040, "luminance"}, {0x8045, "and alpha"}, {0x804B, "intensity"}, {0x803C, "alpha"}, {GL_RGB8, "rgb"}};
  out("opengl: read as");
  for (int i = 0; i < 5; i++) {
    fresh(GL_TEXTURE_2D); glTexImage2D(GL_TEXTURE_2D, 0, (GLint)formats[i].internal, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, texel);
    read(GL_TEXTURE_2D, 0, GL_RGBA); sprintf(line, "%s %s %08x", i ? "," : "", formats[i].name, at(0)); out(line);
    if (!i) { read(GL_TEXTURE_2D, 0, GL_LUMINANCE); sprintf(line, " %02x", got[0]); out(line); }
  }
  out("\n");

  // blocks: DXT1, its first two rows the first colour, red, the others the second, blue. The window: red at the bottom
  static const unsigned char rows[8] = {0x00, 0xF8, 0x1F, 0x00, 0x00, 0x00, 0x55, 0x55};
  fresh(GL_TEXTURE_2D); compressed(GL_TEXTURE_2D, 0, 0x83F1, 4, 4, 0, 8, rows); read(GL_TEXTURE_2D, 0, GL_RGBA);
  sprintf(line, "opengl: read blocks %08x %08x", at(0), at(48)); out(line);
  clear(); glColor3ub(255, 0, 0); quad(0, 0, 8, 4); fresh(GL_TEXTURE_2D); glCopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, 0, 0, 8, 8, 0); read(GL_TEXTURE_2D, 0, GL_RGBA);
  sprintf(line, ", the window's %08x %08x", at(0), at(224)); out(line);
  static const unsigned char face[4] = {1, 2, 3, 4}; GLuint cube = fresh(0x8513);   // GL_TEXTURE_CUBE_MAP, its faces from 0x8515
  for (int i = 0; i < 6; i++) glTexImage2D(0x8515 + (GLenum)i, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, i == 2 ? face : texel);
  read(0x8517, 0, GL_RGBA); unsigned third = at(0); glGetError(); read(0x8513, 0, GL_RGBA);
  sprintf(line, ", a face %08x, refused %04x\n", third, glGetError()); out(line);
  glDeleteTextures(1, &cube); glColor3ub(255, 255, 255);
}
