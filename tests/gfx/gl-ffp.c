// SPDX-License-Identifier: GPL-2.0-or-later
// gl-ffp <out folder> [keys.txt]: writes the WGSL of OpenGL's fixed-function stages (rt/windows-x86/gl_ffp.c) for
// every texture-unit set-up (each unit off, or on with each environment and base format), for a cube map and the
// combine environment's functions, sources, operands and scales, and for every alpha test, fog mode and the clip
// plane with one of them; then for each key in keys.txt (hex, as a run's log prints
// them). One file a shader; a line each on stdout: "<file> <key> <what it is>". tests/gfx/gl-ffp.sh validates them.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gl_ffp.h"

static char text[16384]; static int written, failed;
static void emit(const char *dir, const GlFragmentKey *k) {
  char hex[2 * sizeof *k + 1], what[256], path[512];
  for (size_t i = 0; i < sizeof *k; i++) sprintf(hex + 2 * i, "%02x", ((const unsigned char *)k)[i]);
  gl_fragment_describe(k, what, sizeof what);
  size_t n = gl_fragment_wgsl(k, text, sizeof text);
  if (!n) { printf("%s FAILED %s: %s\n", hex, what, text); failed++; return; }
  snprintf(path, sizeof path, "%s/fs-%s.wgsl", dir, hex);
  FILE *f = fopen(path, "w"); if (!f) { perror(path); exit(2); }
  fwrite(text, 1, n, f); fclose(f); written++;
  printf("fs-%s.wgsl %s %s\n", hex, hex, what);
}
int main(int argc, char **argv) {
  if (argc < 2) { fprintf(stderr, "usage: gl-ffp <out folder> [keys.txt]\n"); return 2; }
  size_t n = gl_vertex_wgsl(text, sizeof text);
  if (!n) { printf("vs FAILED: %s\n", text); return 1; }
  char path[512]; snprintf(path, sizeof path, "%s/vs.wgsl", argv[1]);
  FILE *f = fopen(path, "w"); fwrite(text, 1, n, f); fclose(f); written++;
  printf("vs.wgsl - the vertex stage\n");
  for (int a = 0; a < 16; a++) for (int b = 0; b < 16; b++) {   // a unit: 0 off, else 1 + environment * 3 + base format
    GlFragmentKey k = {0};
    if (a) { k.unit_on[0] = 1; k.env[0] = (unsigned char)((a - 1) / 3); k.base[0] = (unsigned char)((a - 1) % 3); }
    if (b) { k.unit_on[1] = 1; k.env[1] = (unsigned char)((b - 1) / 3); k.base[1] = (unsigned char)((b - 1) % 3); }
    emit(argv[1], &k);
  }
  // a cube map on a unit, with each environment; and GL_ARB_texture_env_combine: each function for the colour and for
  // the alpha, each source and operand as the first argument, each scale
  for (int e = 0; e <= GL_ENV_ADD; e++) for (int u = 0; u < GL_FFP_UNITS; u++) {
    GlFragmentKey k = {0}; k.unit_on[u] = GL_UNIT_CUBE; k.env[u] = (unsigned char)e; k.base[u] = GL_BASE_RGBA;
    emit(argv[1], &k);
  }
  for (int f = 0; f <= GL_COMBINE_DOT3_RGBA; f++) for (int fa = 0; fa <= GL_COMBINE_SUBTRACT; fa++) {
    GlFragmentKey k = {0}; k.unit_on[0] = GL_UNIT_2D; k.env[0] = GL_ENV_COMBINE; k.base[0] = GL_BASE_RGBA;
    k.combine[0] = (GlCombine){(unsigned char)f, (unsigned char)(f == GL_COMBINE_DOT3_RGBA ? 0 : fa), {GL_SOURCE_TEXTURE, GL_SOURCE_PREVIOUS, GL_SOURCE_CONSTANT}, {GL_OPERAND_COLOR, GL_OPERAND_COLOR, GL_OPERAND_ALPHA},
                               {GL_SOURCE_TEXTURE, GL_SOURCE_PREVIOUS, GL_SOURCE_CONSTANT}, {GL_OPERAND_ALPHA, GL_OPERAND_ALPHA, GL_OPERAND_ALPHA}, 0, 0};
    emit(argv[1], &k);
  }
  for (int src = 0; src <= GL_SOURCE_PREVIOUS; src++) for (int op = 0; op <= GL_OPERAND_ONE_MINUS_ALPHA; op++) for (int scale = 0; scale <= 2; scale++) {
    GlFragmentKey k = {0}; k.unit_on[1] = GL_UNIT_2D; k.env[1] = GL_ENV_COMBINE; k.base[1] = GL_BASE_RGB;
    k.combine[1] = (GlCombine){GL_COMBINE_MODULATE, GL_COMBINE_ADD, {(unsigned char)src, GL_SOURCE_PRIMARY, 0}, {(unsigned char)op, GL_OPERAND_ONE_MINUS_COLOR, 0},
                               {(unsigned char)src, GL_SOURCE_CONSTANT, 0}, {(unsigned char)(op | GL_OPERAND_ALPHA), GL_OPERAND_ONE_MINUS_ALPHA, 0}, (unsigned char)scale, (unsigned char)(2 - scale)};
    emit(argv[1], &k);
  }
  for (int t = 0; t <= 8; t++) for (int fog = 0; fog <= 3; fog++) for (int clip = 0; clip <= 1; clip++) {
    GlFragmentKey k = {{1, 1}, {GL_ENV_MODULATE, GL_ENV_MODULATE}, {GL_BASE_RGBA, GL_BASE_RGB}, (unsigned char)t, (unsigned char)fog, (unsigned char)clip, {0}, {{0}}};
    emit(argv[1], &k);
  }
  if (argc > 2) {
    FILE *in = fopen(argv[2], "r"); char line[128];
    while (in && fgets(line, sizeof line, in)) {
      GlFragmentKey k; unsigned char *p = (unsigned char *)&k; unsigned v;
      if (strlen(line) < 2 * sizeof k) continue;
      for (size_t i = 0; i < sizeof k; i++) { sscanf(line + 2 * i, "%2x", &v); p[i] = (unsigned char)v; }
      emit(argv[1], &k);
    }
    if (in) fclose(in);
  }
  fprintf(stderr, "%d shaders written, %d failures\n", written, failed);
  return failed != 0;
}
