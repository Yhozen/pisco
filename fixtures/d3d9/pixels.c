// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d9/pixels.c: a Direct3D 9 program of our own that draws a table of squares, each with one piece of state,
// and reads a pixel of each back: what the runtime makes of the state (the shaders it writes, their uniform block, the
// pipeline) shows as a colour. tests/gfx/d3d9-pixels.sh holds them to fixtures/d3d9/expected-pixels.txt.
// No value there was taken from a run: each row's comment works it out from the formulas of Microsoft's Direct3D 9
// documentation (learn.microsoft.com: "Fog Formulas", "Pixel Fog", "D3DTEXTUREOP", "Mathematics of Lighting", ...), and
// where that says nothing, from what Wine's tests measured on Windows (dlls/d3d9/tests/visual.c), which the row says.
// Colours are in fifths where they can be: 0.2 is 33, 0.4 66, 0.6 99, 0.8 cc, so that sums and products are exact or far
// from the middle between two bytes. Printed as rrggbbaa, the ones a row is made of being
//   D  0.2 0.4 0.6 0.8  the vertices' diffuse colour     S  0.4 0.2 0.6 0.2  their specular colour
//   T  0.6 0.2 0.8 0.4  the plain texture                F  0.4 0.8 0.2 0.6  the texture factor
//   K  0.6 0.2 0.4 0.4  what the target was cleared to: a square that is not drawn is 99336666
// A square is its own viewport of 8x8 pixels, and the pixel read is (3, 2) of it. It is a strip of four corners, by
// default at (-2 or 2, -1 or 1, 2) before the eye: 3 from it, 2 deep. flat_projection() and deep_projection() below both
// put them on the viewport's corners, so that pixel is 3/8 of the way from left to right and 2/8 from top to bottom.
// No C runtime of its own (build.sh), every C function from msvcrt.dll; the shaders are written as tokens.
// Not here, because the runtime says itself that it does not draw it: the texture operations BLENDTEXTUREALPHAPM to
// DOTPRODUCT3 but BLENDCURRENTALPHA, the arguments D3DTA_TEMP and _CONSTANT, stages past the fourth, sphere maps, user
// clip planes, a pixel shader after the fixed vertex stage, points from a vertex shader or indexed, D3DBLEND_BLENDFACTOR.
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d9.h>
__declspec(dllimport) int sprintf(char *, const char *, ...);

enum { SIDE = 8, ACROSS = 16, DOWN = 20, MOST = ACROSS * DOWN };
static char line[512];
static void out(const char *s) { DWORD n = 0, w; while (s[n]) n++; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, n, &w, 0); }
static struct { const char *group, *name; } rows[MOST]; static int count; static const char *group;
static void check(HRESULT hr, const char *what) {
  if (FAILED(hr)) { sprintf(line, "d3d9pixels: %s failed: 0x%08lx (row %d, %s %s)\n", what, (unsigned long)hr, count, group ? group : "", count ? rows[count - 1].name : ""); out(line); ExitProcess(1); }
}
#define DO(call) check(IDirect3DDevice9_##call, #call)
static IDirect3DDevice9 *dev; static IDirect3DStateBlock9 *plain;   // the state every row starts from

#define D 0xCC336699u   // (a D3DCOLOR: alpha, red, green, blue)
#define S 0x33663399u
#define T 0x669933CCu
#define F 0x9966CC33u
#define K 0x66993366u
#define WHITE 0xFFFFFFFFu
#define GREEN 0x0000FF00u

// ---- the state ----
static DWORD bits(float f) { union { float f; DWORD d; } u; u.f = f; return u.d; }
static void rs(D3DRENDERSTATETYPE state, DWORD value) { DO(SetRenderState(dev, state, value)); }
static void rsf(D3DRENDERSTATETYPE state, float value) { rs(state, bits(value)); }
static void tss(DWORD n, D3DTEXTURESTAGESTATETYPE state, DWORD value) { DO(SetTextureStageState(dev, n, state, value)); }
static void color_stage(DWORD n, DWORD op, DWORD arg1, DWORD arg2) { tss(n, D3DTSS_COLOROP, op); tss(n, D3DTSS_COLORARG1, arg1); tss(n, D3DTSS_COLORARG2, arg2); }
static void alpha_stage(DWORD n, DWORD op, DWORD arg1, DWORD arg2) { tss(n, D3DTSS_ALPHAOP, op); tss(n, D3DTSS_ALPHAARG1, arg1); tss(n, D3DTSS_ALPHAARG2, arg2); }
static void stage(DWORD n, DWORD op, DWORD arg1, DWORD arg2) { color_stage(n, op, arg1, arg2); alpha_stage(n, op, arg1, arg2); }
static void texture(DWORD n, void *t) { DO(SetTexture(dev, n, (IDirect3DBaseTexture9 *)t)); }
static void transform(D3DTRANSFORMSTATETYPE which, const float *m) { DO(SetTransform(dev, which, (const D3DMATRIX *)m)); }
#define MATRIX(...) ((const float[16]){__VA_ARGS__})   // row by row
#define MOVED(x, y, z) MATRIX(1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 1, 0,  x, y, z, 1)
// The projection, for the fixed function and, its columns in c0 to c3, for m4x4 in a vertex shader
static void project(const float *m) {
  float columns[16]; for (int i = 0; i < 16; i++) columns[i] = m[4 * (i % 4) + i / 4];
  transform(D3DTS_PROJECTION, m); DO(SetVertexShaderConstantF(dev, 0, columns, 4));
}
static void flat_projection(void) { project(MATRIX(0.5f, 0, 0, 0,  0, 1, 0, 0,  0, 0, 0.3f, 0,  0, 0, 0, 1)); }       // affine: w is 1, 2 deep is z 0.6
static void deep_projection(void) { project(MATRIX(1, 0, 0, 0,  0, 2, 0, 0,  0, 0, 1.25f, 1,  0, 0, -1.25f, 0)); }    // w is the depth, 2 deep is z 0.625

// ---- a row: its square, and the state and the four corners as they are by default ----
typedef struct { float x, y, z, w, n[3], size; DWORD diffuse, specular; float t[2][4]; } Corner;   // w: 1 / w (D3DFVF_XYZRHW) or a weight (D3DFVF_XYZB1)
static Corner corner[4]; static int left, top;   // top left, top right, bottom left, bottom right
static void row(const char *name) {
  if (count == MOST) { out("d3d9pixels: too many rows\n"); ExitProcess(1); }
  rows[count].group = group; rows[count].name = name; left = SIDE * (count % ACROSS); top = SIDE * (count / ACROSS); count++;
  check(IDirect3DStateBlock9_Apply(plain), "Apply");
  D3DVIEWPORT9 vp = {left, top, SIDE, SIDE, 0, 1}; DO(SetViewport(dev, &vp));
  for (int i = 0; i < 4; i++) { Corner c = {i & 1 ? 2 : -2, i & 2 ? -1 : 1, 2, 1, {0, 0, -1}, 1, D, S, {{0}}}; corner[i] = c; }
}
#define EACH(...) do { for (int i = 0; i < 4; i++) { Corner *c = &corner[i]; __VA_ARGS__; } } while (0)
static void colors(DWORD a, DWORD b, DWORD c, DWORD d) { corner[0].diffuse = a; corner[1].diffuse = b; corner[2].diffuse = c; corner[3].diffuse = d; }
// Red from left to right, green from top to bottom: at the pixel 3/8 and 2/8, 95.6 and 63.75: 604033ff
static void slope(void) { colors(0xFF000033, 0xFFFF0033, 0xFF00FF33, 0xFFFFFF33); }
static void coordinates(int set, float u, float v, float w, float q) { EACH(c->t[set][0] = u; c->t[set][1] = v; c->t[set][2] = w; c->t[set][3] = q); }
static void normals(float x, float y, float z) { EACH(c->n[0] = x; c->n[1] = y; c->n[2] = z); }
static void depth(float z) { EACH(c->z = z); }
static void order(int a, int b, int c, int d) { Corner was[4]; for (int i = 0; i < 4; i++) was[i] = corner[i]; corner[0] = was[a]; corner[1] = was[b]; corner[2] = was[c]; corner[3] = was[d]; }

// ---- drawing: the corners as vertices of a format ----
enum { COLORED = D3DFVF_XYZ | D3DFVF_DIFFUSE, BOTH = COLORED | D3DFVF_SPECULAR, LIT = D3DFVF_XYZ | D3DFVF_NORMAL, SCREEN = D3DFVF_XYZRHW | D3DFVF_DIFFUSE,
       MAPPED = COLORED | D3DFVF_TEX1, WHOLE = BOTH | D3DFVF_TEX2 | D3DFVF_TEXCOORDSIZE4(0) | D3DFVF_TEXCOORDSIZE4(1) };
static UINT stride;   // of what pack() wrote
static UINT pack(void *to, DWORD fvf, const Corner *c, int n) {
  float *p = to; DWORD kind = fvf & D3DFVF_POSITION_MASK;
  for (int i = 0; i < n; i++, c++) {
    float *from = p;
    if (kind == D3DFVF_XYZRHW) { *p++ = left - 0.5f + 2 * (c->x + 2); *p++ = top - 0.5f + 4 * (1 - c->y); *p++ = c->z; *p++ = c->w; }   // (the pixel's centre is a whole number)
    else { *p++ = c->x; *p++ = c->y; *p++ = c->z; if (kind == D3DFVF_XYZB1) *p++ = c->w; }
    if (fvf & D3DFVF_NORMAL) for (int k = 0; k < 3; k++) *p++ = c->n[k];
    if (fvf & D3DFVF_PSIZE) *p++ = c->size;
    if (fvf & D3DFVF_DIFFUSE) *(DWORD *)p++ = c->diffuse;
    if (fvf & D3DFVF_SPECULAR) *(DWORD *)p++ = c->specular;
    for (DWORD s = 0; s < (fvf & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT; s++) {
      static const int sizes[4] = {2, 3, 4, 1}; for (int k = 0; k < sizes[fvf >> (16 + 2 * s) & 3]; k++) *p++ = c->t[s][k];
    }
    stride = (UINT)((BYTE *)p - (BYTE *)from);
  }
  return stride * n;
}
static float packed[4096];
static void draw(DWORD fvf) { pack(packed, fvf, corner, 4); DO(SetFVF(dev, fvf)); DO(DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, packed, stride)); }
static void draw_in(DWORD color) { EACH(c->diffuse = color); draw(COLORED); }

// ---- shaders: an assembler of their tokens. A vertex shader ends with m4x4 oPos, v0, c0 ----
#define REG(type, n) (0x80000000u | (DWORD)(type) << 28 | ((DWORD)(type) << 8 & 0x1800) | (DWORD)(n))
#define TO(type, n) (REG(type, n) | 0xF0000)
#define ONLY(to, mask) (((to) & ~0xF0000u) | (DWORD)(mask) << 16)   // 1 x, 2 y, 4 z, 8 w
#define FROM(type, n) (REG(type, n) | 0xE40000)
#define ALL(from, k) (((from) & ~0xFF0000u) | (DWORD)(k) * 0x550000)   // component k in all four
#define AT(from) ((from) | 0x2000)   // c[a0.x + n]; from shader model 2 on the register that is added follows it
#define r_(n) TO(D3DSPR_TEMP, n)
#define t_(n) TO(D3DSPR_TEXTURE, n)
#define a0_x ONLY(TO(D3DSPR_ADDR, 0), 1)
#define oPos TO(D3DSPR_RASTOUT, 0)
#define oFog ONLY(TO(D3DSPR_RASTOUT, 1), 1)
#define oD(n) TO(D3DSPR_ATTROUT, n)
#define oT(n) TO(D3DSPR_TEXCRDOUT, n)
#define oC0 TO(D3DSPR_COLOROUT, 0)
#define oDepth ONLY(TO(D3DSPR_DEPTHOUT, 0), 1)
#define r(n) FROM(D3DSPR_TEMP, n)
#define v(n) FROM(D3DSPR_INPUT, n)
#define c_(n) FROM(D3DSPR_CONST, n)
#define t(n) FROM(D3DSPR_TEXTURE, n)
#define s(n) FROM(D3DSPR_SAMPLER, n)
#define i_(n) FROM(D3DSPR_CONSTINT, n)
#define b_(n) FROM(D3DSPR_CONSTBOOL, n)
#define o_(n) TO(D3DSPR_OUTPUT, n)   // vs_3_0's outputs, which it declares
#define vPos FROM(D3DSPR_MISCTYPE, 0)
#define vFace ALL(FROM(D3DSPR_MISCTYPE, 1), 0)
#define aL FROM(D3DSPR_LOOP, 0)
#define a0 ALL(FROM(D3DSPR_ADDR, 0), 0)
#define SATURATED (1u << 20)
static DWORD code[256]; static int length;
static void token(DWORD t) { code[length++] = t; }
static void put(DWORD op, int n, const DWORD *t) { token(op | ((code[0] >> 8 & 255) >= 2 ? (DWORD)n << 24 : 0)); while (n--) token(*t++); }
#define OP(op, ...) put(op, sizeof((DWORD[]){__VA_ARGS__}) / 4, (const DWORD[]){__VA_ARGS__})
#define OP0(op) put(op, 0, 0)
static void def(int n, float x, float y, float z, float w) { OP(D3DSIO_DEF, TO(D3DSPR_CONST, n), bits(x), bits(y), bits(z), bits(w)); }
static void input(DWORD usage, DWORD index, int n) { OP(D3DSIO_DCL, 0x80000000u | usage | index << 16, TO(D3DSPR_INPUT, n)); }
static void vs(int major, int minor) { length = 0; token(D3DVS_VERSION(major, minor)); input(D3DDECLUSAGE_POSITION, 0, 0); }
static void dcl(DWORD usage, DWORD index, DWORD to) { OP(D3DSIO_DCL, 0x80000000u | usage | index << 16, to); }
static void ps(int major, int minor) { length = 0; token(D3DPS_VERSION(major, minor)); }
static void end(void) {   // makes the shader and sets it
  if (code[0] >> 16 == 0xFFFE) {
    IDirect3DVertexShader9 *made; OP(D3DSIO_M4x4, (code[0] >> 8 & 255) >= 3 ? o_(0) : oPos, v(0), c_(0)); token(D3DSIO_END);
    DO(CreateVertexShader(dev, code, &made)); DO(SetVertexShader(dev, made)); IDirect3DVertexShader9_Release(made);
  } else {
    IDirect3DPixelShader9 *made; token(D3DSIO_END);
    DO(CreatePixelShader(dev, code, &made)); DO(SetPixelShader(dev, made)); IDirect3DPixelShader9_Release(made);
  }
}
// The constants the shaders' rows read, c10 on for a vertex shader and c0 on for a pixel shader; arb.c's a, b and n
enum { A = 0, B, N, C_F, ONE, TWO, NEAR04, SMALL, L0, L1, L2, HALF, BYTE1, ANGLES, MIXED, CONSTANTS };
static const float constants[CONSTANTS][4] = {
  {0.2f, 0.4f, 0.6f, 0.8f}, {0.6f, 0.2f, 0.4f, 1}, {-0.4f, 0.4f, -0.2f, 0.6f}, {0.4f, 0.8f, 0.2f, 0.6f}, {1, 1, 1, 1}, {2, 2, 2, 2}, {0.4f, 0.4f, 0.4f, 0.4f}, {0.2f, 0.1f, 0.15f, 0.05f},
  {0.2f, 0, 0, 0.2f}, {0, 0.4f, 0, 0.2f}, {0.2f, 0, 0.6f, 0.2f}, {0.2f, 0.5f, 0.6f, 0}, {1 / 255.0f, 1 / 255.0f, 1 / 255.0f, 1 / 255.0f},
  {0.9272952f, 1.5157166f, 0.64f, 0.5f},   // the angle of the 3 4 5 triangle, 2 to the 0.6, and a square root
  {1.25f, -6.25f, 1.7f, -0.3f}};
