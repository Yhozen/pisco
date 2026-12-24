// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/opengl/arb.c: a part of scene.c: a pixel for each instruction of GL_ARB_vertex_program and
// GL_ARB_fragment_program, and for what the two extensions say of a program's place in the pipeline. A row of the
// table is an 8x8 square drawn with its programs (0: the fixed function), its colour the register t; what each must be
// is worked out in its comment, in fifths where it can be: 0.2 is 33, 0.4 66, 0.6 99, 0.8 cc. Printed as rrggbbaa.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>
__declspec(dllimport) int sprintf(char *, const char *, ...);

#define REGISTERS "PARAM a = { 0.2, 0.4, 0.6, 0.8 }; PARAM b = { 0.6, 0.2, 0.4, 1 }; PARAM n = { -0.4, 0.4, -0.2, 0.6 };\n" \
  "PARAM s = { 0.9272952, 1.5157166, 0.64, 0.5 }; PARAM r = { 1.25, -6.25, -1.3219281, 0 }; TEMP t;\n"
#define FP(body) "!!ARBfp1.0\n" REGISTERS body "\nMOV result.color, t;\nEND\n"
#define FP_FOG(option, body) "!!ARBfp1.0\nOPTION " option ";\n" REGISTERS body "\nMOV result.color, t;\nEND\n"
#define VP(body) "!!ARBvp1.0\nOPTION ARB_position_invariant;\n" REGISTERS body "\nMOV result.color, t;\nEND\n"
#define VP_OWN(body) "!!ARBvp1.0\nPARAM mvp[4] = { state.matrix.mvp }; ATTRIB p = vertex.position;\n" REGISTERS \
  "DP4 result.position.x, mvp[0], p; DP4 result.position.y, mvp[1], p; DP4 result.position.z, mvp[2], p; DP4 result.position.w, mvp[3], p;\n" body "\nMOV result.color, t;\nEND\n"
