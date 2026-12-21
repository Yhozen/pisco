// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/opengl/textures.c: what a texture is given, stores and gives back (scene.c calls it before its copies). Each
// line's pixels follow from OpenGL's rules, worked out by hand beside it. Where alpha counts, a fragment program writes
// it as the colour. A texture is drawn over whole pixels, so many to a texel that a texel is read in its middle; where
// a level is chosen by the size drawn, the levels next to it have its colour, so twice the pixels (scale=2) choose the
// same.
//   part      glTexSubImage2D into a texture, and into one the window was copied into; a rectangle that does not fit
//             (GL_INVALID_VALUE, nothing written); the whole given again after a copy
//   dxt       DXT3's and DXT5's alphas, DXT3's four colours when the first is not the greater; DXT1 there: the fourth
//             is transparent black with alpha in the format, opaque black without; sides that are no whole blocks; a
//             cube map
//   dxt part  glCompressedTexSubImage2DARB; what it refuses; pixels into a texture of blocks, which keeps the rest and
//             its other levels; an opaque black texel in a later level
//   levels    the level by the size drawn; a level missing (as if texturing were off), and not asked for
//             (GL_TEXTURE_MAX_LEVEL); a copy of the window into level 0, which leaves the others
//   order     one texture given anew between draws of a frame: each draw has the picture before it. Whole, in part, and
//             whole with a level of its own beside it
//   formats   what an internal format keeps of (200, 100, 50, 25)
//   names     deleting a bound texture, and name 0; name 0 of the cube map target is another texture
//   asked     glGetTexLevelParameteriv, glIsEnabled of a generated coordinate
//   edges     a copy of the window in three parts, as id Tech 4 copies a frame: a part, a column, a row
#include "scene.h"

static void (APIENTRY *compressed)(GLenum, GLint, GLenum, GLsizei, GLsizei, GLint, GLsizei, const void *);
static void (APIENTRY *compressed_part)(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLsizei, const void *);
enum { DXT1_RGB = 0x83F0, DXT1 = 0x83F1, DXT3 = 0x83F2, DXT5 = 0x83F3, CUBE = 0x8513, FACE = 0x8515, MAX_LEVEL = 0x813D, CLAMP_TO_EDGE = 0x812F };

