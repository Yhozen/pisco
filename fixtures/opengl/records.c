// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/opengl/records.c: what scene.c asks of the fixed-function fragment stage and of the stencil test, further:
//   functions    each function of GL_ARB_texture_env_combine and _dot3 for the colour, each operand
//   alpha        the same for the alpha, seen by a blend with it; GL_DOT3_RGBA's alpha has the alpha's scale
//   two units    the second unit reads what the first gave, and its own environment colour
//   eye          GL_EYE_LINEAR: the plane was given with another modelview matrix than the draw's
//   at the reference   an alpha equal to the alpha test's reference is not greater than it
//   operations   the stencil's operation where its test fails, where the depth test fails, where both pass
//   masks        the stencil's write mask and its comparison's mask, and a clear through the write mask
//   environment mistakes   only with --mistake: values the environment does not take are errors
#include "scene.h"

enum { COMBINE = 0x8570, COMBINE_RGB = 0x8571, COMBINE_ALPHA = 0x8572, RGB_SCALE = 0x8573, ALPHA_SCALE = 0x0D1C, SOURCE_RGB = 0x8580, SOURCE_ALPHA = 0x8588, OPERAND_RGB = 0x8590, OPERAND_ALPHA = 0x8598,
       ADD_SIGNED = 0x8574, INTERPOLATE = 0x8575, SUBTRACT = 0x84E7, DOT3_RGB = 0x86AE, DOT3_RGBA = 0x86AF, CONSTANT = 0x8576, PRIMARY = 0x8577, PREVIOUS = 0x8578, TEXTURE0 = 0x84C0,
       COLOR = GL_SRC_COLOR, NOT_COLOR = GL_ONE_MINUS_SRC_COLOR, ALPHA = GL_SRC_ALPHA, NOT_ALPHA = GL_ONE_MINUS_SRC_ALPHA };
static void env(GLenum p, GLint v) { glTexEnvi(GL_TEXTURE_ENV, p, v); }
static void env_color(int r, int g, int b, int a) { float v[4] = {r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f}; glTexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, v); }
// a function, its scale, its arguments' sources and operands
static void combine_rgb(int f, int scale, int s0, int o0, int s1, int o1) {
  env(COMBINE_RGB, f); env(RGB_SCALE, scale); env(SOURCE_RGB, s0); env(OPERAND_RGB, o0); env(SOURCE_RGB + 1, s1); env(OPERAND_RGB + 1, o1);
}
static void combine_alpha(int f, int scale, int s0, int o0, int s1, int o1) {
  env(COMBINE_ALPHA, f); env(ALPHA_SCALE, scale); env(SOURCE_ALPHA, s0); env(OPERAND_ALPHA, o0); env(SOURCE_ALPHA + 1, s1); env(OPERAND_ALPHA + 1, o1);
}
static void cell(int i) { quad(16.0f * (float)i, 0, 16.0f * (float)i + 16, 16); }
static unsigned cell_px(int i) { return px(16 * i + 8, 8); }