#define VC(k) c_(10 + (k))

// ---- textures ----
static IDirect3DTexture9 *plain_texture, *opaque, *grid, *levels; static IDirect3DVolumeTexture9 *volume; static IDirect3DCubeTexture9 *cube;
// The grid: 4x4 texels, (i, j) being 20 + 40 i, 20 + 40 j, 200, opaque: 14, 3c, 64 or 8c, twice, c8, ff. Point filtered,
// a coordinate of 0.125, 0.375, 0.625 or 0.875 is the middle of texel 0, 1, 2 or 3
static IDirect3DTexture9 *texels(UINT side, D3DFORMAT format, DWORD first, DWORD across, DWORD down) {
  IDirect3DTexture9 *t; D3DLOCKED_RECT lr; DO(CreateTexture(dev, side, side, 1, 0, format, D3DPOOL_MANAGED, &t, 0));
  check(IDirect3DTexture9_LockRect(t, 0, &lr, 0, 0), "LockRect");
  for (UINT y = 0; y < side; y++) for (UINT x = 0; x < side; x++) *(DWORD *)((BYTE *)lr.pBits + y * lr.Pitch + 4 * x) = first + x * across + y * down;
  IDirect3DTexture9_UnlockRect(t, 0); return t;
}
static void textures(void) {
  plain_texture = texels(1, D3DFMT_A8R8G8B8, T, 0, 0); opaque = texels(1, D3DFMT_X8R8G8B8, T, 0, 0); grid = texels(4, D3DFMT_A8R8G8B8, 0xFF1414C8, 0x280000, 0x2800);
  DO(CreateTexture(dev, 4, 4, 3, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &levels, 0));
  for (UINT l = 0; l < 3; l++) {
    D3DLOCKED_RECT lr; check(IDirect3DTexture9_LockRect(levels, l, &lr, 0, 0), "LockRect"); UINT side = 4u >> l;
    for (UINT y = 0; y < side; y++) for (UINT x = 0; x < side; x++) *(DWORD *)((BYTE *)lr.pBits + y * lr.Pitch + 4 * x) = l == 0 ? 0xCC336699 : l == 1 ? 0x9966CC33 : 0xFF993366;
    IDirect3DTexture9_UnlockRect(levels, l);
  }
  D3DLOCKED_BOX box; DO(CreateVolumeTexture(dev, 1, 1, 4, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &volume, 0));
  check(IDirect3DVolumeTexture9_LockBox(volume, 0, &box, 0, 0), "LockBox");   // slice k: 20 + 40 k, 100, 200
  for (int k = 0; k < 4; k++) *(DWORD *)((BYTE *)box.pBits + k * box.SlicePitch) = 0xFF1464C8 + k * 0x280000;
  IDirect3DVolumeTexture9_UnlockBox(volume, 0);
  DO(CreateCubeTexture(dev, 1, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &cube, 0));   // face k: 40 k, 100, 0
  for (int k = 0; k < 6; k++) { D3DLOCKED_RECT lr; check(IDirect3DCubeTexture9_LockRect(cube, k, 0, &lr, 0, 0), "LockRect"); *(DWORD *)lr.pBits = 0xFF006400 + k * 0x280000; IDirect3DCubeTexture9_UnlockRect(cube, k, 0); }
}

// ---- fog: f D + (1 - f) green, the alpha as it is ("Fog Formulas") ----
// f 0.6 is 0.12 0.64 0.36: 1fa35c. 0.4 is 0.08 0.76 0.24: 14c23d
static void fogged(DWORD vertex_mode, DWORD table_mode, float start, float end, float density) {
  rs(D3DRS_FOGENABLE, TRUE); rs(D3DRS_FOGCOLOR, GREEN); rs(D3DRS_FOGVERTEXMODE, vertex_mode); rs(D3DRS_FOGTABLEMODE, table_mode);
  rsf(D3DRS_FOGSTART, start); rsf(D3DRS_FOGEND, end); rsf(D3DRS_FOGDENSITY, density);
}
static void fog_shader(int write, float value) {   // a vertex shader that gives the vertex's colour and, asked to, `value` in oFog
  const float c[4] = {value}; DO(SetVertexShaderConstantF(dev, 40, c, 1));
  vs(1, 1); input(D3DDECLUSAGE_COLOR, 0, 1); OP(D3DSIO_MOV, oD(0), v(1)); if (write) OP(D3DSIO_MOV, oFog, ALL(c_(40), 0)); end();
}
static void color_shader(void) { ps(2, 0); OP(D3DSIO_DCL, 0x80000000u, TO(D3DSPR_INPUT, 0)); OP(D3DSIO_MOV, oC0, v(0)); end(); }
#define LN25 0.4581454f   // ln(2.5) / 2: at 2, e to the minus that is 0.4
#define LN06 0.8513760f   // -ln(0.6) / 0.6: at 0.6, e to the minus that is 0.6
static void fog(void) {
  group = "fog";
  // vertex fog, 2 deep (deep_projection: w 2, and z 0.625, which is no row's depth)
  row("linear"); deep_projection(); fogged(D3DFOG_LINEAR, 0, 0, 5, 0); draw(COLORED);           // (5 - 2) / 5: 0.6
  row("exp"); deep_projection(); fogged(D3DFOG_EXP, 0, 0, 0, LN25); draw(COLORED);              // 0.4
  row("exp2"); deep_projection(); fogged(D3DFOG_EXP2, 0, 0, 0, LN25); draw(COLORED);            // e^-0.9162907^2 = 0.43189: 0.0864 0.7409 0.2591: 22.03 188.92 66.08
  row("range"); deep_projection(); fogged(D3DFOG_LINEAR, 0, 0, 5, 0); rs(D3DRS_RANGEFOGENABLE, TRUE); draw(COLORED);     // 3 from the eye: 0.4
  row("range exp"); deep_projection(); fogged(D3DFOG_EXP, 0, 0, 0, LN25); rs(D3DRS_RANGEFOGENABLE, TRUE); draw(COLORED);   // 2.5^-1.5 = 0.25298: 0.0506 0.8482 0.1518: 12.9 216.3 38.7
  // table fog, by w: the fourth column of the projection is not 0 0 0 1 ("Pixel Fog")
  row("table linear w"); deep_projection(); fogged(0, D3DFOG_LINEAR, 0, 5, 0); draw(COLORED);   // 0.6
  row("table exp w"); deep_projection(); fogged(0, D3DFOG_EXP, 0, 0, LN25); draw(COLORED);      // 0.4
  row("table exp2 w"); deep_projection(); fogged(0, D3DFOG_EXP2, 0, 0, LN25); draw(COLORED);    // as exp2: 0.43189
  // by z, which is 0.6 (w is 1, and the depth before the eye 2)
  row("table linear z"); fogged(0, D3DFOG_LINEAR, 0, 1, 0); draw(COLORED);                      // 0.4
  row("table exp z"); fogged(0, D3DFOG_EXP, 0, 0, LN06); draw(COLORED);                         // 0.6
  row("table exp2 z"); fogged(0, D3DFOG_EXP2, 0, 0, LN06); draw(COLORED);                       // e^-0.5108256^2 = 0.77032: 0.1541 0.5378 0.4622: 39.3 137.1 117.9
  // both set: the table's (Wine's fog_test: "Untransformed, vertex fog != NONE and table fog != NONE")
  row("both, table linear"); deep_projection(); fogged(D3DFOG_EXP, D3DFOG_LINEAR, 0, 5, LN25); draw(COLORED);   // 0.6, not 0.4
  row("both, table exp"); deep_projection(); fogged(D3DFOG_LINEAR, D3DFOG_EXP, 0, 5, LN25); draw(COLORED);      // 0.4, not 0.6
  row("table, range on"); deep_projection(); fogged(0, D3DFOG_LINEAR, 0, 5, 0); rs(D3DRS_RANGEFOGENABLE, TRUE); draw(COLORED);   // the range is for vertex fog alone: 0.6
  // after a vertex shader. San Andreas's people write 0 to oFog and set table fog: drawn by oFog they were the fog's colour
  row("shader's 0, table w"); deep_projection(); fogged(0, D3DFOG_LINEAR, 0, 5, 0); fog_shader(1, 0); draw(COLORED);     // 0.6, not 0
  row("shader's 1, table z"); fogged(0, D3DFOG_LINEAR, 0, 1, 0); fog_shader(1, 1); draw(COLORED);                       // 0.4, not 1
  row("shader's 0.4"); deep_projection(); fogged(0, 0, 0, 5, 0); fog_shader(1, 0.4f); draw(COLORED);                    // oFog is the factor: 0.4
  row("shader's 0.4, mode set"); deep_projection(); fogged(D3DFOG_LINEAR, 0, 0, 5, 0); fog_shader(1, 0.4f); draw(COLORED);   // the vertex mode is the fixed function's: 0.4, not 0.6
  row("shader's none"); deep_projection(); fogged(0, 0, 0, 5, 0); fog_shader(0, 0); draw(COLORED);                      // the documentation says nothing; Wine's fog_with_shader_test: all in the fog
  row("both shaders, 0, table w"); deep_projection(); fogged(0, D3DFOG_EXP, 0, 5, LN25); fog_shader(1, 0); color_shader(); draw(COLORED);   // 0.4
  row("both shaders, 0, table z"); fogged(0, D3DFOG_EXP, 0, 1, LN06); fog_shader(1, 0); color_shader(); draw(COLORED);  // 0.6
  row("both shaders, 0.6"); deep_projection(); fogged(0, 0, 0, 5, 0); fog_shader(1, 0.6f); color_shader(); draw(COLORED);   // 0.6
  row("both shaders, none"); deep_projection(); fogged(0, 0, 0, 5, 0); fog_shader(0, 0); color_shader(); draw(COLORED);   // as "shader's none"
  // vertices already transformed: "place the fog factor in the alpha component of the specular color"
  row("screen"); fogged(0, 0, 0, 1, 0); EACH(c->z = 0.6f; c->specular = 0x66000000); draw(SCREEN | D3DFVF_SPECULAR);     // 0.4
  row("screen, table z"); fogged(0, D3DFOG_LINEAR, 0, 1, 0); EACH(c->z = 0.6f; c->specular = 0xFF000000); draw(SCREEN | D3DFVF_SPECULAR);   // 0.4, not 1
  row("screen, table w"); deep_projection(); fogged(0, D3DFOG_LINEAR, 0, 5, 0); EACH(c->z = 0.6f; c->w = 0.5f; c->specular = 0xFF000000); draw(SCREEN | D3DFVF_SPECULAR);   // w is 1 / 0.5: 0.6
  // start and end the same: (end - d) / 0 is above every factor before the end, so 1, and below them after it, so 0
  row("table, end 0.5"); fogged(0, D3DFOG_LINEAR, 0.5f, 0.5f, 0); draw(COLORED);                                        // z 0.6: all in the fog
  row("table, end 0.7"); fogged(0, D3DFOG_LINEAR, 0.7f, 0.7f, 0); draw(COLORED);                                        // D
  row("shader's 1, table, end 1"); deep_projection(); fogged(0, D3DFOG_LINEAR, 1, 1, 0); fog_shader(1, 1); draw(COLORED);   // w 2: all in the fog
  row("shader's 0, table, end 3"); deep_projection(); fogged(0, D3DFOG_LINEAR, 3, 3, 0); fog_shader(1, 0); draw(COLORED);   // D
  row("off"); fogged(D3DFOG_LINEAR, D3DFOG_LINEAR, 0, 1, 1); rs(D3DRS_FOGENABLE, FALSE); draw(COLORED);                 // D
  row("off, shader"); fogged(0, D3DFOG_LINEAR, 0, 1, 1); rs(D3DRS_FOGENABLE, FALSE); fog_shader(1, 0); draw(COLORED);   // D
}