enum { FOG = 1, CLIP = 2, ALPHA = 4 };   // linear fog of the fixed function; a clip plane that refuses every point; alpha at most 1
static const struct { const char *name, *vp, *fp; int state; } rows[] = {
  // the pixel is (3, 2): fragment.position is its middle, counted from the window's lower left corner
  {"position", 0, FP("FLR t, fragment.position; MAD t, t, { 0.003921569, 0.003921569, 0, 0 }, { 0, 0, 1, 1 };"), 0},
  {"ABS", 0, FP("ABS t, n;"), 0},                               // 0.4 0.4 0.2 0.6
  {"ADD", 0, FP("ADD t, a, b;"), 0},                            // 0.8 0.6 1 1.8
  {"CMP", 0, FP("CMP t, n, a, b;"), 0},                         // a where n is below 0, else b: 0.2 0.2 0.6 1
  {"COS", 0, FP("COS t, s.x;"), 0},                             // the angle of the 3 4 5 triangle: 0.6
  {"DP3", 0, FP("DP3 t, a, b;"), 0},                            // 0.12 + 0.08 + 0.24 = 0.44: 112.2
  {"DP4", 0, FP("DP4 t, a, n;"), 0},                            // -0.08 + 0.16 - 0.12 + 0.48 = 0.44
  {"DPH", 0, FP("DPH t, a, n;"), 0},                            // -0.04 and the second's w: 0.56: 142.8
  {"DST", 0, FP("DST t, a, b;"), 0},                            // 1, 0.4 * 0.2 = 0.08: 20.4, a's z, b's w
  {"EX2", 0, FP("EX2 t, r.z;"), 0},                             // 0.4
  {"FLR", 0, FP("FLR t, n; ADD t, t, 1;"), 0},                  // -1 0 -1 0, and 1
  {"FRC", 0, FP("FRC t, n;"), 0},                               // -0.4 is 0.6 above -1: 0.6 0.4 0.8 0.6
  {"KIL", 0, FP("MOV t, a; KIL b;"), 0},                        // nothing of b is below 0: drawn
  {"KIL", 0, FP("MOV t, a; KIL n;"), 0},                        // the clear's colour
  {"LG2", 0, FP("LG2 t, s.y;"), 0},                             // 0.6
  {"LIT", 0, FP("LIT t, { 0.4, 0.5, 0, 2 };"), 0},              // 1, 0.4, 0.5 squared: 63.75, 1
  {"LIT", 0, FP("LIT t, { -0.4, 0.5, 0, 2 };"), 0},             // away from the light: 1 0 0 1
  {"LIT", 0, FP("LIT t, { 0.4, 0, 0, 0 };"), 0},                // 0 to the power 0 is 1
  {"LRP", 0, FP("LRP t, a, b, 1;"), 0},                         // a b + (1 - a): 0.92 0.68 0.64 1: 234.6 173.4 163.2 255
  {"MAD", 0, FP("MAD t, a, b, a;"), 0},                         // 0.32 0.48 0.84 1.6: 81.6 122.4 214.2 255
  {"MAX", 0, FP("MAX t, a, b;"), 0},                            // 0.6 0.4 0.6 1
  {"MIN", 0, FP("MIN t, a, b;"), 0},                            // 0.2 0.2 0.4 0.8
  {"MOV", 0, FP("MOV t, -n.yxwz;"), 0},                         // -0.4 0.4 -0.6 0.2
  {"MOV", 0, FP("MOV t, b; MOV t.xy, t.yxzw;"), 0},             // read before it is written: 0.2 0.6 0.4 1
  {"MUL", 0, FP("MUL t, a, b;"), 0},                            // 0.12 0.08 0.24 0.8: 30.6 20.4 61.2
  {"POW", 0, FP("POW t, s.z, s.w;"), 0},                        // 0.8
  {"RCP", 0, FP("RCP t, r.x;"), 0},                             // 0.8
  {"RSQ", 0, FP("RSQ t, r.y;"), 0},                             // of the absolute value: 0.4
  {"_SAT", 0, FP("ADD_SAT t, a, b; SUB t, t, 0.2;"), 0},        // 0.8 0.6 1 1, less 0.2
  {"SCS", 0, FP("MOV t, a; SCS t.xy, s.x;"), 0},                // 0.6 0.8, and a's z and w
  {"SGE", 0, FP("SGE t, a, { 0.2, 0.5, 0.6, 0 };"), 0},         // 1 0 1 1
  {"SIN", 0, FP("SIN t, s.x;"), 0},                             // 0.8
  {"SLT", 0, FP("SLT t, a, { 0.2, 0.5, 0.6, 0 };"), 0},         // 0 1 0 0
  {"SUB", 0, FP("SUB t, b, a;"), 0},                            // 0.4 -0.2 -0.2 0.2
  {"SWZ", 0, FP("SWZ t, n, w, -x, 1, 0;"), 0},                  // 0.6 0.4 1 0
  {"XPD", 0, FP("MOV t, a; XPD t.xyz, n, b;"), 0},              // 0.16 + 0.04, -0.12 + 0.16: 10.2, -0.08 - 0.24, and a's w
  {"TEX", 0, FP("TEX t, { 0.375, 0.5 }, texture[0], 2D;"), 0},  // the second of four texels
  {"TXP", 0, FP("TXP t, { 1.25, 1, 0, 2 }, texture[0], 2D;"), 0},   // at 0.625: the third
  {"TXB", 0, FP("MOV t, fragment.texcoord[0]; MOV t.w, 8; TXB t, t, texture[1], 2D;"), 0},   // the smallest level: blue
  {"TEX", 0, FP("TEX t, fragment.texcoord[0], texture[1], 2D;"), 0},                         // the largest: red
  {"CUBE", 0, FP("TEX t, { 0.1, -1, 0.1 }, texture[2], CUBE;"), 0},   // the face of -y, 3: 120 100 0
  {"parameters", 0, FP("ADD t, program.local[95], program.env[95];"), 0},   // 0.2 0.4 0.6 0.8 and 0.4 0.2 0 0.2
  {"constants", 0, FP("RCP t.x, r.w; MUL t.x, t.x, 0.1; MOV t.yzw, a;"), 0},   // 1 / 0: past every colour
  // a vertex program's own
  {"EXP", VP("EXP t, { 1.5 }.x; MUL t, t, { 0.2, 0.8, 0.2, 1 };"), 0, 0},     // 2 to the 1, 0.5, 2 to the 1.5: 0.4 0.4 144.2 1
  {"LOG", VP("LOG t, { -6 }.x; MUL t, t, { 0.4, 0.4, 0.2, 1 };"), 0, 0},      // of 6: 2, 6 / 4, 2.585: 0.8 0.6 131.8 1
  // (an array read by an address, both by their aliases; -0.3 is -1 rounded down)
  {"ARL", VP("PARAM m[3] = { { 1, 0, 0, 1 }, { 0, 1, 0, 1 }, program.local[95] }; ADDRESS i$; ALIAS i = i$; ALIAS table = m; ARL i.x, { 1.7 }.x; MOV t, table[i.x + 1];"), 0, 0},    // the last
  {"ARL", VP("PARAM m[3] = { { 1, 0, 0, 1 }, { 0, 1, 0, 1 }, program.local[95] }; ADDRESS i$; ALIAS i = i$; ALIAS table = m; ARL i.x, { -0.3 }.x; MOV t, table[i.x + 1];"), 0, 0},   // the first
  {"array", VP("PARAM all[96] = { program.env[0..95] }; MOV t, all[95];"), 0, 0},   // as many parameters as the extension asks for: 0.4 0.2 0 0.2
  {"back", "!!ARBvp1.0 OPTION ARB_position_invariant; MOV result.color, { 0.2, 0.4, 0.6, 0.8 }; MOV result.color.back, 1; END", 0, 0},   // the front colour is drawn
  {"own", VP_OWN("MOV t, a;"), 0, 0},
  // between the stages
  {"clamped", VP("MOV t, 2;"), FP("MUL t, fragment.color, 0.4;"), 0},   // a vertex colour is at most 1: 0.4
  {"alpha", 0, FP("MOV t, 1.5;"), ALPHA},                               // so is the alpha the test reads: drawn
  // fog at 0.6 from 0 to 1 is 0.4 of the colour and 0.6 of the fog's green: 0.08 0.76 0.24. Its density makes
  // exp(-0.8513760 * 0.6) 0.6: 0.12 0.64 0.36, and exp2 0.7703: 0.1541 0.5378 0.4622
  {"fog", 0, FP_FOG("ARB_fog_linear", "MOV t, a;"), 0}, {"exp", 0, FP_FOG("ARB_fog_exp", "MOV t, a;"), 0}, {"exp2", 0, FP_FOG("ARB_fog_exp2", "MOV t, a;"), 0},
  {"fogcoord", 0, FP("MOV t, fragment.fogcoord;"), 0},                  // the square is 0.6 from the eye: 0.6 0 0 1
  {"fogcoord", VP("MOV t, a; MOV result.fogcoord.x, -0.6;"), FP("MOV t, -fragment.fogcoord;"), 0},   // 0.6 0 0 -1
  {"fogcoord", VP("MOV t, a; MOV result.fogcoord.x, 0.6;"), 0, FOG},    // the fixed function's fog takes it
  // clip plane 0 cuts the fixed function's and a position-invariant program's vertices, no other program's
  {"clip", 0, 0, CLIP}, {"clip", 0, FP("MOV t, a;"), CLIP}, {"clip", VP("MOV t, a;"), 0, CLIP}, {"clip", VP("MOV t, a;"), FP("MOV t, a;"), CLIP},
  {"clip", VP_OWN("MOV t, a;"), 0, CLIP}, {"clip", VP_OWN("MOV t, a;"), FP("MOV t, a;"), CLIP},
};
enum { ROWS = sizeof rows / sizeof *rows };
_Static_assert(ROWS <= 64, "the squares fill the window's lower 128x32: scene.c's copy reads what is above");

