// SPDX-License-Identifier: GPL-2.0-or-later
// gl-arb <out folder> [program file ...]: writes the WGSL of ARB vertex and fragment programs
// (rt/windows-x86/gl_arb.c): the programs below, which between them have every instruction and declaration that is
// translated, each fragment program once for every alpha test, without and with a clip plane; then every program of
// the files given (an app's own: a file may hold several, each from its "!!ARB" line to its END). One file a stage; a
// line each on stdout: "<file> <what it is>". Then the texts that are no program: each must be refused, at the place
// named here.
// tests/gfx/gl-arb.sh validates the files with naga.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gl_arb.h"

static const char *const programs[] = {
  // a vertex program: every instruction of the stage, arrays read by an address, matrices and their forms
  "!!ARBvp1.0\n"
  "# every instruction\n"
  "ATTRIB pos = vertex.position;\n"
  "ATTRIB nrm = vertex.normal;\n"
  "PARAM half = 0.5;\n"
  "PARAM c = { 1, 2.5, -3, 4e-1 };\n"
  "PARAM mvp[4] = { state.matrix.mvp };\n"
  "PARAM bones[] = { program.env[0..5], { 1, 0, 0, 0 }, program.local[2] };\n"
  "PARAM mvit = state.matrix.modelview.invtrans.row[2];\n"
  "PARAM tex1row = state.matrix.texture[1].transpose.row[0];\n"
  "PARAM proj = state.matrix.projection.inverse.row[3];\n"
  "TEMP r0, r1, r2;\n"
  "ALIAS again = r1;\n"
  "ADDRESS a0;\n"
  "OUTPUT oc = result.color;\n"
  "DP4 result.position.x, mvp[0], pos;\n"
  "DP4 result.position.y, mvp[1], pos;\n"
  "DP4 result.position.z, mvp[2], pos;\n"
  "DP4 result.position.w, mvp[3], pos;\n"
  "ARL a0.x, vertex.attrib[1].x;\n"
  "MOV r0, bones[a0.x + 1];\n"
  "ADD r0, r0, bones[a0.x - 1];\n"
  "MOV r1, bones[6];\n"
  "ABS r1, -r1;\n"
  "SUB r1.xyz, r1, c.wzyx;\n"
  "MUL again, r1, half.x;\n"
  "MAD r2, r0, r1, nrm;\n"
  "DP3 r2.w, nrm, mvit;\n"
  "DPH r2.x, pos, tex1row;\n"
  "DST r0, r1, r2;\n"
  "EXP r0, r2.x;\n"
  "EX2 r0.y, r2.y;\n"
  "FLR r1, r0;\n"
  "FRC r1, r0;\n"
  "LG2 r1.z, r0.w;\n"
  "LOG r1, r0.z;\n"
  "LIT r2, r1;\n"
  "MAX r0, r1, r2;\n"
  "MIN r0, r0, 1;\n"
  "POW r0.x, r1.y, r2.z;\n"
  "RCP r0.y, proj.w;\n"
  "RSQ r0.z, r1.x;\n"
  "SGE r1, r0, r2;\n"
  "SLT r2, r0, r1;\n"
  "XPD r0.xyz, r1, r2;\n"
  "SWZ r1.xw, r0, -y, 0, 1, -1;\n"
  "MOV oc, vertex.color;\n"
  "MOV result.color.secondary, vertex.color.secondary;\n"
  "MOV result.texcoord, vertex.texcoord;\n"
  "MOV result.texcoord[7], vertex.texcoord[7];\n"
  "MOV result.fogcoord, vertex.fogcoord;\n"
  "MOV result.pointsize, r0;\n"
  "END\n",
  // a vertex program whose position is the fixed-function one
  "!!ARBvp1.0 OPTION ARB_position_invariant ;\n"
  "MAD result.texcoord[1], vertex.attrib[8], program.env[3], { 0, 0.5 };\n"
  "END\n",
  // names WGSL does not have, and registers by their aliases; what two constants give alone (1 / 0, past an f32)
  "!!ARBvp1.0\n"
  "TEMP $a, _a, var, a_name_of_forty_seven_characters_as_the_longest;\n"
  "ADDRESS i$, another_name_of_forty_seven_characters_like_it_;\n"
  "PARAM a_table_whose_name_has_forty_seven_characters__[2] = { program.env[127], program.local[95] };\n"
  "PARAM big = { 1e39, -1e39, 1e-50, 0 };\n"
  "ALIAS table = a_table_whose_name_has_forty_seven_characters__;\n"
  "ALIAS i = i$;\n"
  "ALIAS j = i;\n"
  "ARL j.x, vertex.attrib[1].x;\n"
  "ARL another_name_of_forty_seven_characters_like_it_.x, vertex.attrib[1].y;\n"
  "MOV $a, table[i.x + 1];\n"
  "MOV _a, a_table_whose_name_has_forty_seven_characters__[another_name_of_forty_seven_characters_like_it_.x - 64];\n"
  "RCP var, big.w;\n"
  "MUL a_name_of_forty_seven_characters_as_the_longest, big, big;\n"
  "ADD result.position, $a, _a;\n"
  "ADD result.color.back, var, a_name_of_forty_seven_characters_as_the_longest;\n"
  "END\n",
  // the most parameters a vertex program has
  "!!ARBvp1.0\n"
  "PARAM all[96] = { program.env[0..95] };\n"
  "MOV result.position, all[95];\n"
  "END\n",
  // a fragment program: every instruction of the stage, the textures' targets, the depth
  "!!ARBfp1.0\n"
  "OPTION ARB_precision_hint_fastest;\n"
  "TEMP a, b, d;\n"
  "PARAM scale = { 2, 2, 2, 2 };\n"
  "PARAM gray = { 0.3, 0.6, 0.1 };\n"
  "ATTRIB st = fragment.texcoord[0];\n"
  "OUTPUT out = result.color;\n"
  "TEX a, st, texture[0], 2D;\n"
  "TXP b, fragment.texcoord[1], texture[1], 2D;\n"
  "TXB d, fragment.texcoord[2], texture[2], CUBE;\n"
  "TEX d, fragment.position, texture[3], RECT;\n"
  "MAD_SAT a, a, scale, -b;\n"
  "DP3 b.x, a, gray;\n"
  "CMP a, b.x, a, d;\n"
  "LRP a.rgb, b, a, fragment.color;\n"
  "COS b.x, a.x;\n"
  "SIN b.y, a.x;\n"
  "SCS b.xy, a.x;\n"
  "ADD_SAT a.a, a.a, fragment.color.secondary.a;\n"
  "SUB d, a, program.local[0];\n"
  "KIL d.w;\n"
  "KIL -a;\n"
  "MUL a, a, state.matrix.texture[0].row[1];\n"
  "MOV result.depth.z, fragment.position.z;\n"
  "MUL out, a, program.env[1];\n"
  "SWZ_SAT d, a, r, -g, 1, 0;\n"
  "MOV out.a, fragment.fogcoord.x;\n"
  "END\n",
  // a fragment program that writes only the colour's first three components, from a cube map
  "!!ARBfp1.0\n"
  "TEMP n;\n"
  "TEX n, fragment.texcoord[0], texture[0], CUBE;\n"
  "MAD n, n, 2, -1;\n"
  "DP3_SAT result.color.xyz, n, fragment.texcoord[1];\n"
  "END\n",
  // the fog options
  "!!ARBfp1.0 OPTION ARB_precision_hint_nicest; OPTION ARB_fog_linear;\nMOV result.color, fragment.color;\nEND\n",
  "!!ARBfp1.0 OPTION ARB_fog_exp;\nMOV result.color, fragment.color;\nEND\n",
  "!!ARBfp1.0 OPTION ARB_fog_exp2;\nMOV result.color, fragment.color;\nEND\n",
};
// texts that are no program, and what the refusal's place begins with
static const struct { const char *text, *at; } refused[] = {
  {"!!ARBvp1.0\nMOV result.position, vertex.position;\n", ""},                      // no END
  {"!!ARBvp2.0\nEND\n", "!!ARBvp2.0"},
  {"!!ARBvp1.0\nFOO result.position, vertex.position;\nEND\n", "FOO"},
  {"!!ARBvp1.0\nMOV result.position, missing;\nEND\n", "missing"},
  {"!!ARBvp1.0\nTEX result.color, vertex.position, texture[0], 2D;\nEND\n", "TEX"},   // a fragment instruction
  {"!!ARBfp1.0\nTEX result.color, fragment.texcoord[0], texture[0], 3D;\nEND\n", "3D"},
  {"!!ARBfp1.0\nTEX result.color, fragment.texcoord[0], texture[9], 2D;\nEND\n", "texture"},
  {"!!ARBfp1.0\nTEMP a;\nTEX a, a, texture[0], 2D;\nTEX a, a, texture[0], CUBE;\nEND\n", "texture[0], CUBE"},
  {"!!ARBfp1.0\nMOV result.color, state.light[0].position;\nEND\n", "light"},
  {"!!ARBfp1.0\nMOV result.color.xw, fragment.color.xy;\nEND\n", "xy"},
  {"!!ARBfp1.0\nTEMP a;\nTEMP a;\nEND\n", "a;\nEND"},
  {"!!ARBfp1.0\nMOV result.color fragment.color;\nEND\n", "fragment"},
  {"!!ARBfp1.0\nOPTION ARB_no_such_option;\nMOV result.color, fragment.color;\nEND\n", "ARB_no"},
  {"!!ARBvp1.0\nOPTION ARB_fog_exp;\nMOV result.position, vertex.position;\nEND\n", "ARB_fog_exp"},   // a fragment program's
  {"!!ARBfp1.0\nOPTION ARB_fog_exp;\nOPTION ARB_fog_exp2;\nMOV result.color, fragment.color;\nEND\n", "ARB_fog_exp2"},
  {"!!ARBvp1.0\nMOV result.position, program.env[128];\nEND\n", "128"},
  {"!!ARBvp1.0\nPARAM p[2] = { program.local[95..96] };\nEND\n", "95"},
  {"!!ARBvp1.0\nPARAM all[97] = { program.env[0..96] };\nEND\n", " }"},
  {"!!ARBfp1.0\nTEMP a;\nSWZ a, fragment.color, x, 2, 0, 1;\nEND\n", "2,"},
  // (what was not read is not printed either: the test is built to stop at an array read past its end)
  {"!!ARBfp1.0\nKIL ;\nEND\n", ";"},
  {"!!ARBvp1.0\nADDRESS a;\nARL a.x, ;\nEND\n", ";\nEND"},
  {"!!ARBfp1.0\nTEMP a;\nMOV a, a.xyzwx;\nEND\n", "xyzwx"},
};