// ---- texture stages ("D3DTEXTUREOP", "D3DTA"): the plain texture T at stage 0, and D, S and F ----
static void combined(const char *name, DWORD op) { row(name); texture(0, plain_texture); stage(0, op, D3DTA_TEXTURE, D3DTA_DIFFUSE); tss(0, D3DTSS_COLORARG0, D3DTA_TFACTOR); tss(0, D3DTSS_ALPHAARG0, D3DTA_TFACTOR); }
static void stages(void) {
  enum { TEX = D3DTA_TEXTURE, DIF = D3DTA_DIFFUSE, CUR = D3DTA_CURRENT, FAC = D3DTA_TFACTOR, SPE = D3DTA_SPECULAR, NOT = D3DTA_COMPLEMENT, ALPHA = D3DTA_ALPHAREPLICATE };
  group = "stage";
  combined("disable", D3DTOP_DISABLE); draw(BOTH);                             // D
  combined("selectarg1", D3DTOP_SELECTARG1); draw(BOTH);                       // T
  combined("selectarg2", D3DTOP_SELECTARG2); draw(BOTH);                       // D
  combined("modulate", D3DTOP_MODULATE); draw(BOTH);                           // T D: 0.12 0.08 0.48 0.32
  combined("modulate2x", D3DTOP_MODULATE2X); draw(BOTH);                       // 0.24 0.16 0.96 0.64
  combined("modulate4x", D3DTOP_MODULATE4X); draw(BOTH);                       // 0.48 0.32 1 1
  combined("add", D3DTOP_ADD); draw(BOTH);                                     // 0.8 0.6 1 1
  // T + D - 0.5 is 0.3 0.1 0.9 0.7, the middle of two bytes whatever the bytes added: a second stage takes 0.4 of it: 0.12 0.04 0.36 0.28
  combined("addsigned", D3DTOP_ADDSIGNED); rs(D3DRS_TEXTUREFACTOR, 0x66666666); stage(1, D3DTOP_MODULATE, CUR, FAC); draw(BOTH);
  combined("addsigned2x", D3DTOP_ADDSIGNED2X); draw(BOTH);                     // 0.6 0.2 1 1
  combined("subtract", D3DTOP_SUBTRACT); draw(BOTH);                           // T - D: 0.4 0 0.2 0
  combined("addsmooth", D3DTOP_ADDSMOOTH); draw(BOTH);                         // T + D - T D: 0.68 0.52 0.92 0.88
  combined("blenddiffusealpha", D3DTOP_BLENDDIFFUSEALPHA); draw(BOTH);         // 0.8 T + 0.2 D: 0.52 0.24 0.76 0.48
  combined("blendtexturealpha", D3DTOP_BLENDTEXTUREALPHA); draw(BOTH);         // 0.4 T + 0.6 D: 0.36 0.32 0.68 0.64
  combined("blendfactoralpha", D3DTOP_BLENDFACTORALPHA); draw(BOTH);           // 0.6 T + 0.4 D: 0.44 0.28 0.72 0.56
  row("blendcurrentalpha"); color_stage(0, D3DTOP_SELECTARG1, DIF, DIF); alpha_stage(0, D3DTOP_SELECTARG1, FAC, FAC);
  stage(1, D3DTOP_BLENDCURRENTALPHA, FAC, CUR); draw(BOTH);                    // the stage before gives D's colour and alpha 0.6: 0.6 F + 0.4 of it: 0.32 0.64 0.36 0.6
  combined("multiplyadd", D3DTOP_MULTIPLYADD); draw(BOTH);                     // arg0 + arg1 arg2: F + T D: 0.52 0.88 0.68 0.92
  combined("lerp", D3DTOP_LERP); draw(BOTH);                                   // arg0 arg1 + (1 - arg0) arg2: F T + (1 - F) D: 0.36 0.24 0.64 0.56
  row("current"); stage(0, D3DTOP_SELECTARG1, CUR, TEX); draw(BOTH);           // at stage 0 the diffuse colour: D
  row("tfactor"); stage(0, D3DTOP_SELECTARG1, FAC, TEX); draw(BOTH);           // F
  row("specular"); stage(0, D3DTOP_SELECTARG1, SPE, TEX); draw(BOTH);          // S
  row("complement"); stage(0, D3DTOP_SELECTARG1, DIF | NOT, TEX); draw(BOTH);  // 0.8 0.6 0.4 0.2
  row("alphareplicate"); texture(0, plain_texture); stage(0, D3DTOP_SELECTARG1, TEX | ALPHA, DIF); draw(BOTH);   // 0.4, four times
  row("both modifiers"); stage(0, D3DTOP_SELECTARG1, SPE | NOT | ALPHA, TEX); draw(BOTH);                        // 1 - 0.2, four times
  row("alpha apart"); texture(0, plain_texture); color_stage(0, D3DTOP_MODULATE, TEX, DIF); alpha_stage(0, D3DTOP_SELECTARG1, TEX, DIF); draw(BOTH);   // T D, and T's alpha: 0.12 0.08 0.48 0.4
  row("no alpha in the format"); texture(0, opaque); stage(0, D3DTOP_SELECTARG1, TEX, DIF); draw(BOTH);          // X8R8G8B8 reads as opaque: T, 1
  combined("second stage", D3DTOP_MODULATE); stage(1, D3DTOP_ADD, CUR, FAC); draw(BOTH);                         // T D + F: 0.52 0.88 0.68 0.92
  row("second texture"); texture(0, plain_texture); texture(1, grid); coordinates(0, 0.125f, 0.125f, 0, 1); coordinates(1, 0.375f, 0.625f, 0, 1);
  stage(0, D3DTOP_SELECTARG1, TEX, DIF); stage(1, D3DTOP_SELECTARG1, TEX, CUR); draw(COLORED | D3DFVF_TEX2);     // stage 1 has coordinates 1: texel (1, 2)
  // each clamped before the next: D + T is 0.8 0.6 1 1, by F 0.32 0.48 0.2 0.6, and S 0.72 0.68 0.8 0.8
  row("four stages"); texture(1, plain_texture); stage(0, D3DTOP_SELECTARG1, DIF, TEX); stage(1, D3DTOP_ADD, CUR, TEX); stage(2, D3DTOP_MODULATE, CUR, FAC); stage(3, D3DTOP_ADD, CUR, SPE); draw(BOTH | D3DFVF_TEX2);
  row("first disabled"); stage(0, D3DTOP_DISABLE, TEX, DIF); stage(1, D3DTOP_SELECTARG1, FAC, FAC); draw(BOTH);          // "and all stages with a higher index": D
  row("second disabled"); stage(1, D3DTOP_DISABLE, TEX, DIF); stage(2, D3DTOP_SELECTARG1, FAC, FAC); draw(BOTH);         // D
  row("specular added"); rs(D3DRS_SPECULARENABLE, TRUE); draw(BOTH);                                                    // D + S, D's alpha: 0.6 0.6 1 0.8
}

// ---- lighting ("Mathematics of Lighting"): the material below, no ambient light, its own colours the sources ----
static D3DLIGHT9 light_of(D3DLIGHTTYPE type, float r, float g, float b, float x, float y, float z) {   // its diffuse colour; at the eye, along (x, y, z)
  D3DLIGHT9 l; ZeroMemory(&l, sizeof l); l.Type = type; l.Diffuse = (D3DCOLORVALUE){r, g, b, 1}; l.Direction = (D3DVECTOR){x, y, z}; l.Range = 100; l.Attenuation0 = 1; l.Falloff = 1;
  return l;
}
static void lit_by(DWORD n, D3DLIGHT9 l) { DO(SetLight(dev, n, &l)); DO(LightEnable(dev, n, TRUE)); }
static D3DMATERIAL9 material;
static void lit(const char *name) {
  row(name); rs(D3DRS_LIGHTING, TRUE);
  ZeroMemory(&material, sizeof material); material.Diffuse = (D3DCOLORVALUE){0.4f, 0.6f, 0.8f, 0.6f}; material.Ambient = (D3DCOLORVALUE){0.6f, 0.4f, 0.2f, 1}; material.Specular = (D3DCOLORVALUE){0.2f, 0.6f, 0.4f, 1}; material.Power = 2;
  DO(SetMaterial(dev, &material));
}
#define AMBIENT 0x00663399u   // 0.4 0.2 0.6: by the material's, 0.24 0.08 0.12
#define SUN D3DLIGHT_DIRECTIONAL, 0.6f, 0.4f, 0.2f   // by the material's diffuse colour 0.24 0.24 0.16
#define LAMP D3DLIGHT_POINT, 0.6f, 1, 0.6f           // 0.24 0.6 0.48; at the eye N.L is 2/3 at every corner, and it is 3 away
static D3DLIGHT9 lamp(void) { D3DLIGHT9 l = light_of(LAMP, 0, 0, 0); l.Attenuation0 = 0.2f; l.Attenuation1 = 0.1f; l.Attenuation2 = 1 / 6.0f; return l; }   // 1 / (0.2 + 0.3 + 1.5): 1/2, so 1/3 of it: 0.08 0.2 0.16
static D3DLIGHT9 spot(float theta, float phi, float falloff) {   // its axis along z, so the cosine at a corner is 2/3; 0.24 0.48 0.72, by N.L 0.16 0.32 0.48
  D3DLIGHT9 l = light_of(D3DLIGHT_SPOT, 0.6f, 0.8f, 0.9f, 0, 0, 1); l.Theta = theta; l.Phi = phi; l.Falloff = falloff; return l;
}
static D3DLIGHT9 shiny(D3DLIGHTTYPE type, float r, float g, float b, float x, float y, float z) { D3DLIGHT9 l = light_of(type, 0, 0, 0, x, y, z); l.Specular = (D3DCOLORVALUE){r, g, b, 1}; return l; }
static void lights(void) {
  group = "light";
  lit("ambient"); rs(D3DRS_AMBIENT, AMBIENT); draw(LIT);                                       // 0.24 0.08 0.12, the diffuse colour's alpha 0.6
  lit("directional"); lit_by(0, light_of(SUN, 3, 0, 4)); draw(LIT);                            // the direction normalised, N.L is 0.8: 0.192 0.192 0.128
  lit("from behind"); rs(D3DRS_AMBIENT, AMBIENT); lit_by(0, light_of(SUN, 0, 0, -1)); draw(LIT);   // ambient's
  lit("a light's ambient"); rs(D3DRS_AMBIENT, AMBIENT); { D3DLIGHT9 l = light_of(SUN, 3, 0, 4); l.Ambient = (D3DCOLORVALUE){0.2f, 0.4f, 0.4f, 0}; lit_by(0, l); } draw(LIT);
                                                                                               // 0.6 0.4 0.2 by 0.6 0.6 1, and directional's: 0.552 0.432 0.328
  lit("point"); lit_by(0, lamp()); draw(LIT);                                                  // 0.08 0.2 0.16
  lit("point, out of range"); { D3DLIGHT9 l = lamp(); l.Range = 2.9f; lit_by(0, l); } draw(LIT);   // 3 away: nothing
  lit("two"); lit_by(0, light_of(SUN, 3, 0, 4)); lit_by(1, lamp()); draw(LIT);                 // 0.272 0.392 0.288
  lit("spot"); lit_by(0, spot(0.7344160f, 2.3185590f, 2)); draw(LIT);                          // cosines 14/15 and 0.4: ((2/3 - 0.4) / (14/15 - 0.4))^2 is 1/4: 0.04 0.08 0.12
  lit("spot, inner cone"); lit_by(0, spot(2.0943951f, 2.3185590f, 2)); draw(LIT);              // cosine 0.5: 0.16 0.32 0.48
  lit("spot, outside"); lit_by(0, spot(0.7344160f, 1.5907977f, 2)); draw(LIT);                 // cosine 0.7: nothing
  lit("vertex sources"); rs(D3DRS_COLORVERTEX, TRUE); rs(D3DRS_DIFFUSEMATERIALSOURCE, D3DMCS_COLOR1); rs(D3DRS_AMBIENTMATERIALSOURCE, D3DMCS_COLOR2);
  rs(D3DRS_AMBIENT, AMBIENT); lit_by(0, light_of(SUN, 0, 0, 1)); draw(LIT | BOTH);             // D by the sun 0.12 0.16 0.12, S by the ambient light 0.16 0.04 0.36: 0.28 0.2 0.48, D's alpha
  lit("sources off"); rs(D3DRS_DIFFUSEMATERIALSOURCE, D3DMCS_COLOR1); rs(D3DRS_AMBIENTMATERIALSOURCE, D3DMCS_COLOR2); rs(D3DRS_COLORVERTEX, FALSE);
  rs(D3DRS_AMBIENT, AMBIENT); lit_by(0, light_of(SUN, 0, 0, 1)); draw(LIT | BOTH);             // the material's: 0.24 + 0.24, 0.24 + 0.08, 0.16 + 0.12
  lit("sources not there"); rs(D3DRS_COLORVERTEX, TRUE); rs(D3DRS_DIFFUSEMATERIALSOURCE, D3DMCS_COLOR1); rs(D3DRS_AMBIENTMATERIALSOURCE, D3DMCS_COLOR2);
  rs(D3DRS_AMBIENT, AMBIENT); lit_by(0, light_of(SUN, 0, 0, 1)); draw(LIT);                    // the same
  lit("emissive"); material.Emissive = (D3DCOLORVALUE){0.2f, 0, 0.4f, 0}; DO(SetMaterial(dev, &material)); rs(D3DRS_AMBIENT, AMBIENT); draw(LIT);   // 0.44 0.08 0.52
  lit("emissive source"); rs(D3DRS_COLORVERTEX, TRUE); rs(D3DRS_EMISSIVEMATERIALSOURCE, D3DMCS_COLOR1); draw(LIT | BOTH);   // D, the material's alpha
  // The viewer far away along the z axis, on the side the corners face: at (0, 0, -1), the camera looking along +z ("Specular
  // Lighting" writes (0, 0, 1), which is behind them). The light 0.96 to the side and 0.28 before them: H is (0.6, 0, -0.8), N.H squared 0.64
  lit("specular"); rs(D3DRS_SPECULARENABLE, TRUE); lit_by(0, shiny(D3DLIGHT_DIRECTIONAL, 1, 0.5f, 0.5f, -24, 0, 7)); draw(LIT);   // 0.2 0.3 0.2 by 0.64: 0.128 0.192 0.128
  lit("specular off"); lit_by(0, shiny(D3DLIGHT_DIRECTIONAL, 1, 0.5f, 0.5f, -24, 0, 7)); draw(LIT);                              // nothing
  lit("specular source"); rs(D3DRS_SPECULARENABLE, TRUE); rs(D3DRS_COLORVERTEX, TRUE); rs(D3DRS_SPECULARMATERIALSOURCE, D3DMCS_COLOR2);
  lit_by(0, shiny(D3DLIGHT_DIRECTIONAL, 1, 0.5f, 0.5f, -24, 0, 7)); draw(LIT | BOTH);          // S: 0.4 0.1 0.3 by 0.64: 0.256 0.064 0.192
  // a lamp at the eye: for the local viewer H is L, N.H 2/3. For the far one H is along (2, 1, -5): N.H squared is 25/30
  lit("viewer near"); rs(D3DRS_SPECULARENABLE, TRUE); rs(D3DRS_LOCALVIEWER, TRUE); lit_by(0, shiny(D3DLIGHT_POINT, 0.72f, 0.72f, 0.72f, 0, 0, 0)); draw(LIT);   // 0.144 0.432 0.288 by 4/9: 0.064 0.192 0.128
  lit("viewer far"); rs(D3DRS_SPECULARENABLE, TRUE); rs(D3DRS_LOCALVIEWER, FALSE); lit_by(0, shiny(D3DLIGHT_POINT, 0.72f, 0.72f, 0.72f, 0, 0, 0)); draw(LIT);   // by 5/6: 0.12 0.36 0.24
  lit("short normal"); normals(0, 0, -0.5f); lit_by(0, light_of(SUN, 0, 0, 1)); draw(LIT);     // as it is, N.L is 0.5: 0.12 0.12 0.08
  lit("normalised"); normals(0, 0, -0.5f); rs(D3DRS_NORMALIZENORMALS, TRUE); lit_by(0, light_of(SUN, 0, 0, 1)); draw(LIT);   // 0.24 0.24 0.16
  // a world 16/9 as deep: the normal goes by the inverse transpose, (0.6, 0, -0.8) to (0.6, 0, -0.45), which is (0.8, 0, -0.6)
  lit("normal of a deep world"); transform(D3DTS_WORLD, MATRIX(1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 16 / 9.0f, 0,  0, 0, 0, 1)); depth(1.125f); normals(0.6f, 0, -0.8f);
  rs(D3DRS_NORMALIZENORMALS, TRUE); lit_by(0, light_of(D3DLIGHT_DIRECTIONAL, 1, 0.4f, 0.25f, 0, 0, 1)); draw(LIT);           // 0.4 0.24 0.2 by 0.6: 0.24 0.144 0.12
  lit("back face"); order(1, 0, 3, 2); lit_by(0, light_of(SUN, 0, 0, 1)); draw(LIT);           // wound the other way, by its own normal: 0.24 0.24 0.16
  // lights are in the world: a camera that looks along -z from the origin, then one 2 behind the lamp's place
  lit("sun of the world"); transform(D3DTS_VIEW, MATRIX(1, 0, 0, 0,  0, -1, 0, 0,  0, 0, -1, 0,  0, 0, 0, 1)); EACH(c->y = -c->y; c->z = -2); normals(0, 0, 1);
  lit_by(0, light_of(SUN, 0, 0, -1)); draw(LIT);                                               // 0.24 0.24 0.16
  lit("lamp of the world"); transform(D3DTS_VIEW, MOVED(0, 0, 2)); depth(0); { D3DLIGHT9 l = lamp(); l.Position.z = -2; lit_by(0, l); } draw(LIT);   // as point: 0.08 0.2 0.16
  // shading: "for a triangle list, the first vertex of the triangle i is i * 3", of a strip i, of a fan i + 1
  row("smooth"); slope(); draw(COLORED);                                                       // 604033ff
  row("flat"); rs(D3DRS_SHADEMODE, D3DSHADE_FLAT); colors(D, T, F, S); draw(COLORED);          // in the strip's first triangle: D
  row("flat, second of a strip"); rs(D3DRS_SHADEMODE, D3DSHADE_FLAT); order(3, 2, 1, 0); colors(D, T, F, S); draw(COLORED);   // T
  row("flat, second of a fan"); rs(D3DRS_SHADEMODE, D3DSHADE_FLAT); order(2, 3, 1, 0); colors(D, T, F, S);
  pack(packed, COLORED, corner, 4); DO(SetFVF(dev, COLORED)); DO(DrawPrimitiveUP(dev, D3DPT_TRIANGLEFAN, 2, packed, stride));   // F
  row("flat, shaders"); rs(D3DRS_SHADEMODE, D3DSHADE_FLAT); colors(D, T, F, S); fog_shader(1, 1); color_shader(); draw(COLORED);   // D
}