static void (APIENTRY *bind_program)(GLenum, GLuint);
static void (APIENTRY *program_string)(GLenum, GLenum, GLsizei, const void *);
static void (APIENTRY *env_parameter)(GLenum, GLuint, GLfloat, GLfloat, GLfloat, GLfloat);
static void (APIENTRY *local_parameter)(GLenum, GLuint, GLfloat, GLfloat, GLfloat, GLfloat);
static void (APIENTRY *get_program)(GLenum, GLenum, GLint *);
static void (APIENTRY *active_texture)(GLenum);
static void out(const char *s) { DWORD n = 0, w; while (s[n]) n++; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, n, &w, 0); }
enum { VERTEX = 0x8620, FRAGMENT = 0x8804 };   // GL_VERTEX_PROGRAM_ARB, GL_FRAGMENT_PROGRAM_ARB

static void load(GLenum target, const char *text) {
  int n = 0; if (!text) { glDisable(target); return; }
  while (text[n]) n++;
  glEnable(target); program_string(target, 0x8875, n, text);   // GL_PROGRAM_FORMAT_ASCII_ARB
}
static void image(GLenum target, int level, int w, const unsigned char *rgba) { glTexImage2D(target, level, GL_RGBA, w, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba); }
static void nearest(GLenum target, GLenum min) { glTexParameteri(target, GL_TEXTURE_MIN_FILTER, min); glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_NEAREST); }