static void environment(void) {
  static const unsigned char one[3] = {200, 100, 50}, ends[3] = {255, 0, 255}, four[12] = {250, 10, 10, 10, 250, 10, 10, 10, 250, 250, 250, 10};
  void (APIENTRY *active)(GLenum) = ext("glActiveTextureARB");
  GLuint t = texture(1, 1, one), bias = texture(1, 1, ends);

  // functions: the texture is (200, 100, 50, 255), the colour (51, 40, 60, 51). 255 less the texture; the texture by
  // 1 - 51 / 255 = 0.8; the sum; twice the sum less 0.5: 2 * 251 - 255 = 247, 25 and less than 0; the texture less
  // the colour: 149, 60 and less than 0. The dot product, of (1, 0, 1) and (200, 100, 90) / 255, is
  // 4 * (0.5 * (r - 0.5) - 0.5 * (g - 0.5) + 0.5 * (b - 0.5)) = 2 * (r - g + b) - 1: 2 * 190 - 255 = 125
  clear(); glEnable(GL_TEXTURE_2D); glBindTexture(GL_TEXTURE_2D, t); env(GL_TEXTURE_ENV_MODE, COMBINE);
  combine_alpha(GL_REPLACE, 1, PRIMARY, ALPHA, PRIMARY, ALPHA); glColor4ub(51, 40, 60, 51);
  combine_rgb(GL_REPLACE, 1, GL_TEXTURE, NOT_COLOR, PRIMARY, COLOR); cell(0);
  combine_rgb(GL_MODULATE, 1, GL_TEXTURE, COLOR, PRIMARY, NOT_ALPHA); cell(1);
  combine_rgb(GL_ADD, 1, GL_TEXTURE, COLOR, PRIMARY, COLOR); cell(2);
  combine_rgb(ADD_SIGNED, 2, GL_TEXTURE, COLOR, PRIMARY, COLOR); cell(3);
  combine_rgb(SUBTRACT, 1, GL_TEXTURE, COLOR, PRIMARY, COLOR); cell(4);
  glBindTexture(GL_TEXTURE_2D, bias); glColor4ub(200, 100, 90, 51);
  combine_rgb(DOT3_RGB, 1, GL_TEXTURE, COLOR, PRIMARY, COLOR); cell(5);
  sprintf(line, "opengl: functions %06x %06x %06x %06x %06x %06x\n", cell_px(0), cell_px(1), cell_px(2), cell_px(3), cell_px(4), cell_px(5)); out(line);

  // alpha: white by the alpha. The colour's alpha is 100, the environment's 51, the texture's 255. 100 * 0.8 = 80;
  // 151; 2 * 151 - 255 = 47; 100 - 51 = 49; from 255 to 100 by 0.2: 20 + 204 = 224. The dot product of (1, 0, 1) and
  // (250, 100, 54) / 255 is 2 * 204 - 255 = 153: the colour, twice that, is white, and the alpha, once, 153
  clear(); glBindTexture(GL_TEXTURE_2D, t); env_color(255, 255, 255, 51); glColor4ub(0, 0, 0, 100);
  glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ZERO);
  combine_rgb(GL_REPLACE, 1, CONSTANT, COLOR, CONSTANT, COLOR); env(SOURCE_ALPHA + 2, CONSTANT); env(OPERAND_ALPHA + 2, ALPHA);
  combine_alpha(GL_MODULATE, 1, PRIMARY, ALPHA, CONSTANT, NOT_ALPHA); cell(0);
  combine_alpha(GL_ADD, 1, PRIMARY, ALPHA, CONSTANT, ALPHA); cell(1);
  combine_alpha(ADD_SIGNED, 2, PRIMARY, ALPHA, CONSTANT, ALPHA); cell(2);
  combine_alpha(SUBTRACT, 1, PRIMARY, ALPHA, CONSTANT, ALPHA); cell(3);
  combine_alpha(INTERPOLATE, 1, PRIMARY, ALPHA, GL_TEXTURE, ALPHA); cell(4);
  glBindTexture(GL_TEXTURE_2D, bias); glColor4ub(250, 100, 54, 7);
  combine_alpha(GL_REPLACE, 1, PRIMARY, ALPHA, PRIMARY, ALPHA); combine_rgb(DOT3_RGBA, 2, GL_TEXTURE, COLOR, PRIMARY, COLOR); cell(5);
  glDisable(GL_BLEND); env(RGB_SCALE, 1);
  sprintf(line, "opengl: alpha %06x %06x %06x %06x %06x %06x\n", cell_px(0), cell_px(1), cell_px(2), cell_px(3), cell_px(4), cell_px(5)); out(line);

  // two units: the first gives its texture, (200, 100, 50); the second adds its environment's (10, 20, 30) to that
  clear(); glBindTexture(GL_TEXTURE_2D, t); env(GL_TEXTURE_ENV_MODE, GL_REPLACE); glColor3ub(255, 0, 0);
  active(TEXTURE0 + 1); glEnable(GL_TEXTURE_2D); glBindTexture(GL_TEXTURE_2D, bias); env(GL_TEXTURE_ENV_MODE, COMBINE); env_color(10, 20, 30, 255);
  combine_rgb(GL_ADD, 1, PREVIOUS, COLOR, CONSTANT, COLOR); cell(0);
  env(GL_TEXTURE_ENV_MODE, GL_MODULATE); glDisable(GL_TEXTURE_2D); active(TEXTURE0);
  sprintf(line, "opengl: two units %06x\n", cell_px(0)); out(line);

  // eye: s = x / 128 where the plane is given, 32 to the right of the window: s = (x - 32) / 128 on the window, wherever
  // the draw's own matrix puts its vertices. Of four texels, x = 48 reads the first, 80 the second, 16 (repeated) the last
  static const float plane[4] = {1.0f / N, 0, 0, 0};
  clear(); texture(4, 1, four); glTranslatef(32, 0, 0);
  glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR); glTexGenfv(GL_S, GL_EYE_PLANE, plane); glEnable(GL_TEXTURE_GEN_S);
  glLoadIdentity(); glTranslatef(16, 0, 0); quad(-16, 0, N - 16, 32); glLoadIdentity(); glDisable(GL_TEXTURE_GEN_S);
  sprintf(line, "opengl: eye %06x %06x %06x\n", px(48, 8), px(80, 8), px(16, 8)); out(line);
  glDisable(GL_TEXTURE_2D);

  // at the reference: an alpha of 102 against 102 / 255 is not greater (the clear's colour stays), and is greater or equal
  clear(); glColor4ub(0, 255, 0, 102); glEnable(GL_ALPHA_TEST);
  glAlphaFunc(GL_GREATER, 102 / 255.0f); cell(0); glAlphaFunc(GL_GEQUAL, 102 / 255.0f); cell(1); glDisable(GL_ALPHA_TEST);
  sprintf(line, "opengl: at the reference %06x %06x\n", cell_px(0), cell_px(1)); out(line);
}