// ---- transforms and texture coordinates: a slope of colour, or the grid's texel ----
static void mapped(const char *name) { row(name); texture(0, grid); stage(0, D3DTOP_SELECTARG1, D3DTA_TEXTURE, D3DTA_DIFFUSE); }
static void transforms(void) {
  group = "transform";
  // the world turns (x, y, z) to (-y, x, z + 1), the view moves it by (1, 1, 1): in any other order the corners are elsewhere
  row("world, view, projection"); deep_projection(); transform(D3DTS_WORLD, MATRIX(0, 1, 0, 0,  -1, 0, 0, 0,  0, 0, 1, 0,  0, 0, 1, 1)); transform(D3DTS_VIEW, MOVED(1, 1, 1));
  EACH(float x = c->x; c->x = c->y - 1; c->y = 1 - x; c->z = 0); slope(); draw(COLORED);       // 604033ff
  row("multiplied"); transform(D3DTS_WORLD, MOVED(1, 0, 0)); DO(MultiplyTransform(dev, D3DTS_WORLD, (const D3DMATRIX *)MATRIX(2, 0, 0, 0,  0, 1, 0, 0,  0, 0, 1, 0,  0, 0, 0, 1)));
  EACH(c->x = (c->x - 1) / 2); slope(); draw(COLORED);                                         // the one given first: 2 x + 1
  row("blended"); rs(D3DRS_VERTEXBLEND, D3DVBF_1WEIGHTS); transform(D3DTS_WORLDMATRIX(1), MOVED(4, 0, 0)); EACH(c->x -= 1; c->w = 0.75f); slope(); draw(D3DFVF_XYZB1 | D3DFVF_DIFFUSE);   // 0.75 x + 0.25 (x + 4)
  mapped("coordinates"); coordinates(0, 0.375f, 0.625f, 0, 1); draw(MAPPED);                   // texel (1, 2)
  mapped("the second set"); coordinates(0, 0.375f, 0.625f, 0, 1); coordinates(1, 0.875f, 0.375f, 0, 1); tss(0, D3DTSS_TEXCOORDINDEX, 1); draw(COLORED | D3DFVF_TEX2);   // (3, 1)
  // a coordinate set is given a 1 after its last component: two components are moved by the matrix's third row, three by its fourth
#define SCALED_AND_MOVED MATRIX(2, 0, 0, 0,  0, 1, 0, 0,  0.5f, 0.75f, 1, 0,  0, 0, 0, 1)
  mapped("matrix"); tss(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2); transform(D3DTS_TEXTURE0, SCALED_AND_MOVED); coordinates(0, 0.0625f, 0.125f, 0, 1); draw(MAPPED);   // 0.625 0.875: (2, 3)
  mapped("second stage's matrix"); texture(0, 0); texture(1, grid); stage(0, D3DTOP_SELECTARG1, D3DTA_DIFFUSE, D3DTA_DIFFUSE); stage(1, D3DTOP_SELECTARG1, D3DTA_TEXTURE, D3DTA_CURRENT);
  tss(1, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2); transform(D3DTS_TEXTURE1, SCALED_AND_MOVED); coordinates(1, 0.0625f, 0.125f, 0, 1); draw(COLORED | D3DFVF_TEX2);     // (2, 3)
  mapped("matrix, volume"); texture(0, volume); tss(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT3); transform(D3DTS_TEXTURE0, MATRIX(1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 2, 0,  0, 0, 0.5f, 1));
  coordinates(0, 0, 0, 0.0625f, 1); draw(MAPPED | D3DFVF_TEXCOORDSIZE3(0));                    // 0.125 + 0.5: slice 2: 100 100 200
  mapped("projected by the third"); tss(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT3 | D3DTTFF_PROJECTED); transform(D3DTS_TEXTURE0, MATRIX(2, 0, 0, 0,  0, 1, 0, 0,  0, 0, 2, 0,  0, 0, 0, 1));
  coordinates(0, 0.625f, 0.25f, 1, 1); draw(MAPPED | D3DFVF_TEXCOORDSIZE3(0));                 // 1.25 0.25 2: 0.625 0.125: (2, 0)
  mapped("projected by the fourth"); tss(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT4 | D3DTTFF_PROJECTED); transform(D3DTS_TEXTURE0, MATRIX(1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 1, 0,  0.75f, 0, 0, 2));
  coordinates(0, 0.5f, 0.25f, 0, 1); draw(MAPPED | D3DFVF_TEXCOORDSIZE3(0));                   // 1.25 0.25 0 2: (2, 0)
  // generated: the pixel is at (-0.5, 0.5, 2) before the eye
  mapped("position"); transform(D3DTS_WORLD, MOVED(1, 0, 0)); EACH(c->x -= 1); tss(0, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION); tss(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);
  transform(D3DTS_TEXTURE0, MATRIX(0.25f, 0, 0, 0,  0, 0.25f, 0, 0,  0, 0, 1, 0,  0.5f, 0.5f, 0, 1)); draw(MAPPED);              // 0.375 0.625: (1, 2)
  mapped("position, projected"); deep_projection(); tss(0, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION); tss(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT3 | D3DTTFF_PROJECTED);
  transform(D3DTS_TEXTURE0, MATRIX(0.5f, 0, 0, 0,  0, 0.5f, 0, 0,  0.5f, 0.5f, 1, 0,  0, 0, 0, 1)); draw(MAPPED);                // (-0.25 + 1) / 2, (0.25 + 1) / 2: (1, 2)
  mapped("normal"); transform(D3DTS_WORLD, MATRIX(0, 1, 0, 0,  -1, 0, 0, 0,  0, 0, 1, 0,  0, 0, 0, 1)); EACH(float x = c->x; c->x = c->y; c->y = -x); normals(0.625f, -0.375f, 0);
  tss(0, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACENORMAL); draw(MAPPED | D3DFVF_NORMAL);    // turned: 0.375 0.625: (1, 2)
  // the eye's ray to a corner, (x, y, 2) / 3, comes back from the square as (x, y, -2) / 3: at the pixel -1/6 and 1/6
  mapped("reflection"); tss(0, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEREFLECTIONVECTOR); tss(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);
  transform(D3DTS_TEXTURE0, MATRIX(0.75f, 0, 0, 0,  0, 0.75f, 0, 0,  0, 0, 1, 0,  0.5f, 0.5f, 0, 1)); draw(MAPPED | D3DFVF_NORMAL);   // 0.375 0.625: (1, 2)
  mapped("wrap"); coordinates(0, 1.375f, -0.375f, 0, 1); draw(MAPPED);                         // 0.375 0.625: (1, 2)
#define ADDRESS(mode) DO(SetSamplerState(dev, 0, D3DSAMP_ADDRESSU, mode)); DO(SetSamplerState(dev, 0, D3DSAMP_ADDRESSV, mode))
  mapped("mirror"); ADDRESS(D3DTADDRESS_MIRROR); coordinates(0, 1.375f, -0.375f, 0, 1); draw(MAPPED);   // 0.625 0.375: (2, 1)
  mapped("clamp"); ADDRESS(D3DTADDRESS_CLAMP); coordinates(0, 1.375f, -0.375f, 0, 1); draw(MAPPED);     // (3, 0)
  mapped("linear"); DO(SetSamplerState(dev, 0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR)); coordinates(0, 0.25f, 0.625f, 0, 1); draw(MAPPED);   // between texels 0 and 1 of row 2: 40 100 200
}