void arb(void) {
  static char line[512]; static unsigned char px[128 * 32][4]; GLuint names[3];
  bind_program = (void *)wglGetProcAddress("glBindProgramARB"); program_string = (void *)wglGetProcAddress("glProgramStringARB"); get_program = (void *)wglGetProcAddress("glGetProgramivARB");
  env_parameter = (void *)wglGetProcAddress("glProgramEnvParameter4fARB"); local_parameter = (void *)wglGetProcAddress("glProgramLocalParameter4fARB"); active_texture = (void *)wglGetProcAddress("glActiveTextureARB");
  // unit 0: four texels; unit 1: 2x1 texels of red, and a level of blue; unit 2: a cube map, face i (40 i, 100, 0)
  static const unsigned char four[16] = {250, 10, 10, 255, 10, 250, 10, 255, 10, 10, 250, 255, 250, 250, 10, 255}, red[8] = {255, 0, 0, 255, 255, 0, 0, 255}, blue[4] = {0, 0, 255, 255};
  glGenTextures(3, names);
  glBindTexture(GL_TEXTURE_2D, names[0]); image(GL_TEXTURE_2D, 0, 4, four); nearest(GL_TEXTURE_2D, GL_NEAREST);
  active_texture(0x84C1); glBindTexture(GL_TEXTURE_2D, names[1]); image(GL_TEXTURE_2D, 0, 2, red); image(GL_TEXTURE_2D, 1, 1, blue); nearest(GL_TEXTURE_2D, GL_NEAREST_MIPMAP_NEAREST);
  active_texture(0x84C2); glBindTexture(0x8513, names[2]); nearest(0x8513, GL_NEAREST);   // GL_TEXTURE_CUBE_MAP
  for (int i = 0; i < 6; i++) { unsigned char face[4] = {(unsigned char)(40 * i), 100, 0, 255}; image(0x8515 + i, 0, 1, face); }
  active_texture(0x84C0);

  static const float green[4] = {0, 1, 0, 0}; static const double nothing[4] = {0, 0, 0, -1};
  glFogi(GL_FOG_MODE, GL_LINEAR); glFogf(GL_FOG_START, 0); glFogf(GL_FOG_END, 1); glFogf(GL_FOG_DENSITY, 0.8513760f); glFogfv(GL_FOG_COLOR, green);
  glClipPlane(GL_CLIP_PLANE0, nothing); glAlphaFunc(GL_LEQUAL, 1);
  bind_program(VERTEX, 101); bind_program(FRAGMENT, 102);
  for (int i = 0; i < 2; i++) { GLenum target = i ? FRAGMENT : VERTEX; env_parameter(target, 95, 0.4f, 0.2f, 0, 0.2f); local_parameter(target, 95, 0.2f, 0.4f, 0.6f, 0.8f); }
  glClearColor(32 / 255.0f, 64 / 255.0f, 128 / 255.0f, 1); glEnable(GL_SCISSOR_TEST); glScissor(0, 0, 128, 32); glClear(GL_COLOR_BUFFER_BIT); glDisable(GL_SCISSOR_TEST);
  glDisable(GL_TEXTURE_2D); glColor4f(0.2f, 0.4f, 0.6f, 0.8f);
  float at[4][3]; static const float st[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
  glVertexPointer(3, GL_FLOAT, 0, at); glTexCoordPointer(2, GL_FLOAT, 0, st); glEnableClientState(GL_VERTEX_ARRAY); glEnableClientState(GL_TEXTURE_COORD_ARRAY);
  for (int i = 0; i < ROWS; i++) {
    for (int k = 0; k < 4; k++) { at[k][0] = 8 * (i % 16 + st[k][0]); at[k][1] = 8 * (i / 16 + st[k][1]); at[k][2] = -0.6f; }
    load(VERTEX, rows[i].vp); load(FRAGMENT, rows[i].fp);
    static const GLenum states[3] = {GL_FOG, GL_CLIP_PLANE0, GL_ALPHA_TEST};
    for (int k = 0; k < 3; k++) if (rows[i].state >> k & 1) glEnable(states[k]); else glDisable(states[k]);
    glDrawArrays(GL_QUADS, 0, 4);
    if (glGetError()) { sprintf(line, "opengl: arb: row %d, %s, is refused: %s\n", i, rows[i].name, glGetString(0x8874)); out(line); }   // GL_PROGRAM_ERROR_STRING_ARB
  }
  load(VERTEX, 0); load(FRAGMENT, 0); glDisable(GL_CLIP_PLANE0);
  glDisableClientState(GL_VERTEX_ARRAY); glDisableClientState(GL_TEXTURE_COORD_ARRAY);
  glReadPixels(0, 0, 128, 32, GL_RGBA, GL_UNSIGNED_BYTE, px);
  for (int i = 0; i < ROWS; i++) {   // (each square's pixel (3, 2))
    const unsigned char *p = px[128 * (8 * (i / 16) + 2) + 8 * (i % 16) + 3];
    sprintf(line, "%s %s %02x%02x%02x%02x%s", i % 6 ? "" : "opengl: arb", rows[i].name, p[0], p[1], p[2], p[3], i % 6 == 5 || i == ROWS - 1 ? "\n" : ","); out(line);
  }
  // the least the extensions ask for: GL_MAX_PROGRAM_PARAMETERS_ARB, _LOCAL_PARAMETERS_ARB, _ENV_PARAMETERS_ARB, and GL_MAX_VERTEX_ATTRIBS_ARB
  GLint v[3], f[3], n = 0; static const GLenum limits[3] = {0x88A9, 0x88B4, 0x88B5}; glGetIntegerv(0x8869, &n);
  for (int k = 0; k < 3; k++) { get_program(VERTEX, limits[k], &v[k]); get_program(FRAGMENT, limits[k], &f[k]); }
  int enough = n >= 16; for (int k = 0; k < 3; k++) enough &= v[k] >= 96 && f[k] >= 24;
  sprintf(line, enough ? "opengl: arb limits enough\n" : "opengl: arb limits %d %d %d, %d %d %d, %d attributes\n", v[0], v[1], v[2], f[0], f[1], f[2], n); out(line);
}