static GLuint fresh(GLenum target) {
  GLuint t; glGenTextures(1, &t); glBindTexture(target, t);
  glTexParameteri(target, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glTexParameteri(target, GL_TEXTURE_WRAP_S, CLAMP_TO_EDGE); glTexParameteri(target, GL_TEXTURE_WRAP_T, CLAMP_TO_EDGE);
  return t;
}
static const unsigned char *solid(int r, int g, int b) { static unsigned char p[16 * 16 * 3]; for (int i = 0; i < 16 * 16; i++) { p[3 * i] = (unsigned char)r; p[3 * i + 1] = (unsigned char)g; p[3 * i + 2] = (unsigned char)b; } return p; }
static void image(int level, int w, int h, int r, int g, int b) { glTexImage2D(GL_TEXTURE_2D, level, GL_RGB8, w, h, 0, GL_RGB, GL_UNSIGNED_BYTE, solid(r, g, b)); }
static void part(int level, int x, int y, int w, int h, int r, int g, int b) { glTexSubImage2D(GL_TEXTURE_2D, level, x, y, w, h, GL_RGB, GL_UNSIGNED_BYTE, solid(r, g, b)); }
static void alpha(int on) { if (on) glEnable(0x8804); else glDisable(0x8804); }   // GL_FRAGMENT_PROGRAM_ARB: the texture's alpha as the colour

// a block of one colour (5:6:5) in the DXT1 formats; `n` of them
static const unsigned char *blocks(unsigned c, int n) { static unsigned char b[64]; for (int i = 0; i < n; i++) { b[8 * i] = b[8 * i + 2] = (unsigned char)c; b[8 * i + 1] = b[8 * i + 3] = (unsigned char)(c >> 8); for (int k = 4; k < 8; k++) b[8 * i + k] = 0; } return b; }
enum { RED = 0xF800, GREEN = 0x07E0, BLUE = 0x001F };

void textures(void) {
  compressed = ext("glCompressedTexImage2DARB"); compressed_part = ext("glCompressedTexSubImage2DARB");
  void (APIENTRY *bind_program)(GLenum, GLuint) = ext("glBindProgramARB"); void (APIENTRY *program_string)(GLenum, GLenum, GLsizei, const void *) = ext("glProgramStringARB");
  static const char alpha_text[] = "!!ARBfp1.0\nTEMP t;\nTEX t, fragment.texcoord[0], texture[0], 2D;\nMOV result.color, t.w;\nEND\n";
  bind_program(0x8804, 0x7777); program_string(0x8804, 0x8875, sizeof alpha_text - 1, alpha_text);
  glEnable(GL_TEXTURE_2D); glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE); glColor3ub(255, 255, 255); glPixelStorei(GL_UNPACK_ALIGNMENT, 1); glGetError();

  // part: an 8x8 texture over 64x64 pixels, 8 to a texel. (200, 100, 50) is c86432, (10, 20, 30) 0a141e
  clear(); fresh(GL_TEXTURE_2D); image(0, 8, 8, 10, 20, 30); part(0, 2, 3, 4, 2, 200, 100, 50); quad(0, 0, 64, 64);
  part(0, 6, 0, 3, 1, 0, 255, 0); part(0, -1, 0, 1, 1, 0, 255, 0); unsigned refused = glGetError(); quad(64, 0, 128, 64);   // (columns 6 to 8 of 8)
  fresh(GL_TEXTURE_2D); glCopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, 0, 100, 8, 8, 0); part(0, 2, 3, 4, 2, 200, 100, 50); quad(0, 64, 64, 128);
  sprintf(line, "opengl: part %06x %06x, refused %04x %06x, in a copy %06x %06x", px(20, 28), px(12, 28), refused, px(116, 4), px(20, 92), px(12, 92)); out(line);
  image(0, 8, 8, 1, 2, 3); quad(0, 64, 64, 128);
  sprintf(line, ", given again %06x\n", px(20, 92)); out(line);

  // dxt: 4x4 texels over 64x64 pixels, 16 to a texel. DXT3: texel i has alpha i (17 i of 255), and the first colour
  // blue, the second red: the third is two thirds blue, (85, 0, 170), though the first is not the greater
  static const unsigned char dxt3[16] = {0x10, 0x32, 0x54, 0x76, 0x98, 0xBA, 0xDC, 0xFE, 0x1F, 0x00, 0x00, 0xF8, 0x00, 0x55, 0xAA, 0xFF};
  // DXT5: the choices 0 to 7 in the first two rows, then 0. From 240 to 30 the six between are 30 apart: 210 (d2), 180
  // (b4) ... 60 (3c); from 20 to 220, the first not the greater, the four between are 40 apart, 60 (3c) ... 180 (b4),
  // and the last two are 0 and 255
  static const unsigned char down[16] = {240, 30, 0x88, 0xC6, 0xFA, 0, 0, 0, 0x00, 0xF8, 0x1F, 0x00, 0, 0, 0, 0}, up[16] = {20, 220, 0x88, 0xC6, 0xFA, 0, 0, 0, 0x00, 0xF8, 0x1F, 0x00, 0, 0, 0, 0};
  clear(); fresh(GL_TEXTURE_2D); compressed(GL_TEXTURE_2D, 0, DXT3, 4, 4, 0, 16, dxt3); quad(0, 0, 64, 64); alpha(1); quad(64, 0, 128, 64);
  sprintf(line, "opengl: dxt3 %06x %06x, alpha %06x %06x", px(8, 40), px(8, 56), px(72 + 16, 24), px(72 + 32, 40)); out(line);
  fresh(GL_TEXTURE_2D); compressed(GL_TEXTURE_2D, 0, DXT5, 4, 4, 0, 16, down); quad(0, 0, 64, 64);
  fresh(GL_TEXTURE_2D); compressed(GL_TEXTURE_2D, 0, DXT5, 4, 4, 0, 16, up); quad(64, 0, 128, 64); alpha(0);
  sprintf(line, ", dxt5 %06x %06x %06x %06x, %06x %06x %06x %06x\n", px(8, 8), px(40, 8), px(56, 8), px(56, 24), px(72, 8), px(104, 8), px(104, 24), px(120, 24)); out(line);
  // DXT1 with (66, 0, 132) first and (132, 0, 198) second, not the greater: the third colour is half of each, (99, 0,
  // 165), the fourth black: transparent with alpha in the format, opaque without
  static const unsigned char three[8] = {0x10, 0x40, 0x18, 0x80, 0x00, 0x55, 0xAA, 0xFF};
  clear(); fresh(GL_TEXTURE_2D); compressed(GL_TEXTURE_2D, 0, DXT1, 4, 4, 0, 8, three); quad(0, 0, 64, 64); alpha(1); quad(64, 0, 128, 64); alpha(0);
  fresh(GL_TEXTURE_2D); compressed(GL_TEXTURE_2D, 0, DXT1_RGB, 4, 4, 0, 8, three); quad(0, 64, 64, 128); alpha(1); quad(64, 64, 128, 128); alpha(0);
  sprintf(line, "opengl: dxt1 %06x %06x %06x, alpha %06x %06x, without %06x %06x", px(8, 8), px(8, 40), px(8, 56), px(72, 24), px(72, 56), px(8, 64 + 56), px(72, 64 + 56)); out(line);
  // 6x5 texels in 2x2 blocks: red, green, blue, white; 8 pixels a texel: the texel (5, 4) is the last block's
  unsigned char four[32]; static const unsigned colors[4] = {RED, GREEN, BLUE, 0xFFFF};
  for (int i = 0; i < 4; i++) for (int k = 0; k < 8; k++) four[8 * i + k] = blocks(colors[i], 1)[k];
  clear(); fresh(GL_TEXTURE_2D); compressed(GL_TEXTURE_2D, 0, DXT1, 6, 5, 0, 32, four); quad(0, 0, 48, 40);
  compressed(GL_TEXTURE_2D, 0, DXT1, 6, 5, 0, 31, four); refused = glGetError();   // (a byte short)
  // a cube map's six faces of a block each, red but for +x, green
  fresh(CUBE); for (int i = 0; i < 6; i++) compressed(FACE + i, 0, DXT1, 4, 4, 0, 8, blocks(i ? RED : GREEN, 1));
  glDisable(GL_TEXTURE_2D); glEnable(CUBE);
  glBegin(GL_QUADS); glTexCoord3f(1, 0.1f, 0.1f); glVertex2f(64, 0); glVertex2f(128, 0); glVertex2f(128, 64); glVertex2f(64, 64); glEnd();
  glDisable(CUBE); glEnable(GL_TEXTURE_2D); glBindTexture(CUBE, 0);
  sprintf(line, ", 6x5 %06x %06x %06x %06x, short %04x, cube %06x\n", px(28, 28), px(36, 28), px(28, 36), px(44, 36), refused, px(96, 32)); out(line);

  // dxt part: 8x8 texels of red blocks with their levels (4x4 and less blue), 8 pixels a texel. The last block becomes
  // green; then one pixel (200, 100, 50) in the first, and drawn at one pixel the texture is still blue
  clear(); fresh(GL_TEXTURE_2D); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
  compressed(GL_TEXTURE_2D, 0, DXT1, 8, 8, 0, 32, blocks(RED, 4)); for (int l = 1; l < 4; l++) compressed(GL_TEXTURE_2D, l, DXT1, 8 >> l, 8 >> l, 0, 8, blocks(BLUE, 1));
  compressed_part(GL_TEXTURE_2D, 0, 4, 4, 4, 4, DXT1, 8, blocks(GREEN, 1)); quad(0, 0, 64, 64);
  compressed_part(GL_TEXTURE_2D, 0, 2, 0, 4, 4, DXT1, 8, blocks(GREEN, 1)); unsigned aligned = glGetError();   // (not on a block)
  compressed_part(GL_TEXTURE_2D, 0, 0, 0, 4, 4, DXT5, 16, blocks(GREEN, 2)); refused = glGetError();          // (another format)
  part(0, 1, 1, 1, 1, 200, 100, 50); quad(64, 0, 128, 64); quad(0, 100, 1, 101);
  sprintf(line, "opengl: dxt part %06x %06x, refused %04x %04x, pixels %06x %06x %06x, level %06x", px(28, 28), px(36, 36), aligned, refused, px(76, 12), px(68, 4), px(100, 36), px(0, 100)); out(line);
  // the texture of 6x5 (decoded: no whole blocks), its last block's part of 2x1 texels; and an 8x8 one without alpha whose
  // level 0 is red and whose later levels are the block of three colours: their black is opaque
  fresh(GL_TEXTURE_2D); compressed(GL_TEXTURE_2D, 0, DXT1, 6, 5, 0, 32, four); compressed_part(GL_TEXTURE_2D, 0, 4, 4, 2, 1, DXT1, 8, blocks(GREEN, 1)); quad(0, 64, 48, 104);
  static const unsigned char black[8] = {0x1F, 0x00, 0x00, 0xF8, 0xFF, 0xFF, 0xFF, 0xFF};
  fresh(GL_TEXTURE_2D); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
  compressed(GL_TEXTURE_2D, 0, DXT1_RGB, 8, 8, 0, 32, blocks(RED, 4)); for (int l = 1; l < 4; l++) compressed(GL_TEXTURE_2D, l, DXT1_RGB, 8 >> l, 8 >> l, 0, 8, black);
  quad(64, 64, 128, 128); alpha(1); quad(0, 110, 1, 111); alpha(0); quad(10, 110, 11, 111);
  sprintf(line, ", 6x5 %06x %06x, black %06x %06x alpha %06x\n", px(36, 64 + 36), px(28, 64 + 36), px(96, 96), px(10, 110), px(0, 110)); out(line);

  // levels: 8x8 and 4x4 red, 2x2 and 1x1 green. At 8 pixels a texel red; at one pixel for the whole, green; with a
  // filter that does not ask for them, red
  clear(); fresh(GL_TEXTURE_2D); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
  for (int l = 0; l < 4; l++) image(l, 8 >> l, 8 >> l, l < 2 ? 255 : 0, l < 2 ? 0 : 255, 0);
  quad(0, 0, 64, 64); quad(100, 100, 101, 101);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); quad(106, 100, 107, 101); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
  sprintf(line, "opengl: levels %06x %06x %06x", px(32, 32), px(100, 100), px(106, 100)); out(line);
  glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 100, 0, 8, 8); quad(0, 64, 64, 128); quad(102, 100, 103, 101);   // (the clear's colour)
  sprintf(line, ", a copy into them %06x %06x", px(32, 96), px(102, 100)); out(line);
  fresh(GL_TEXTURE_2D); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
  image(0, 8, 8, 255, 0, 0); image(1, 4, 4, 0, 0, 255); glColor3ub(9, 9, 9); quad(0, 0, 64, 64);
  glTexParameteri(GL_TEXTURE_2D, MAX_LEVEL, 1); quad(64, 0, 128, 64); quad(104, 100, 105, 101); glColor3ub(255, 255, 255);
  sprintf(line, ", two of four %06x, asked for %06x %06x\n", px(32, 32), px(96, 32), px(104, 100)); out(line);

  // order: nothing is read back until all is drawn
  clear(); fresh(GL_TEXTURE_2D); image(0, 8, 8, 255, 0, 0); quad(0, 0, 32, 32); part(0, 0, 0, 8, 8, 0, 255, 0); quad(32, 0, 64, 32); image(0, 8, 8, 0, 0, 255); quad(64, 0, 96, 32);
  part(0, 0, 0, 4, 8, 255, 255, 0); quad(96, 0, 128, 32);
  GLuint mipped = fresh(GL_TEXTURE_2D); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
  for (int l = 0; l < 4; l++) image(l, 8 >> l, 8 >> l, l < 2 ? 255 : 0, l < 2 ? 0 : 255, 0);
  quad(0, 32, 32, 64); part(0, 0, 0, 8, 8, 0, 0, 255); quad(32, 32, 64, 64); quad(100, 100, 101, 101);
  sprintf(line, "opengl: order %06x %06x %06x %06x %06x, with levels %06x %06x %06x\n", px(16, 16), px(48, 16), px(80, 16), px(104, 16), px(120, 16), px(16, 48), px(48, 48), px(100, 100)); out(line);

  // formats: colour, then alpha. GL_LUMINANCE8 has the red as (L, L, L, 1), GL_LUMINANCE8_ALPHA8 (L, L, L, A),
  // GL_INTENSITY8 (I, I, I, I), GL_ALPHA8 A alone (the environment leaves the colour, white); GL_RGB8 alpha 1; GL_RGBA2
  // has an alpha (more bits than it asks for are kept: 25, 19)
  static const struct { GLenum internal; const char *name; } formats[] = {{0x8040, "luminance"}, {0x8045, "and alpha"}, {0x804B, "intensity"}, {0x803C, "alpha"}, {GL_RGB8, "rgb"}, {0x8055, "rgba2"}};
  static const unsigned char texel[4] = {200, 100, 50, 25};
  out("opengl: formats");
  for (int i = 0; i < 6; i++) {
    clear(); fresh(GL_TEXTURE_2D); glTexImage2D(GL_TEXTURE_2D, 0, (GLint)formats[i].internal, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, texel); quad(0, 0, 64, 64); alpha(1); quad(64, 0, 128, 64); alpha(0);
    sprintf(line, "%s %s %06x %02x", i ? "," : "", formats[i].name, px(32, 32), px(96, 32) & 255); out(line);
  }
  out("\n");

  // names: the texture deleted is unbound: name 0 is, which has no image: texturing is as if off, (9, 9, 9). Then name 0
  // has one, yellow; deleting 0 does nothing, and the cube map target's name 0 is given its own
  clear(); glDeleteTextures(1, &mipped); GLuint gone = fresh(GL_TEXTURE_2D); image(0, 8, 8, 255, 0, 0); int is = glIsTexture(gone); glDeleteTextures(1, &gone);
  glColor3ub(9, 9, 9); quad(0, 0, 64, 64); image(0, 8, 8, 255, 255, 0); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  GLuint none = 0; glDeleteTextures(1, &none); glTexImage2D(FACE, 0, GL_RGB8, 4, 4, 0, GL_RGB, GL_UNSIGNED_BYTE, solid(1, 1, 1)); quad(64, 0, 128, 64); glColor3ub(255, 255, 255);
  sprintf(line, "opengl: names %06x %06x, a texture %d, then %d %d\n", px(32, 32), px(96, 32), is, glIsTexture(gone), glIsTexture(mipped)); out(line);

  // asked: a DXT1 texture of 256x256: level 0 has 4,096 blocks of 8 bytes; no level 1
  static const unsigned char large[32768]; GLint v[5]; fresh(GL_TEXTURE_2D); compressed(GL_TEXTURE_2D, 0, DXT1, 256, 256, 0, sizeof large, large);
  glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &v[0]); glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &v[1]);
  glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, 0x86A1, &v[2]); glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, 0x86A0, &v[3]); glGetTexLevelParameteriv(GL_TEXTURE_2D, 1, GL_TEXTURE_WIDTH, &v[4]);   // GL_TEXTURE_COMPRESSED_ARB, _COMPRESSED_IMAGE_SIZE_ARB
  glEnable(GL_TEXTURE_GEN_T); int on = glIsEnabled(GL_TEXTURE_GEN_T); glDisable(GL_TEXTURE_GEN_T);
  sprintf(line, "opengl: asked %d %04x %d %d, no level %d, enabled %d %d\n", (int)v[0], (unsigned)v[1], (int)v[2], (int)v[3], (int)v[4], on, glIsEnabled(GL_TEXTURE_GEN_T)); out(line);

  // edges: the window's left half red, its right half green. 8x8 of it at the border go into an 8x8 part of a 16x16
  // texture, the part's last column (green) once more beside it and its last row above it; the corner keeps (10, 20, 30)
  clear(); glDisable(GL_TEXTURE_2D); glColor3ub(255, 0, 0); quad(0, 0, 64, 128); glColor3ub(0, 255, 0); quad(64, 0, 128, 128); glColor3ub(255, 255, 255); glEnable(GL_TEXTURE_2D);
  fresh(GL_TEXTURE_2D); image(0, 16, 16, 10, 20, 30);
  glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 60, 0, 8, 8); glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 8, 0, 67, 0, 1, 8); glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 8, 60, 7, 8, 1);
  quad(0, 0, 128, 128);   // (8 pixels a texel)
  sprintf(line, "opengl: edges %06x %06x, %06x, %06x %06x, %06x\n", px(28, 20), px(36, 20), px(68, 20), px(28, 68), px(36, 68), px(76, 76)); out(line);
  // the window as it was (scene.c's copy reads it): the two squares of the stencil part
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4); glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE); glDisable(GL_TEXTURE_2D);
  clear(); glColor3ub(255, 0, 0); quad(32, 32, 64, 64); glColor3ub(0, 0, 255); quad(64, 32, 96, 64);
}