// ---- what a pixel becomes in the target: K is there, D is drawn ----
static void blended(const char *name, DWORD source, DWORD target, DWORD op) { row(name); rs(D3DRS_ALPHABLENDENABLE, TRUE); rs(D3DRS_SRCBLEND, source); rs(D3DRS_DESTBLEND, target); rs(D3DRS_BLENDOP, op); }
static void channel(int k) { rs(D3DRS_COLORWRITEENABLE, 1u << k); }   // red, green, blue
static const char *const functions[8] = {"never", "less", "equal", "lessequal", "greater", "notequal", "greaterequal", "always"};
// Each comparison is asked three times, of a value under, at and over the other one, and draws white into the red, the
// green and the blue channel: what it lets through is ff, what not K's 99, 33, 66. The names are the comparisons':
//   never 993366, less ff3366, equal 99ff66, lessequal ffff66, greater 9933ff, notequal ff33ff, greaterequal 99ffff, always ffffff; K's alpha 66
static void compared(const char *what) {
  static char names[24][24]; static int n; group = what;
  for (DWORD f = D3DCMP_NEVER; f <= D3DCMP_ALWAYS; f++) {
    sprintf(names[n], "%s", functions[f - 1]); row(names[n++]);
    if (what[0] == 'a') {   // the pixel's alpha against the reference, 0xcc
      rs(D3DRS_ALPHATESTENABLE, TRUE); rs(D3DRS_ALPHAFUNC, f); rs(D3DRS_ALPHAREF, 0xCC);
      for (int k = 0; k < 3; k++) { channel(k); draw_in(0xCBFFFFFF + k * 0x01000000u); }
    } else if (what[0] == 'd') {   // the pixel's depth, 0.3, 0.6 and 0.9, against the buffer's 0.6
      rs(D3DRS_ZENABLE, TRUE); rs(D3DRS_ZFUNC, D3DCMP_ALWAYS); rs(D3DRS_COLORWRITEENABLE, 0); draw(COLORED);
      rs(D3DRS_ZFUNC, f); rs(D3DRS_ZWRITEENABLE, FALSE);
      for (int k = 0; k < 3; k++) { channel(k); depth(1.0f + k); draw_in(WHITE); }
    } else {   // the reference, 1, 2 and 3, against the buffer's 2
      rs(D3DRS_STENCILENABLE, TRUE); rs(D3DRS_STENCILREF, 2); rs(D3DRS_STENCILPASS, D3DSTENCILOP_REPLACE); rs(D3DRS_COLORWRITEENABLE, 0); draw(COLORED);
      rs(D3DRS_STENCILFUNC, f); rs(D3DRS_STENCILPASS, D3DSTENCILOP_KEEP);
      for (int k = 0; k < 3; k++) { channel(k); rs(D3DRS_STENCILREF, 1 + k); draw_in(WHITE); }
    }
  }
}
// The stencil buffer's value as a colour: each of its bits that is set adds its own weight to channel k, black before
static void show_stencil(int k) {
  rs(D3DRS_ZENABLE, FALSE); rs(D3DRS_TWOSIDEDSTENCILMODE, FALSE); channel(k); rs(D3DRS_STENCILFUNC, D3DCMP_ALWAYS); rs(D3DRS_STENCILMASK, 0xFF); rs(D3DRS_STENCILWRITEMASK, 0xFF); rs(D3DRS_STENCILPASS, D3DSTENCILOP_KEEP);
  draw_in(0); rs(D3DRS_ALPHABLENDENABLE, TRUE); rs(D3DRS_SRCBLEND, D3DBLEND_ONE); rs(D3DRS_DESTBLEND, D3DBLEND_ONE); rs(D3DRS_STENCILFUNC, D3DCMP_NOTEQUAL); rs(D3DRS_STENCILREF, 0);
  for (int b = 0; b < 8; b++) { rs(D3DRS_STENCILMASK, 1u << b); draw_in(0x010101u << b); }
  rs(D3DRS_ALPHABLENDENABLE, FALSE); rs(D3DRS_STENCILFUNC, D3DCMP_ALWAYS); rs(D3DRS_STENCILMASK, 0xFF); rs(D3DRS_COLORWRITEENABLE, 0);
}
static void set_stencil(DWORD value) { rs(D3DRS_STENCILENABLE, TRUE); rs(D3DRS_COLORWRITEENABLE, 0); rs(D3DRS_STENCILREF, value); rs(D3DRS_STENCILPASS, D3DSTENCILOP_REPLACE); draw(COLORED); }
static void stencil_op(const char *name, DWORD op) {   // on 05, ff and 00, shown as red, green and blue; the reference is 2a
  static const DWORD from[3] = {0x05, 0xFF, 0x00}; row(name);
  for (int k = 0; k < 3; k++) { set_stencil(from[k]); rs(D3DRS_STENCILREF, 0x2A); rs(D3DRS_STENCILPASS, op); draw(COLORED); show_stencil(k); }
}
static void outputs(void) {
  group = "blend";
  blended("source alpha", D3DBLEND_SRCALPHA, D3DBLEND_INVSRCALPHA, D3DBLENDOP_ADD); draw(COLORED);    // 0.8 D + 0.2 K: 0.28 0.36 0.56 0.72
  blended("both source alpha", D3DBLEND_BOTHSRCALPHA, D3DBLEND_ZERO, D3DBLENDOP_ADD); draw(COLORED);  // the same: "the destination blend selection is overridden"
  blended("both inverse alpha", D3DBLEND_BOTHINVSRCALPHA, D3DBLEND_ZERO, D3DBLENDOP_ADD); draw(COLORED);   // 0.2 D + 0.8 K: 0.52 0.24 0.44 0.48
  blended("additive", D3DBLEND_ONE, D3DBLEND_ONE, D3DBLENDOP_ADD); draw(COLORED);                     // 0.8 0.6 1 1
  blended("target's color", D3DBLEND_DESTCOLOR, D3DBLEND_ZERO, D3DBLENDOP_ADD); draw(COLORED);        // D K: 0.12 0.08 0.24 0.32
  blended("inverse target's color", D3DBLEND_INVDESTCOLOR, D3DBLEND_ZERO, D3DBLENDOP_ADD); draw(COLORED);  // D (1 - K): 0.08 0.32 0.36 0.48
  blended("source's color", D3DBLEND_ZERO, D3DBLEND_SRCCOLOR, D3DBLENDOP_ADD); draw(COLORED);         // K D
  blended("inverse source's color", D3DBLEND_ONE, D3DBLEND_INVSRCCOLOR, D3DBLENDOP_ADD); draw(COLORED);    // D + K (1 - D): 0.68 0.52 0.76 0.88
  blended("target's alpha", D3DBLEND_DESTALPHA, D3DBLEND_INVDESTALPHA, D3DBLENDOP_ADD); draw(COLORED);     // 0.4 D + 0.6 K: 0.44 0.28 0.48 0.56
  blended("saturated alpha", D3DBLEND_SRCALPHASAT, D3DBLEND_ZERO, D3DBLENDOP_ADD); draw(COLORED);     // the smaller of 0.8 and 1 - 0.4, and 1 for alpha: 0.12 0.24 0.36 0.8
  blended("subtract", D3DBLEND_ONE, D3DBLEND_ONE, D3DBLENDOP_SUBTRACT); draw(COLORED);                // D - K: 0 0.2 0.2 0.4
  blended("reverse subtract", D3DBLEND_ONE, D3DBLEND_ONE, D3DBLENDOP_REVSUBTRACT); draw(COLORED);     // K - D: 0.4 0 0 0
  blended("min", D3DBLEND_ONE, D3DBLEND_ONE, D3DBLENDOP_MIN); draw(COLORED);                          // 0.2 0.2 0.4 0.4
  blended("max", D3DBLEND_SRCALPHA, D3DBLEND_INVSRCALPHA, D3DBLENDOP_MAX); draw(COLORED);             // 0.6 0.4 0.6 0.8, whatever the factors (Direct3D 9 does not use them for the two)
  blended("alpha apart", D3DBLEND_SRCALPHA, D3DBLEND_INVSRCALPHA, D3DBLENDOP_ADD); rs(D3DRS_SEPARATEALPHABLENDENABLE, TRUE);
  rs(D3DRS_SRCBLENDALPHA, D3DBLEND_ONE); rs(D3DRS_DESTBLENDALPHA, D3DBLEND_ZERO); rs(D3DRS_BLENDOPALPHA, D3DBLENDOP_ADD); draw(COLORED);       // source alpha's colour, 0.8
  blended("alpha's operation", D3DBLEND_SRCALPHA, D3DBLEND_INVSRCALPHA, D3DBLENDOP_ADD); rs(D3DRS_SEPARATEALPHABLENDENABLE, TRUE);
  rs(D3DRS_SRCBLENDALPHA, D3DBLEND_ONE); rs(D3DRS_DESTBLENDALPHA, D3DBLEND_ONE); rs(D3DRS_BLENDOPALPHA, D3DBLENDOP_SUBTRACT); draw(COLORED);   // and 0.8 - 0.4
  blended("nothing", D3DBLEND_ZERO, D3DBLEND_ONE, D3DBLENDOP_ADD); draw(COLORED);                     // K
  group = "mask";
  row("red, alpha"); rs(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_ALPHA); draw(COLORED);      // D's 0.2, K's 0.2 0.4, D's 0.8
  row("green, blue"); rs(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE); draw(COLORED);    // K's 0.6, D's 0.4 0.6, K's 0.4
  row("scissor, inside"); rs(D3DRS_SCISSORTESTENABLE, TRUE); { RECT rc = {left, top, left + 4, top + 4}; DO(SetScissorRect(dev, &rc)); } draw(COLORED);        // D
  row("scissor, outside"); rs(D3DRS_SCISSORTESTENABLE, TRUE); { RECT rc = {left + 4, top, left + 8, top + 8}; DO(SetScissorRect(dev, &rc)); } draw(COLORED);   // K
  // white, clockwise in red and the other way round in green
  for (DWORD k = D3DCULL_NONE; k <= D3DCULL_CCW; k++) { static const char *const names[3] = {"cull none", "cull clockwise", "cull the others"}; row(names[k - 1]); rs(D3DRS_CULLMODE, k); channel(0); draw_in(WHITE); order(1, 0, 3, 2); channel(1); draw_in(WHITE); }
                                                                                                      // ffff66, 99ff66, ff3366, and K's alpha
  compared("alpha test"); compared("depth test");
  group = "depth";
  row("written"); rs(D3DRS_ZENABLE, TRUE); depth(1); draw(COLORED); depth(2); draw_in(F);                                 // D is nearer
  row("not written"); rs(D3DRS_ZENABLE, TRUE); rs(D3DRS_ZWRITEENABLE, FALSE); depth(1); draw(COLORED); depth(2); draw_in(F);   // F: the buffer is as it was cleared, 1
  // z 0.3 in the range from 0.5 to 1 is 0.65: farther than 0.6
  row("range"); rs(D3DRS_ZENABLE, TRUE); draw(COLORED); { D3DVIEWPORT9 vp = {left, top, SIDE, SIDE, 0.5f, 1}; DO(SetViewport(dev, &vp)); } rs(D3DRS_ZFUNC, D3DCMP_GREATER); depth(1); draw_in(F);   // F
  row("bias"); rs(D3DRS_ZENABLE, TRUE); draw(COLORED); rs(D3DRS_ZFUNC, D3DCMP_LESS); rsf(D3DRS_DEPTHBIAS, -0.001f); draw_in(F);   // 0.599 is less than 0.6: F
  compared("stencil test");
  group = "stencil";
  stencil_op("keep", D3DSTENCILOP_KEEP);         // 05 ff 00
  stencil_op("zero", D3DSTENCILOP_ZERO);         // 00 00 00
  stencil_op("replace", D3DSTENCILOP_REPLACE);   // 2a 2a 2a
  stencil_op("incrsat", D3DSTENCILOP_INCRSAT);   // 06 ff 01
  stencil_op("decrsat", D3DSTENCILOP_DECRSAT);   // 04 fe 00
  stencil_op("invert", D3DSTENCILOP_INVERT);     // fa 00 ff
  stencil_op("incr", D3DSTENCILOP_INCR);         // 06 00 01
  stencil_op("decr", D3DSTENCILOP_DECR);         // 04 fe ff
  row("which operation");   // on 05: the stencil test fails: inverted; it passes and the depth test fails: one more; both pass: one less: fa 06 04
  for (int k = 0; k < 3; k++) {
    set_stencil(5); rs(D3DRS_STENCILFAIL, D3DSTENCILOP_INVERT); rs(D3DRS_STENCILZFAIL, D3DSTENCILOP_INCR); rs(D3DRS_STENCILPASS, D3DSTENCILOP_DECR);
    rs(D3DRS_STENCILFUNC, k ? D3DCMP_ALWAYS : D3DCMP_NEVER); rs(D3DRS_ZENABLE, TRUE); rs(D3DRS_ZWRITEENABLE, FALSE); rs(D3DRS_ZFUNC, k == 1 ? D3DCMP_NEVER : D3DCMP_ALWAYS); draw(COLORED);
    rs(D3DRS_STENCILFAIL, D3DSTENCILOP_KEEP); rs(D3DRS_STENCILZFAIL, D3DSTENCILOP_KEEP); show_stencil(k);
  }
  row("read mask");   // 15 against 05: through 0f the two are equal, through ff and f0 not: ff3366
  set_stencil(5); rs(D3DRS_STENCILPASS, D3DSTENCILOP_KEEP); rs(D3DRS_STENCILFUNC, D3DCMP_EQUAL); rs(D3DRS_STENCILREF, 0x15);
  for (int k = 0; k < 3; k++) { static const DWORD masks[3] = {0x0F, 0xFF, 0xF0}; channel(k); rs(D3DRS_STENCILMASK, masks[k]); draw_in(WHITE); }
  row("write mask");   // ff over 05 through 3c is 3d, 00 over ff through 0f f0, 00 inverted through aa aa
  for (int k = 0; k < 3; k++) {
    static const DWORD from[3] = {0x05, 0xFF, 0x00}, masks[3] = {0x3C, 0x0F, 0xAA}, references[3] = {0xFF, 0, 0};
    set_stencil(from[k]); rs(D3DRS_STENCILWRITEMASK, masks[k]); rs(D3DRS_STENCILREF, references[k]); rs(D3DRS_STENCILPASS, k == 2 ? D3DSTENCILOP_INVERT : D3DSTENCILOP_REPLACE); draw(COLORED); show_stencil(k);
  }
  row("two sides");   // on 05, clockwise one more and the others one less: a clockwise square 06, another 04, both 05
  for (int k = 0; k < 3; k++) {
    set_stencil(5); rs(D3DRS_TWOSIDEDSTENCILMODE, TRUE); rs(D3DRS_STENCILPASS, D3DSTENCILOP_INCR); rs(D3DRS_CCW_STENCILPASS, D3DSTENCILOP_DECR);
    if (k != 1) draw(COLORED);
    order(1, 0, 3, 2); if (k != 0) draw(COLORED);
    order(1, 0, 3, 2); show_stencil(k);
  }
}