// a colour where the stencil test passes, over x0..x1-1, y0..y1-1
static void where(GLenum f, int ref, unsigned mask, unsigned rgb, float x0, float y0, float x1, float y1) {
  glStencilFunc(f, ref, mask); glColor3ub((GLubyte)(rgb >> 16), (GLubyte)(rgb >> 8), (GLubyte)rgb); quad(x0, y0, x1, y1);
}
static void stencil(void) {
  // operations: the stencil is 1 on the right, 0 on the left; the upper half has a depth of 0.25. A square at 0.5 where
  // the stencil is 1: on the left the test fails, and 0 inverted is 255; above on the right it is behind, and 1 counted
  // up is 2; below on the right both pass, and it is 0. Red where it is 255, green where 2, blue where 0
  glClearStencil(0); glClear(GL_STENCIL_BUFFER_BIT); clear(); glEnable(GL_STENCIL_TEST); glEnable(GL_DEPTH_TEST); glColorMask(0, 0, 0, 0);
  glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP); glStencilFunc(GL_ALWAYS, 0, 255);
  glBegin(GL_QUADS); glVertex3f(0, 64, 0.5f); glVertex3f(N, 64, 0.5f); glVertex3f(N, N, 0.5f); glVertex3f(0, N, 0.5f); glEnd();
  glDisable(GL_DEPTH_TEST); glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE); glStencilFunc(GL_ALWAYS, 1, 255); quad(64, 0, N, N);
  glEnable(GL_DEPTH_TEST); glStencilOp(GL_INVERT, GL_INCR, GL_ZERO); glStencilFunc(GL_EQUAL, 1, 255); quad(0, 0, N, N);
  glDisable(GL_DEPTH_TEST); glColorMask(1, 1, 1, 1); glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
  where(GL_EQUAL, 255, 255, 0xFF0000, 0, 0, N, N); where(GL_EQUAL, 2, 255, 0x00FF00, 0, 0, N, N); where(GL_EQUAL, 0, 255, 0x0000FF, 0, 0, N, N);
  sprintf(line, "opengl: operations %06x %06x, %06x, %06x\n", px(32, 32), px(32, 96), px(96, 96), px(96, 32)); out(line);

  // masks: the stencil is F0, and 35 written through 0F on the left makes it F5. Red where it is F5, in the lowest
  // rows; green where its low four bits are 5's, above them. A clear to 0A through 0F leaves FA everywhere: blue
  glClearStencil(0xF0); glClear(GL_STENCIL_BUFFER_BIT); clear(); glColorMask(0, 0, 0, 0);
  glStencilMask(0x0F); glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE); glStencilFunc(GL_ALWAYS, 0x35, 255); quad(0, 0, 64, N);
  glStencilMask(255); glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP); glColorMask(1, 1, 1, 1);
  where(GL_EQUAL, 0xF5, 255, 0xFF0000, 0, 0, N, 32); where(GL_EQUAL, 0x25, 0x0F, 0x00FF00, 0, 32, N, 64);
  glStencilMask(0x0F); glClearStencil(0x0A); glClear(GL_STENCIL_BUFFER_BIT); glStencilMask(255);
  where(GL_EQUAL, 0xFA, 255, 0x0000FF, 0, 64, N, N);
  sprintf(line, "opengl: masks %06x %06x, %06x %06x, %06x %06x\n", px(16, 16), px(96, 16), px(16, 48), px(96, 48), px(16, 96), px(96, 96)); out(line);
  glDisable(GL_STENCIL_TEST);
}

void records(int mistake) {
  environment(); stencil();
  if (mistake) {   // GL_MODULATE_ADD_ATI, another unit's texture as a source, GL_COMBINE4_NV: of extensions not offered; a scale of 3
    GLenum e[4]; env(COMBINE_RGB, 0x8744); e[0] = glGetError(); env(SOURCE_RGB, TEXTURE0 + 1); e[1] = glGetError();
    env(GL_TEXTURE_ENV_MODE, 0x8503); e[2] = glGetError(); env(RGB_SCALE, 3); e[3] = glGetError();
    sprintf(line, "opengl: environment mistakes: errors %04x %04x %04x %04x\n", e[0], e[1], e[2], e[3]); out(line);
  }
  // the window as it was (scene.c's copy reads it): the two squares of the stencil part
  clear(); glColor3ub(255, 0, 0); quad(32, 32, 64, 64); glColor3ub(0, 0, 255); quad(64, 32, 96, 64);
}