static char out[1 << 18]; static int written, failed;
static void emit(const char *dir, const char *name, const char *text, size_t len, int alpha, int clip) {
  GlArbProgram p; char path[600], tested[16] = "";
  size_t n = gl_arb_wgsl(text, len, alpha, clip, &p, out, sizeof out);
  if (!n) { printf("%s FAILED at %d: %s\n", name, p.error_at, p.error); failed++; return; }
  if (alpha) snprintf(tested, sizeof tested, "-alpha%d", alpha);
  snprintf(path, sizeof path, "%s/%s%s%s.wgsl", dir, name, clip ? "-clip" : "", tested);
  FILE *f = fopen(path, "w"); if (!f) { perror(path); exit(2); }
  fwrite(out, 1, n, f); fclose(f); written++;
  printf("%s a %s program: %u parameters, attributes 0x%x, textures 0x%x, cube maps 0x%x\n", strrchr(path, '/') + 1, p.stage == GL_ARB_FRAGMENT ? "fragment" : "vertex",
         p.slot_count, p.attribs, p.units_2d, p.units_cube);
}
int main(int argc, char **argv) {
  if (argc < 2) { fprintf(stderr, "usage: gl-arb <out folder> [program file ...]\n"); return 2; }
  char name[300];
  for (size_t i = 0; i < sizeof programs / sizeof *programs; i++) {
    int fragment = !strncmp(programs[i], "!!ARBfp", 7);
    for (int k = 0; k < (fragment ? 18 : 1); k++) { snprintf(name, sizeof name, "own-%zu", i); emit(argv[1], name, programs[i], strlen(programs[i]), k % 9, k / 9); }
  }
  for (int a = 2; a < argc; a++) {
    FILE *f = fopen(argv[a], "rb"); if (!f) { perror(argv[a]); return 2; }
    static char text[1 << 20]; size_t n = fread(text, 1, sizeof text - 1, f); text[n] = 0; fclose(f);
    const char *base = strrchr(argv[a], '/'); base = base ? base + 1 : argv[a]; int k = 0;
    for (char *at = text;;) {
      char *v = strstr(at, "!!ARBvp"), *fp = strstr(at, "!!ARBfp"), *s = v && (!fp || v < fp) ? v : fp; if (!s) break;
      char *e = strstr(s, "END"); if (!e) { printf("%s FAILED: a program without END\n", base); failed++; break; }
      snprintf(name, sizeof name, "%s-%d", base, k++); emit(argv[1], name, s, (size_t)(e + 3 - s), 0, 0); at = e + 3;
    }
  }
  int refusals = 0;
  for (size_t i = 0; i < sizeof refused / sizeof *refused; i++) {
    GlArbProgram p; const char *t = refused[i].text; size_t n = gl_arb_wgsl(t, strlen(t), 0, 0, &p, out, sizeof out);
    if (n || p.error_at < 0 || (size_t)p.error_at > strlen(t) || strncmp(t + p.error_at, refused[i].at, strlen(refused[i].at)) || !p.error[0]) {
      printf("refused-%zu FAILED: %s, at %d (%s), not at \"%s\"\n", i, n ? "translated" : "refused", p.error_at, p.error, refused[i].at); failed++;
    } else { printf("refused-%zu at %d: %s\n", i, p.error_at, p.error); refusals++; }
  }
  fprintf(stderr, "%d stages written, %d texts refused where they should be, %d failures\n", written, refusals, failed);
  return failed != 0;
}