// ---- shaders: a = 0.2 0.4 0.6 0.8, b = 0.6 0.2 0.4 1, n = -0.4 0.4 -0.2 0.6 ----
#define VS(name, major, minor, ...) do { row(name); vs(major, minor); __VA_ARGS__; end(); draw(COLORED); } while (0)
static const D3DVERTEXELEMENT9 whole_numbers[] = {{0, 0, D3DDECLTYPE_FLOAT3, 0, D3DDECLUSAGE_POSITION, 0}, {0, 12, D3DDECLTYPE_UBYTE4, 0, D3DDECLUSAGE_BLENDINDICES, 0}, {0, 16, D3DDECLTYPE_SHORT2, 0, D3DDECLUSAGE_TEXCOORD, 0}, D3DDECL_END()};
static void draw_whole_numbers(void) {   // UBYTE4 51 102 153 204, SHORT2 2 -1
  struct { float x, y, z; BYTE b[4]; short s[2]; } w[4]; IDirect3DVertexDeclaration9 *made;
  for (int i = 0; i < 4; i++) { w[i].x = corner[i].x; w[i].y = corner[i].y; w[i].z = corner[i].z; for (int k = 0; k < 4; k++) w[i].b[k] = (BYTE)(51 * (k + 1)); w[i].s[0] = 2; w[i].s[1] = -1; }
  DO(CreateVertexDeclaration(dev, whole_numbers, &made)); DO(SetVertexDeclaration(dev, made)); IDirect3DVertexDeclaration9_Release(made);
  DO(DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, w, sizeof w[0]));
}
static void vertex_shaders(void) {
  group = "vs_1_1";
  VS("mov", 1, 1, OP(D3DSIO_MOV, oD(0), VC(A)));                                               // a
  VS("def", 1, 1, def(10, 0.6f, 0.4f, 0.2f, 1); OP(D3DSIO_MOV, oD(0), VC(A)));   // the shader's own c10: 0.6 0.4 0.2 1
  VS("c81, a def's number", 1, 1, DO(SetVertexShaderConstantF(dev, 81, constants[C_F], 1)); OP(D3DSIO_MOV, oD(0), c_(81)));   // C_F, the shader ending five words on: 0.4 0.8 0.2 0.6
  VS("add", 1, 1, OP(D3DSIO_ADD, oD(0), VC(A), VC(B)));                                        // 0.8 0.6 1 1
  VS("sub", 1, 1, OP(D3DSIO_SUB, oD(0), VC(B), VC(A)));                                        // 0.4 0 0 0.2
  VS("mad", 1, 1, OP(D3DSIO_MAD, oD(0), VC(A), VC(B), VC(A)));                                 // 0.32 0.48 0.84 1
  VS("dp3", 1, 1, OP(D3DSIO_DP3, oD(0), VC(A), VC(B)));                                        // 0.12 + 0.08 + 0.24 = 0.44
  VS("dp4", 1, 1, OP(D3DSIO_DP4, oD(0), VC(A), VC(N)));                                        // -0.08 + 0.16 - 0.12 + 0.48 = 0.44
  VS("min", 1, 1, OP(D3DSIO_MIN, oD(0), VC(A), VC(B)));                                        // 0.2 0.2 0.4 0.8
  VS("max", 1, 1, OP(D3DSIO_MAX, oD(0), VC(A), VC(N)));                                        // a
  VS("slt", 1, 1, OP(D3DSIO_SLT, oD(0), VC(A), VC(HALF)));                                     // a under 0.2 0.5 0.6 0: 0 1 0 0
  VS("sge", 1, 1, OP(D3DSIO_SGE, oD(0), VC(A), VC(HALF)));                                     // 1 0 1 1
  VS("rcp", 1, 1, OP(D3DSIO_RCP, oD(0), ALL(VC(MIXED), 0)));                                   // 1 / 1.25
  VS("rsq", 1, 1, OP(D3DSIO_RSQ, oD(0), ALL(VC(MIXED), 1)));                                   // of -6.25's absolute value: 0.4
  VS("lit", 1, 1, def(30, 0.4f, 0.5f, 0, 2); OP(D3DSIO_LIT, oD(0), c_(30)));   // 1, 0.4, 0.5 squared: 63.75, 1
  VS("dst", 1, 1, OP(D3DSIO_DST, oD(0), VC(A), VC(B)));                                        // 1, 0.4 0.2, a's z, b's w: 1 0.08 0.6 1
  VS("negated, swizzled", 1, 1, OP(D3DSIO_MOV, oD(0), (VC(N) & ~0xFF0000u) | 0xC90000u | D3DSPSM_NEG));   // -n.yzxw: -0.4 0.2 0.4 -0.6
  // a0 is rounded down by mov: c[1.7 + a], c[-0.3 + b] and, by mova, to the nearest (Wine's test_mova)
  VS("c[a0.x + n]", 1, 1, OP(D3DSIO_MOV, a0_x, ALL(VC(MIXED), 2)); OP(D3DSIO_MOV, oD(0), AT(VC(A))));     // b
  VS("c[a0.x + n], below 0", 1, 1, OP(D3DSIO_MOV, a0_x, ALL(VC(MIXED), 3)); OP(D3DSIO_MOV, oD(0), AT(VC(B))));   // a
  VS("clamped", 1, 1, OP(D3DSIO_MOV, oD(0), VC(TWO)); rs(D3DRS_TEXTUREFACTOR, 0x66666666); stage(0, D3DTOP_MODULATE, D3DTA_DIFFUSE, D3DTA_TFACTOR));   // oD0 is at most 1, and the factor is the fixed stage's: 0.4
  VS("oD1", 1, 1, OP(D3DSIO_MOV, oD(0), VC(A)); OP(D3DSIO_MOV, oD(1), VC(C_F)); rs(D3DRS_SPECULARENABLE, TRUE));      // a, and 0.4 0.8 0.2 added: 0.6 1 0.8 0.8
  VS("oT0", 1, 1, def(30, 0.375f, 0.625f, 0, 1); OP(D3DSIO_MOV, oT(0), c_(30)); texture(0, grid); stage(0, D3DTOP_SELECTARG1, D3DTA_TEXTURE, 0));   // (1, 2)
  VS("oT0, projected", 1, 1, def(30, 0.75f, 1.25f, 0, 2); OP(D3DSIO_MOV, oT(0), c_(30)); texture(0, grid); stage(0, D3DTOP_SELECTARG1, D3DTA_TEXTURE, 0);
     tss(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_PROJECTED));                                 // by the fourth, 2: (1, 2)
  VS("color input", 1, 1, input(D3DDECLUSAGE_COLOR, 0, 7); OP(D3DSIO_MOV, oD(0), v(7)));        // a D3DCOLOR is red, green, blue, alpha: D
  row("ubyte4 input"); vs(1, 1); input(D3DDECLUSAGE_BLENDINDICES, 0, 1); OP(D3DSIO_MUL, oD(0), v(1), VC(BYTE1)); end(); draw_whole_numbers();   // by 1/255: 0.2 0.4 0.6 0.8
  row("short2 input"); vs(1, 1); input(D3DDECLUSAGE_TEXCOORD, 0, 1); def(30, 0.1f, -0.2f, 1, 0.8f); OP(D3DSIO_MUL, oD(0), v(1), c_(30)); end(); draw_whole_numbers();   // 2 -1 0 1 by it: 0.2 0.2 0 0.8
  group = "vs_2_0";
  VS("mova", 2, 0, OP(D3DSIO_MOVA, a0_x, ALL(VC(MIXED), 2)); OP(D3DSIO_MOV, oD(0), AT(VC(B)), a0));       // c[2 + b]: F
  VS("lrp", 2, 0, OP(D3DSIO_LRP, r_(0), VC(A), VC(B), VC(ONE)); OP(D3DSIO_MOV, oD(0), r(0)));             // a b + 1 - a: 0.92 0.68 0.64 1
  VS("nrm", 2, 0, def(30, 3, 0, 4, 1); OP(D3DSIO_MOV, r_(0), VC(A)); OP(D3DSIO_NRM, ONLY(r_(0), 7), c_(30)); OP(D3DSIO_MOV, oD(0), r(0)));   // 0.6 0 0.8, a's w
  VS("crs", 2, 0, OP(D3DSIO_MOV, r_(0), VC(A)); OP(D3DSIO_CRS, ONLY(r_(0), 7), VC(N), VC(B)); OP(D3DSIO_MOV, oD(0), r(0)));   // 0.16 + 0.04, -0.12 + 0.16, -0.08 - 0.24, a's w: 0.2 0.04 0 0.8
  VS("pow", 2, 0, OP(D3DSIO_POW, r_(0), ALL(VC(ANGLES), 2), ALL(VC(ANGLES), 3)); OP(D3DSIO_MOV, oD(0), r(0)));   // the root of 0.64: 0.8
  VS("sincos", 2, 0, def(30, D3DSINCOSCONST1); def(31, D3DSINCOSCONST2); OP(D3DSIO_MOV, r_(0), VC(A));
     OP(D3DSIO_SINCOS, ONLY(r_(0), 3), ALL(VC(ANGLES), 0), c_(30), c_(31)); OP(D3DSIO_MOV, oD(0), r(0)));         // the cosine 0.6, the sine 0.8, and a's z and w
  VS("rep i0", 2, 0, OP(D3DSIO_MOV, r_(0), ALL(VC(HALF), 3)); OP(D3DSIO_REP, i_(0)); OP(D3DSIO_ADD, r_(0), r(0), VC(SMALL)); OP0(D3DSIO_ENDREP); OP(D3DSIO_MOV, oD(0), r(0)));   // four times 0.2 0.1 0.15 0.05
  VS("loop i1", 2, 0, OP(D3DSIO_MOV, r_(0), ALL(VC(HALF), 3)); OP(D3DSIO_LOOP, aL, i_(1)); OP(D3DSIO_ADD, r_(0), r(0), AT(VC(L0)), aL); OP0(D3DSIO_ENDLOOP); OP(D3DSIO_MOV, oD(0), r(0)));
                                                                                               // aL from 1, twice, by 1: 0 0.4 0 0.2 and 0.2 0 0.6 0.2: 0.2 0.4 0.6 0.4
  VS("a rep in a loop", 2, 0, OP(D3DSIO_MOV, r_(0), ALL(VC(HALF), 3)); OP(D3DSIO_LOOP, aL, i_(1)); OP(D3DSIO_REP, i_(1)); OP(D3DSIO_ADD, r_(0), r(0), AT(VC(L0)), aL); OP0(D3DSIO_ENDREP); OP0(D3DSIO_ENDLOOP);
     OP(D3DSIO_MUL, oD(0), r(0), ALL(VC(HALF), 1)));   // aL is the loop's in the rep too: each of the two twice, by a half: the same 0.2 0.4 0.6 0.4
  VS("a number like a comment", 2, 0, def(30, 0.4f, 0.6f, 0, 1); code[length - 2] = 0x3E4CFFFE; OP(D3DSIO_MOV, oD(0), c_(30)));   // 0.2002, whose low half is a comment's opcode: 0.4 0.6 0.2 1
  VS("if b0", 2, 0, OP(D3DSIO_IF, b_(0)); OP(D3DSIO_MOV, r_(0), VC(A)); OP0(D3DSIO_ELSE); OP(D3DSIO_MOV, r_(0), VC(B)); OP0(D3DSIO_ENDIF); OP(D3DSIO_MOV, oD(0), r(0)));         // true: a
  VS("if b1", 2, 0, OP(D3DSIO_IF, b_(1)); OP(D3DSIO_MOV, r_(0), VC(A)); OP0(D3DSIO_ELSE); OP(D3DSIO_MOV, r_(0), VC(B)); OP0(D3DSIO_ENDIF); OP(D3DSIO_MOV, oD(0), r(0)));         // false: b
}
// A pixel shader after a vertex shader that hands everything on: v0 is D, v1 S, t0 and t1 as given; T is texture 0
static void before_pixels(const char *name) {
  row(name); vs(1, 1); input(D3DDECLUSAGE_COLOR, 0, 1); input(D3DDECLUSAGE_COLOR, 1, 2); input(D3DDECLUSAGE_TEXCOORD, 0, 3); input(D3DDECLUSAGE_TEXCOORD, 1, 4);
  OP(D3DSIO_MOV, oD(0), v(1)); OP(D3DSIO_MOV, oD(1), v(2)); OP(D3DSIO_MOV, oT(0), v(3)); OP(D3DSIO_MOV, oT(1), v(4)); end(); texture(0, plain_texture);
}
#define PS(name, major, minor, ...) do { before_pixels(name); ps(major, minor); __VA_ARGS__; end(); draw(WHOLE); } while (0)
#define COLOR0 OP(D3DSIO_DCL, 0x80000000u, TO(D3DSPR_INPUT, 0))
#define COORDS(n) OP(D3DSIO_DCL, 0x80000000u, t_(n))
#define SAMPLED(n, kind) OP(D3DSIO_DCL, 0x80000000u | (kind), TO(D3DSPR_SAMPLER, n))
static void pixel_shaders(void) {
  group = "ps_1_1";
  PS("tex, mul", 1, 1, OP(D3DSIO_TEX, t_(0)); OP(D3DSIO_MUL, r_(0), t(0), v(0)));              // T D: 0.12 0.08 0.48 0.32
  PS("v1", 1, 1, OP(D3DSIO_MOV, r_(0), v(1)));                                                 // S
  PS("lrp", 1, 1, OP(D3DSIO_TEX, t_(0)); OP(D3DSIO_LRP, r_(0), c_(C_F), t(0), v(0)));          // F T + (1 - F) D: 0.36 0.24 0.64 0.56
  PS("dp3 _bx2", 1, 1, OP(D3DSIO_TEX, t_(0)); OP(D3DSIO_DP3, r_(0) | SATURATED, t(0) | D3DSPSM_SIGN, v(0) | D3DSPSM_SIGN));   // 0.2 -0.6 0.6 by -0.6 -0.2 0.2: 0.12
  PS("_bias", 1, 1, OP(D3DSIO_TEX, t_(0)); OP(D3DSIO_ADD, r_(0), t(0) | D3DSPSM_BIAS, v(0) | D3DSPSM_BIAS));                  // T + D - 1: 0 0 0.4 0.2
  PS("1 - x", 1, 1, OP(D3DSIO_TEX, t_(0)); OP(D3DSIO_SUB, r_(0), v(0) | D3DSPSM_COMP, t(0)));  // 1 - D - T: 0.2 0.4 0 0
  PS("_x2", 1, 1, OP(D3DSIO_TEX, t_(0)); OP(D3DSIO_MUL, r_(0) | 1u << 24, t(0), v(0)));        // 0.24 0.16 0.96 0.64
  PS("_d2", 1, 1, OP(D3DSIO_TEX, t_(0)); OP(D3DSIO_MUL, r_(0) | 15u << 24, t(0), v(0)));       // 0.06 0.04 0.24 0.16
  PS("cnd, over 0.5", 1, 1, OP(D3DSIO_MOV, r_(0), v(0)); OP(D3DSIO_CND, r_(0), ALL(r(0), 3), c_(B), c_(C_F)));                // D's alpha is 0.8: b
  PS("cnd, under 0.5", 1, 1, OP(D3DSIO_MOV, r_(0), v(1)); OP(D3DSIO_CND, r_(0), ALL(r(0), 3), c_(B), c_(C_F)));               // S's 0.2: F
  PS("constants at most 1", 1, 1, OP(D3DSIO_MUL, r_(0), c_(TWO), c_(NEAR04)));                 // 1 by 0.4
  PS("texcoord", 1, 1, coordinates(1, 0.2f, 1.4f, -0.6f, 0.2f); OP(D3DSIO_TEXCOORD, t_(1)); OP(D3DSIO_MOV, r_(0), t(1)));     // between 0 and 1, and 1: 0.2 1 0 1
  PS("texkill, kept", 1, 1, coordinates(1, 0.2f, 0.4f, 0, -1); OP(D3DSIO_TEXKILL, t_(1)); OP(D3DSIO_MOV, r_(0), v(0)));       // of the first three none is below 0: D
  PS("texkill", 1, 1, coordinates(1, 0.2f, 0.4f, -0.2f, 1); OP(D3DSIO_TEXKILL, t_(1)); OP(D3DSIO_MOV, r_(0), v(0)));          // K
  group = "ps_1_4";
  PS("texcrd, phase, texld", 1, 4, texture(2, grid); coordinates(1, 0.375f, 0.625f, 0, 1); OP(D3DSIO_TEXCOORD, ONLY(r_(1), 7), t(1)); OP0(D3DSIO_PHASE); OP(D3DSIO_TEX, r_(2), r(1)); OP(D3DSIO_MOV, r_(0), r(2)));   // stage 2 at t1: (1, 2)
  PS("cmp", 1, 4, OP(D3DSIO_CMP, r_(0), c_(N), c_(A), c_(B)));                                 // a where n is not below 0, else b: 0.6 0.4 0.4 0.8
  PS("cnd", 1, 4, texture(1, plain_texture); OP(D3DSIO_TEX, r_(1), t(0)); OP(D3DSIO_CND, r_(0), r(1), c_(A), c_(B)));     // a where T is above 0.5, else b: 0.2 0.2 0.6 1
  group = "ps_2_0";
  PS("mad", 2, 0, OP(D3DSIO_MAD, r_(0), c_(A), c_(B), c_(A)); OP(D3DSIO_MOV, oC0, r(0)));      // 0.32 0.48 0.84 1
  PS("dp3", 2, 0, OP(D3DSIO_DP3, r_(0), c_(A), c_(B)); OP(D3DSIO_MOV, oC0, r(0)));             // 0.44
  PS("dp2add", 2, 0, OP(D3DSIO_DP2ADD, r_(0), c_(A), c_(B), ALL(c_(A), 2)); OP(D3DSIO_MOV, oC0, r(0)));   // 0.12 + 0.08 + 0.6
  PS("cmp", 2, 0, OP(D3DSIO_CMP, r_(0), c_(N), c_(A), c_(B)); OP(D3DSIO_MOV, oC0, r(0)));      // 0.6 0.4 0.4 0.8
  PS("frc", 2, 0, OP(D3DSIO_FRC, r_(0), c_(N)); OP(D3DSIO_MOV, oC0, r(0)));                    // -0.4 is 0.6 above -1: 0.6 0.4 0.8 0.6
  PS("abs", 2, 0, OP(D3DSIO_ABS, r_(0), c_(N)); OP(D3DSIO_MOV, oC0, r(0)));                    // 0.4 0.4 0.2 0.6
  PS("log", 2, 0, OP(D3DSIO_LOG, r_(0), ALL(c_(ANGLES), 1)); OP(D3DSIO_MOV, oC0, r(0)));       // 0.6
  PS("exp", 2, 0, def(30, -1.3219281f, 0, 0, 0); OP(D3DSIO_EXP, r_(0), ALL(c_(30), 0)); OP(D3DSIO_MOV, oC0, r(0)));   // 0.4
  PS("texld", 2, 0, texture(1, grid); coordinates(1, 0.375f, 0.625f, 0, 1); COORDS(1); SAMPLED(1, D3DSTT_2D); OP(D3DSIO_TEX, r_(0), t(1), s(1)); OP(D3DSIO_MOV, oC0, r(0)));     // (1, 2)
  PS("texldp", 2, 0, texture(1, grid); coordinates(1, 0.75f, 1.25f, 0, 2); COORDS(1); SAMPLED(1, D3DSTT_2D); OP(D3DSIO_TEX | D3DSI_TEXLD_PROJECT, r_(0), t(1), s(1)); OP(D3DSIO_MOV, oC0, r(0)));   // by 2: (1, 2)
  PS("cube", 2, 0, texture(1, cube); coordinates(1, 0.1f, -1, 0.1f, 1); COORDS(1); SAMPLED(1, D3DSTT_CUBE); OP(D3DSIO_TEX, r_(0), t(1), s(1)); OP(D3DSIO_MOV, oC0, r(0)));      // the face of -y, 3: 120 100 0
  PS("volume", 2, 0, texture(1, volume); coordinates(1, 0.5f, 0.5f, 0.875f, 1); COORDS(1); SAMPLED(1, D3DSTT_VOLUME); OP(D3DSIO_TEX, r_(0), t(1), s(1)); OP(D3DSIO_MOV, oC0, r(0)));   // slice 3: 140 100 200
  PS("texkill, kept", 2, 0, COLOR0; COORDS(1); OP(D3DSIO_TEXKILL, t_(1)); OP(D3DSIO_MOV, oC0, v(0)));     // nothing is below 0: D
  PS("texkill", 2, 0, COLOR0; OP(D3DSIO_MOV, r_(1), c_(N)); OP(D3DSIO_TEXKILL, r_(1)); OP(D3DSIO_MOV, oC0, v(0)));       // K
  PS("alpha test, kept", 2, 0, rs(D3DRS_ALPHATESTENABLE, TRUE); rs(D3DRS_ALPHAFUNC, D3DCMP_GREATEREQUAL); rs(D3DRS_ALPHAREF, 0xCC); COLOR0; OP(D3DSIO_MOV, oC0, v(0)));   // D
  PS("alpha test", 2, 0, rs(D3DRS_ALPHATESTENABLE, TRUE); rs(D3DRS_ALPHAFUNC, D3DCMP_GREATER); rs(D3DRS_ALPHAREF, 0xCC); COLOR0; OP(D3DSIO_MOV, oC0, v(0)));              // K
  row("oDepth"); rs(D3DRS_ZENABLE, TRUE); draw_in(F); vs(1, 1); end(); depth(3); rs(D3DRS_ZFUNC, D3DCMP_LESS);
  ps(2, 0); OP(D3DSIO_MOV, r_(0), c_(A)); OP(D3DSIO_MOV, oDepth, ALL(r(0), 0)); OP(D3DSIO_MOV, oC0, r(0)); end(); draw(COLORED);   // at 0.9, but it says 0.2, nearer than F's 0.6: a
  group = "ps_2_x";
  PS("if b0", 2, 1, OP(D3DSIO_IF, b_(0)); OP(D3DSIO_MOV, r_(0), c_(A)); OP0(D3DSIO_ELSE); OP(D3DSIO_MOV, r_(0), c_(B)); OP0(D3DSIO_ENDIF); OP(D3DSIO_MOV, oC0, r(0)));          // a
  PS("rep i0", 2, 1, OP(D3DSIO_MOV, r_(0), ALL(c_(HALF), 3)); OP(D3DSIO_REP, i_(0)); OP(D3DSIO_ADD, r_(0), r(0), c_(SMALL)); OP0(D3DSIO_ENDREP); OP(D3DSIO_MOV, oC0, r(0)));    // 0.8 0.4 0.6 0.2
}
// Model 3: the two stages meet by what they declare (dcl_color0 with dcl_color0), whatever the registers' numbers. The
// vertex shader writes D as a colour from o3, S from o1 and two sets of coordinates from o2 and o4, in another order than read
static void before_model3(const char *name) {
  row(name); vs(3, 0); input(D3DDECLUSAGE_COLOR, 0, 1); input(D3DDECLUSAGE_COLOR, 1, 2); input(D3DDECLUSAGE_TEXCOORD, 0, 3); input(D3DDECLUSAGE_TEXCOORD, 1, 4);
  dcl(D3DDECLUSAGE_POSITION, 0, o_(0)); dcl(D3DDECLUSAGE_COLOR, 1, o_(1)); dcl(D3DDECLUSAGE_TEXCOORD, 1, o_(2)); dcl(D3DDECLUSAGE_COLOR, 0, o_(3)); dcl(D3DDECLUSAGE_TEXCOORD, 5, o_(4));
  OP(D3DSIO_MOV, o_(1), v(2)); OP(D3DSIO_MOV, o_(2), v(4)); OP(D3DSIO_MOV, o_(3), v(1)); OP(D3DSIO_MOV, o_(4), v(3)); end();
}
#define PS3(name, ...) do { before_model3(name); ps(3, 0); __VA_ARGS__; end(); draw(WHOLE); } while (0)
#define READS(usage, index, n) dcl(D3DDECLUSAGE_##usage, index, TO(D3DSPR_INPUT, n))
static void model3(void) {
  static const float far_one[4] = {0.2f, 0.6f, 0.4f, 0.8f}, eighth[4] = {0.125f, 0.125f, 0, 0};
  group = "ps_3_0";
  PS3("color0", READS(COLOR, 0, 0); OP(D3DSIO_MOV, oC0, v(0)));                                // D
  PS3("color1 in v5", READS(COLOR, 1, 5); OP(D3DSIO_MOV, oC0, v(5)));                          // S
  PS3("texcoord1", coordinates(1, 0.2f, 0.4f, 0.8f, 0.6f); READS(TEXCOORD, 1, 2); OP(D3DSIO_MOV, oC0, v(2)));       // as it is, all four: 33 66 cc 99
  PS3("texcoord5", coordinates(0, 0.6f, 0.2f, 0.4f, 1); READS(TEXCOORD, 5, 1); OP(D3DSIO_MOV, oC0, v(1)));          // the set 0 the vertex shader sent as 5: 99 33 66 ff
  PS3("vPos", DO(SetPixelShaderConstantF(dev, 20, eighth, 1)); def(30, 0, 1, 0, 0); dcl(0, 0, ONLY(TO(D3DSPR_MISCTYPE, 0), 3)); OP(D3DSIO_MUL, r_(0), vPos & ~0xF00000u, c_(20)); OP(D3DSIO_FRC, r_(0), r(0)); OP(D3DSIO_MOV, ONLY(r_(0), 12), ALL(c_(30), 1)); OP(D3DSIO_MOV, oC0, r(0)));   // whole pixels, of the target: 3 and 2 eighths, 1, 1
  PS3("vFace, front", dcl(0, 0, TO(D3DSPR_MISCTYPE, 1)); OP(D3DSIO_CMP, r_(0), vFace, c_(A), c_(B)); OP(D3DSIO_MOV, oC0, r(0)));      // clockwise is the front, above 0: a
  PS3("vFace, back", order(1, 0, 3, 2); dcl(0, 0, TO(D3DSPR_MISCTYPE, 1)); OP(D3DSIO_CMP, r_(0), vFace, c_(A), c_(B)); OP(D3DSIO_MOV, oC0, r(0)));   // b
  PS3("texldl", texture(1, grid); coordinates(1, 0.375f, 0.625f, 0, 0); READS(TEXCOORD, 1, 0); SAMPLED(1, D3DSTT_2D); OP(D3DSIO_TEXLDL, r_(0), v(0), s(1)); OP(D3DSIO_MOV, oC0, r(0)));   // (1, 2)
  // levels of 4x4, 2x2 and 1x1 texels, each one colour: w 1 and a filter between them that takes the nearest
  PS3("texldl, level 1", texture(1, levels); DO(SetSamplerState(dev, 1, D3DSAMP_MIPFILTER, D3DTEXF_POINT)); coordinates(1, 0.375f, 0.625f, 0, 1); READS(TEXCOORD, 1, 0); SAMPLED(1, D3DSTT_2D); OP(D3DSIO_TEXLDL, r_(0), v(0), s(1)); OP(D3DSIO_MOV, oC0, r(0)));   // 66cc3399
  PS3("texldl, level 2", texture(1, levels); DO(SetSamplerState(dev, 1, D3DSAMP_MIPFILTER, D3DTEXF_POINT)); coordinates(1, 0.375f, 0.625f, 0, 2); READS(TEXCOORD, 1, 0); SAMPLED(1, D3DSTT_2D); OP(D3DSIO_TEXLDL, r_(0), v(0), s(1)); OP(D3DSIO_MOV, oC0, r(0)));   // 993366ff
  // a predicate of x < 0.5 of a (true) and of b (false), on n, whose x is below 0
  PS3("texkill, predicated", READS(COLOR, 0, 0); OP(D3DSIO_MOV, r_(1), c_(N)); OP(D3DSIO_SETP | D3DSPC_LT << 16, TO(D3DSPR_PREDICATE, 0), ALL(c_(A), 0), ALL(c_(HALF), 1)); OP(D3DSIO_TEXKILL | 1u << 28, r_(1), FROM(D3DSPR_PREDICATE, 0)); OP(D3DSIO_MOV, oC0, v(0)));   // K
  PS3("the same, false", READS(COLOR, 0, 0); OP(D3DSIO_MOV, r_(1), c_(N)); OP(D3DSIO_SETP | D3DSPC_LT << 16, TO(D3DSPR_PREDICATE, 0), ALL(c_(B), 0), ALL(c_(HALF), 1)); OP(D3DSIO_TEXKILL | 1u << 28, r_(1), FROM(D3DSPR_PREDICATE, 0)); OP(D3DSIO_MOV, oC0, v(0)));   // D
  PS3("sampler's swizzle", texture(1, grid); coordinates(1, 0.375f, 0.625f, 0, 0); READS(TEXCOORD, 1, 0); SAMPLED(1, D3DSTT_2D); OP(D3DSIO_TEX, r_(0), v(0), (s(1) & ~0xFF0000u) | 0x1B0000u); OP(D3DSIO_MOV, oC0, r(0)));   // (1, 2) as w z y x: ff c8 64 3c
  PS3("c200", DO(SetPixelShaderConstantF(dev, 200, far_one, 1)); OP(D3DSIO_MOV, oC0, c_(200)));                                                   // 33 99 66 cc
  // a sampler with no texture reads black (Wine's unbound_samplers_test, measured on Windows, for the colour; alpha 1 its drivers')
  PS3("no texture", READS(TEXCOORD, 1, 0); SAMPLED(3, D3DSTT_2D); OP(D3DSIO_TEX, r_(0), v(0), s(3)); OP(D3DSIO_MOV, oC0, r(0)));
  PS3("no cube texture", READS(TEXCOORD, 1, 0); SAMPLED(3, D3DSTT_CUBE); OP(D3DSIO_TEX, r_(0), v(0), s(3)); OP(D3DSIO_MOV, oC0, r(0)));
  PS3("fog is the shader's own", rs(D3DRS_FOGENABLE, TRUE); rs(D3DRS_FOGTABLEMODE, D3DFOG_LINEAR); rs(D3DRS_FOGCOLOR, 0xFF00FF00); READS(COLOR, 0, 0); OP(D3DSIO_MOV, oC0, v(0)));   // D: no fixed fog after a shader of model 3
}

// ---- draws: the slope, whose three corners about the pixel must each be the right one ----
static const WORD list16[6] = {0, 1, 2, 2, 1, 3};
static void format(DWORD fvf, int n) { pack(packed, fvf, corner, n); DO(SetFVF(dev, fvf)); }
static void up(const char *name, D3DPRIMITIVETYPE type, UINT triangles, const void *indices, D3DFORMAT f) {   // the vertices are in another order than the corners: 3, 1, 0, 2
  row(name); slope(); order(3, 1, 0, 2); format(COLORED, 4); DO(DrawIndexedPrimitiveUP(dev, type, 0, 4, triangles, indices, f, packed, stride));
}
// more than 64 KiB of vertices, of indices and of a fan's indices, 2 to 6 KiB a draw, that draw nothing: every index is 0
static void fill(void) {
  static float nothing[600]; static WORD zeros[3000]; DO(SetFVF(dev, COLORED));
  for (int i = 0; i < 32; i++) DO(DrawIndexedPrimitiveUP(dev, D3DPT_TRIANGLELIST, 0, 150, 1000, zeros, D3DFMT_INDEX16, nothing, 16));   // 2,400 and 6,000 bytes
  for (int i = 0; i < 16; i++) DO(DrawIndexedPrimitiveUP(dev, D3DPT_TRIANGLEFAN, 0, 150, 1000, zeros, D3DFMT_INDEX16, nothing, 16));   // 2,004 bytes of indices, a list of 6,000
}
static void point(float x, float y, float z) { corner[0].x = x; corner[0].y = y; corner[0].z = z; }
static void three(const char *a, const char *b, const char *c) {   // a square of each kind that lies in a buffer of the runtime's own
  static const WORD fan[4] = {0, 1, 3, 2}, listed[6] = {2, 1, 3, 3, 1, 0};
  row(a); slope(); draw(COLORED);                                                              // 604033ff
  up(b, D3DPT_TRIANGLELIST, 2, listed, D3DFMT_INDEX16);                                           // 604033ff
  row(c); slope(); order(1, 3, 0, 2); format(COLORED, 4); DO(DrawIndexedPrimitiveUP(dev, D3DPT_TRIANGLEFAN, 0, 4, 2, fan, D3DFMT_INDEX16, packed, stride));   // corners 1, 3, 2, 0: 604033ff
}
static void draws(void) {
  static const WORD strip16[4] = {2, 1, 3, 0}, fan16[3] = {2, 1, 3}, listed16[6] = {2, 1, 3, 3, 1, 0}; static const DWORD strip32[4] = {2, 1, 3, 0}, fan32[4] = {1, 0, 3, 2}, listed32[6] = {2, 1, 3, 3, 1, 0};
  group = "draw";
  three("first", "first indexed", "first indexed fan");
  row("list"); slope(); { Corner six[6]; for (int i = 0; i < 6; i++) six[i] = corner[list16[i]]; pack(packed, COLORED, six, 6); } DO(SetFVF(dev, COLORED)); DO(DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 2, packed, stride));
  // a fan whose second triangle has the pixel
  row("fan"); slope(); order(1, 3, 2, 0); format(COLORED, 4); DO(DrawPrimitiveUP(dev, D3DPT_TRIANGLEFAN, 2, packed, stride));
  up("list, 16-bit", D3DPT_TRIANGLELIST, 2, listed16, D3DFMT_INDEX16); up("list, 32-bit", D3DPT_TRIANGLELIST, 2, listed32, D3DFMT_INDEX32);
  up("strip, 16-bit", D3DPT_TRIANGLESTRIP, 2, strip16, D3DFMT_INDEX16); up("strip, 32-bit", D3DPT_TRIANGLESTRIP, 2, strip32, D3DFMT_INDEX32);
  up("fan of one, 16-bit", D3DPT_TRIANGLEFAN, 1, fan16, D3DFMT_INDEX16); up("fan, 32-bit", D3DPT_TRIANGLEFAN, 2, fan32, D3DFMT_INDEX32);   // (the one's list of three 16-bit indices leaves the next at no multiple of 4)

  // from buffers: 4 vertices that are the plain square in white, then 4 with the slope, in the corners' order; their indices after some that are 0
  IDirect3DVertexBuffer9 *vb; IDirect3DIndexBuffer9 *ib[2]; void *bytes;
  for (int k = 0; k < 2; k++) {   // {0 0 0}, a list, a fan
    static const DWORD all[13] = {0, 0, 0,  0, 1, 2, 2, 1, 3,  1, 3, 2, 0};
    DO(CreateIndexBuffer(dev, 13 * (k ? 4 : 2), 0, k ? D3DFMT_INDEX32 : D3DFMT_INDEX16, D3DPOOL_MANAGED, &ib[k], 0)); check(IDirect3DIndexBuffer9_Lock(ib[k], 0, 0, &bytes, 0), "Lock");
    for (int i = 0; i < 13; i++) if (k) ((DWORD *)bytes)[i] = all[i]; else ((WORD *)bytes)[i] = (WORD)all[i];
    IDirect3DIndexBuffer9_Unlock(ib[k]);
  }
  DO(CreateVertexBuffer(dev, 12 * 16, 0, COLORED, D3DPOOL_MANAGED, &vb, 0));
  row("first vertex"); check(IDirect3DVertexBuffer9_Lock(vb, 0, 0, &bytes, 0), "Lock"); EACH(c->diffuse = WHITE); pack(bytes, COLORED, corner, 4); slope(); pack((BYTE *)bytes + 64, COLORED, corner, 4);
  order(1, 3, 2, 0); pack((BYTE *)bytes + 128, COLORED, corner, 4); IDirect3DVertexBuffer9_Unlock(vb);   // and 4 in a fan's order
#define FROM_BUFFERS(offset, indices) DO(SetFVF(dev, COLORED)); DO(SetStreamSource(dev, 0, vb, offset, 16)); DO(SetIndices(dev, indices))
  FROM_BUFFERS(0, 0); DO(DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, 4, 2));
  row("fan, first vertex"); FROM_BUFFERS(0, 0); DO(DrawPrimitive(dev, D3DPT_TRIANGLEFAN, 8, 2));
  row("stream offset"); FROM_BUFFERS(64, 0); DO(DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, 0, 2));
  row("base vertex, first index"); FROM_BUFFERS(0, ib[0]); DO(DrawIndexedPrimitive(dev, D3DPT_TRIANGLELIST, 4, 0, 4, 3, 2));
  row("the same, 32-bit"); FROM_BUFFERS(0, ib[1]); DO(DrawIndexedPrimitive(dev, D3DPT_TRIANGLELIST, 4, 0, 4, 3, 2));
  row("fan, base, first"); FROM_BUFFERS(0, ib[0]); DO(DrawIndexedPrimitive(dev, D3DPT_TRIANGLEFAN, 4, 0, 4, 9, 2));
  row("fan, the same, 32-bit"); FROM_BUFFERS(0, ib[1]); DO(DrawIndexedPrimitive(dev, D3DPT_TRIANGLEFAN, 4, 0, 4, 9, 2));

  // points ("Point Sprites") and lines, D
  row("point"); rsf(D3DRS_POINTSIZE, 8); point(0, 0, 2); format(COLORED, 1); DO(DrawPrimitiveUP(dev, D3DPT_POINTLIST, 1, packed, stride));                                  // 8 pixels about the middle
  row("vertex's point size"); point(0, 0.25f, 2); corner[0].size = 3; format(D3DFVF_XYZ | D3DFVF_PSIZE | D3DFVF_DIFFUSE, 1); DO(DrawPrimitiveUP(dev, D3DPT_POINTLIST, 1, packed, stride));   // 3 about (4, 3), from 2.5 and 1.5
  row("point scale"); rs(D3DRS_POINTSCALEENABLE, TRUE); rsf(D3DRS_POINTSCALE_A, 0); rsf(D3DRS_POINTSCALE_C, 1); rsf(D3DRS_POINTSIZE, 3); format(COLORED, 1);
  DO(DrawPrimitiveUP(dev, D3DPT_POINTLIST, 1, packed, stride));                                // the viewport's 8 by 3 by the root of 1 / 3^2: 8 about its corner (0, 0): up to 4
  // 8 about (2.5, 3.5): the pixel is 4.5 / 8 of the way across and 2.5 / 8 down: texel (2, 1)
  mapped("point sprite"); rs(D3DRS_POINTSPRITEENABLE, TRUE); rsf(D3DRS_POINTSIZE, 8); point(-0.75f, 0.125f, 2); format(MAPPED, 1); DO(DrawPrimitiveUP(dev, D3DPT_POINTLIST, 1, packed, stride));
  row("line list"); point(-2, 0.5f, 2); corner[1].y = 0.5f; format(COLORED, 2); DO(DrawPrimitiveUP(dev, D3DPT_LINELIST, 1, packed, stride));                                 // along the pixel's row, 2
  row("line strip"); point(1.5f, -1, 2); corner[1].x = 1.5f; corner[1].y = 0.5f; corner[2].x = -2; corner[2].y = 0.5f; format(COLORED, 3); DO(DrawPrimitiveUP(dev, D3DPT_LINESTRIP, 2, packed, stride));   // its second line does

  // The runtime's own buffers for such vertices and indices begin again when they are full, while the frame's draws so far still read them
  three("before", "before, indexed", "before, indexed fan"); fill(); three("after", "after, indexed", "after, indexed fan");
}

// A depth buffer smaller than its target (Super Meat Boy's first frames): what is drawn then has no depth test, and the
// buffer's clear is done when it is first used with a target it covers. Not a square: targets of their own, a pixel of each
static DWORD drawn_at(float z, IDirect3DSurface9 *target, UINT side) {
  IDirect3DSurface9 *copy; D3DLOCKED_RECT lr; for (int i = 0; i < 4; i++) { Corner c = {i & 1 ? 2 : -2, i & 2 ? -1 : 1, z, 1, {0, 0, -1}, 1, D, S, {{0}}}; corner[i] = c; }
  draw(COLORED); DO(CreateOffscreenPlainSurface(dev, side, side, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &copy, 0)); DO(GetRenderTargetData(dev, target, copy));
  check(IDirect3DSurface9_LockRect(copy, &lr, 0, D3DLOCK_READONLY), "LockRect"); DWORD c = *(const DWORD *)((const BYTE *)lr.pBits + side / 2 * lr.Pitch + side / 2 * 4); IDirect3DSurface9_UnlockRect(copy); IDirect3DSurface9_Release(copy);
  return c << 8 | c >> 24;
}
static void small_depth(void) {
  IDirect3DSurface9 *wide, *same, *depth; check(IDirect3DStateBlock9_Apply(plain), "Apply");
  DO(CreateRenderTarget(dev, 16, 16, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &wide, 0)); DO(CreateRenderTarget(dev, 8, 8, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &same, 0));
  DO(CreateDepthStencilSurface(dev, 8, 8, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, TRUE, &depth, 0));
  DO(SetRenderTarget(dev, 0, wide)); DO(SetDepthStencilSurface(dev, depth)); DO(Clear(dev, 0, 0, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, K, 0.5f, 0)); rs(D3DRS_ZENABLE, TRUE); rs(D3DRS_ZWRITEENABLE, FALSE); rs(D3DRS_ZFUNC, D3DCMP_LESS);
  DWORD a = drawn_at(2, wide, 16);   // at 0.6, behind the 0.5: D all the same
  DO(SetRenderTarget(dev, 0, same)); DO(Clear(dev, 0, 0, D3DCLEAR_TARGET, K, 1, 0));
  DWORD b = drawn_at(2, same, 8), c = drawn_at(1, same, 8);   // the buffer holds 0.5: at 0.6 K, at 0.3 D
  sprintf(line, "d3d9pixels: a depth buffer smaller than its target: behind its depth %08lx; with a target of its size, behind %08lx, before %08lx\n", (unsigned long)a, (unsigned long)b, (unsigned long)c); out(line);
}

static LRESULT CALLBACK window_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) { return DefWindowProcA(w, m, wp, lp); }
void start(void) {   // (the entry point: build.sh)
  WNDCLASSA wc = {0}; wc.lpfnWndProc = window_proc; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "d3d9pixels"; RegisterClassA(&wc);
  HWND hwnd = CreateWindowExA(0, "d3d9pixels", "d3d9pixels", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 320, 240, 0, 0, wc.hInstance, 0);
  IDirect3D9 *d3d = Direct3DCreate9(D3D_SDK_VERSION); if (!hwnd || !d3d) { out("d3d9pixels: no window, or no Direct3D 9\n"); ExitProcess(1); }
  D3DPRESENT_PARAMETERS pp = {0}; pp.BackBufferWidth = 64; pp.BackBufferHeight = 64; pp.BackBufferFormat = D3DFMT_X8R8G8B8; pp.BackBufferCount = 1; pp.SwapEffect = D3DSWAPEFFECT_DISCARD; pp.hDeviceWindow = hwnd; pp.Windowed = TRUE;
  check(IDirect3D9_CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, D3DCREATE_SOFTWARE_VERTEXPROCESSING, &pp, &dev), "CreateDevice");
  IDirect3DSurface9 *target, *buffer, *copy;
  DO(CreateRenderTarget(dev, SIDE * ACROSS, SIDE * DOWN, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &target, 0)); DO(CreateDepthStencilSurface(dev, SIDE * ACROSS, SIDE * DOWN, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, TRUE, &buffer, 0));
  DO(SetRenderTarget(dev, 0, target)); DO(SetDepthStencilSurface(dev, buffer)); DO(Clear(dev, 0, 0, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, K, 1, 0));
  textures();

  // the state every row starts from: the vertex's colour, no lighting, no culling, no depth test, an affine projection
  rs(D3DRS_LIGHTING, FALSE); rs(D3DRS_CULLMODE, D3DCULL_NONE); rs(D3DRS_ZENABLE, FALSE); rs(D3DRS_TEXTUREFACTOR, F); flat_projection();
  rs(D3DRS_COLORVERTEX, FALSE); rs(D3DRS_DIFFUSEMATERIALSOURCE, D3DMCS_MATERIAL); rs(D3DRS_SPECULARMATERIALSOURCE, D3DMCS_MATERIAL);   // (the other two are the material's by default)
  rs(D3DRS_LOCALVIEWER, FALSE);
  stage(0, D3DTOP_SELECTARG1, D3DTA_DIFFUSE, D3DTA_DIFFUSE); for (DWORD i = 0; i < 2; i++) DO(LightEnable(dev, i, FALSE));
  static const int numbers[2][4] = {{4, 0, 0, 0}, {2, 1, 1, 0}}; static const BOOL truths[2] = {TRUE, FALSE};
  DO(SetVertexShaderConstantF(dev, 10, constants[0], CONSTANTS)); DO(SetVertexShaderConstantI(dev, 0, numbers[0], 2)); DO(SetVertexShaderConstantB(dev, 0, truths, 2));
  DO(SetPixelShaderConstantF(dev, 0, constants[0], CONSTANTS)); DO(SetPixelShaderConstantI(dev, 0, numbers[0], 2)); DO(SetPixelShaderConstantB(dev, 0, truths, 2));
  DO(CreateStateBlock(dev, D3DSBT_ALL, &plain));

  DO(BeginScene(dev)); fog(); stages(); lights(); transforms(); outputs(); vertex_shaders(); pixel_shaders(); model3(); draws(); DO(EndScene(dev));
  DO(CreateOffscreenPlainSurface(dev, SIDE * ACROSS, SIDE * DOWN, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &copy, 0)); DO(GetRenderTargetData(dev, target, copy));
  D3DLOCKED_RECT lr; check(IDirect3DSurface9_LockRect(copy, &lr, 0, D3DLOCK_READONLY), "LockRect");
  for (int i = 0, on = 0; i < count; i++) {   // a line for up to six rows of a group
    DWORD c = *(const DWORD *)((const BYTE *)lr.pBits + (SIDE * (i / ACROSS) + 2) * lr.Pitch + 4 * (SIDE * (i % ACROSS) + 3)); int last = i + 1 == count || rows[i + 1].group != rows[i].group || on == 5;
    if (!on) { sprintf(line, "d3d9pixels: %s: ", rows[i].group); out(line); }
    sprintf(line, "%s %06lx%02lx%s", rows[i].name, (unsigned long)(c & 0xFFFFFF), (unsigned long)(c >> 24), last ? "\n" : "; "); out(line); on = last ? 0 : on + 1;
  }
  small_depth(); DO(Present(dev, 0, 0, 0, 0)); sprintf(line, "d3d9pixels: %d squares\n", count); out(line); ExitProcess(0);
}
