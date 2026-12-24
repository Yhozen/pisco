// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-views/views.c: textures seen through views, in Direct3D 11. A Windows program of our own that writes
// its shaders itself (../d3d11-many/sm4.h): no shader compiler, no game file.
//   - a pixel shader writes a texture through an unordered access view (RWTexture2D<float4>), in formats the shader
//     does not name: the view has them. Each draw covers a target of 16 x 4 pixels, and writes the texture's 64 texels.
//     The same shader reads a constant buffer, and another texture through a filter
//   - a compute shader writes 32-bit integers through an R32_UINT view of a texture of another format of 4 bytes: the
//     texture has their bits. And it adds to texels at once (InterlockedAdd), of an R32_UINT texture's second level, one
//     slice of an array, and of an R16G16_TYPELESS texture
//   - a shader writes integers where the view bound has floats, floats where it has integers, unsigned ones where it has
//     signed ones: the texture has their bits. Also of a constant whose bits are no number, and read and stored again.
//     And that pixel shader draws its floats into targets of integers
//   - a typeless texture written as R32_UINT is read through views of its other formats, by loads and through a linear
//     filter; again when a shader has written it in another way; and a depth buffer's stencil is read
//   - a typeless block-compressed texture (BC1, BC2, BC3, BC7) is read through its UNORM view and its UNORM_SRGB one
//   - a volume of blocks (BC1, two slices) is read
//   - a depth buffer's levels are drawn, each from the one above it (R24_UNORM_X8_TYPELESS), and all read through one
//     view; again after a draw and a clear of the stencil alone, and after a clear of one level; and the layers of an
//     array. The host counts the copies it makes for that: one for each level and layer written since
//   - compute shaders read a constant buffer at another place from dispatch to dispatch: one gathers the texels of an
//     R32_UINT texture through a sampler that filters (Direct3D takes any sampler for a gather), one adds the constant to
//     a buffer's words and writes them into another buffer
//   - textures of floats are compared as depths, each written between two comparisons: from the CPU, by copies, clears, a
//     draw, a compute shader, a resolve, and as levels made from the first. (The host compares a copy: it has to see
//     each kind of write.) Then they are let go of, and the host's copies of them with them
//   - a shader declares a cube, an array of cubes, a volume or integers where a view of something else is bound (a slot
//     left as another pass set it): it reads zeros, or the cube where the texture has one, and the draws around it stay
// The textures are read back and compared with what this program works out by itself. A line a format (" gpu ": Node's
// null back end runs no shader).
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../d3d11-many/sm4.h"

typedef unsigned u32;
enum { W = 16, H = 4 };
static void check(HRESULT hr, const char *what) {
  if (FAILED(hr)) { printf("views: %s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
}
static ID3D11Device *dev; static ID3D11DeviceContext *ctx;

// ---- the shaders ----
enum { T_UAV = 30, OP_FTOI = 27, DCL_UAV_TYPED = 156, OP_STORE_UAV = 164,
       T_THREAD = 32, OP_IADD = 30, OP_LD = 45, OP_UTOF = 86, OP_IMAD = 35, DCL_GLOBAL = 106, DCL_GROUP = 155, OP_AND = 1, OP_LD_UAV = 163, OP_ATOMIC_IADD = 173, OP_USHR = 85, OP_SAMPLE_C_LZ = 71,
       OP_GATHER4 = 109, DCL_UAV_RAW = 157, DCL_RAW = 161, OP_LD_RAW = 165, OP_STORE_RAW = 166 };
static const Sig vs_in[] = {{"POSITION", 0, 0, 0, 15, 15}}, vs_out[] = {{"SV_Position", 0, 1, 0, 15, 15}};
static const Sig ps_in[] = {{"SV_Position", 0, 1, 0, 15, 3}}, ps_out[] = {{"SV_Target", 0, 0, 0, 15, 15}};
static ID3D11VertexShader *vertex_shader(void) {
  static unsigned char code[2048]; Sm4 s; ID3D11VertexShader *v; ID3D11InputLayout *l;
  memset(&s, 0, sizeof s); sm4_begin(&s, 1); sm4_dcl_input(&s, 0, 15); sm4_dcl_position(&s, 0);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 0, 15); sm4_src(&s, T_IN, 0, XYZW);
  sm4_op(&s, OP_RET); sm4_end(&s);
  unsigned n = dxbc_build(code, vs_in, 1, vs_out, 1, &s);
  check(ID3D11Device_CreateVertexShader(dev, code, n, 0, &v), "CreateVertexShader");
  D3D11_INPUT_ELEMENT_DESC e = {"POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0};
  check(ID3D11Device_CreateInputLayout(dev, &e, 1, code, n, &l), "CreateInputLayout"); ID3D11DeviceContext_IASetInputLayout(ctx, l);
  return v;
}
// u1[pixel] = the pixel's place * (1/16, 1/4) - (1/32, 1/8), then 1/2 and 1; the target gets t0's middle through s0,
// a filter, times cb0[0] (version 5.0)
static ID3D11PixelShader *pixel_shader(void) {
  static unsigned char code[2048]; Sm4 s; ID3D11PixelShader *p;
  memset(&s, 0, sizeof s); sm4_begin(&s, 0); s.w[0] = 0x50;
  sm4_dcl_cb(&s, 0, 1); sm4_dcl_sampler(&s, 0); sm4_dcl_texture2d(&s, 0);
  sm4_op(&s, DCL_UAV_TYPED | 3 << 11); sm4_reg(&s, T_UAV, 1); sm4_word(&s, 0x5555);
  sm4_op(&s, DCL_INPUT_PS_SIV | 4 << 11); sm4_dst(&s, T_IN, 0, 3); sm4_word(&s, 1);
  sm4_dcl_output(&s, 0, 15); sm4_dcl_temps(&s, 2);
  sm4_op(&s, OP_FTOI); sm4_dst(&s, T_TEMP, 0, 15); sm4_src(&s, T_IN, 0, SWZ(0, 1, 1, 1));
  sm4_op(&s, OP_MAD); sm4_dst(&s, T_TEMP, 1, 15); sm4_src(&s, T_IN, 0, SWZ(0, 1, 1, 1)); sm4_imm4(&s, 0.0625f, 0.25f, 0, 0); sm4_imm4(&s, -0.03125f, -0.125f, 0.5f, 1);
  sm4_op(&s, OP_STORE_UAV); sm4_dst(&s, T_UAV, 1, 15); sm4_src(&s, T_TEMP, 0, XYZW); sm4_src(&s, T_TEMP, 1, XYZW);
  sm4_op(&s, OP_SAMPLE); sm4_dst(&s, T_TEMP, 0, 15); sm4_imm4(&s, 0.5f, 0.5f, 0, 0); sm4_src(&s, T_TEXTURE, 0, XYZW); sm4_reg(&s, T_SAMPLER, 0);
  sm4_op(&s, OP_MUL); sm4_dst(&s, T_OUT, 0, 15); sm4_src(&s, T_TEMP, 0, XYZW); sm4_cb(&s, 0, 0, XYZW);
  sm4_op(&s, OP_RET); sm4_end(&s);
  unsigned n = dxbc_build(code, ps_in, 1, ps_out, 1, &s);
  check(ID3D11Device_CreatePixelShader(dev, code, n, 0, &p), "CreatePixelShader");
  return p;
}

// Compute shaders on RWTexture2D<uint> u0 (or an RWTexture2DArray<uint>), a thread a texel, 16 x 4 (version 5.0):
// 's': u0[xy] = value(x, y); 'r': u0[xy] = u0[xy] + 1; 'a': InterlockedAdd(u0[xy], value(x, y)), and the same to a texel
// outside the texture, which changes none; 'n': u0[xy] = 0xffffffff, a constant (as a float, no number); 'e': u0[xy] = 0xffff0000 or 0x0000ffff by turns. value: a texel's number * 0x00c30105 + 0x00c00080
// (each half a positive number as a 16-bit float)
static void imm(Sm4 *s, u32 v) { sm4_word(s, 0x4001); sm4_word(s, v); }
static u32 value(u32 x, u32 y) { return (y * W + x) * 0x00c30105u + 0x00c00080u; }
static ID3D11ComputeShader *compute_shader(char what, int array) {
  static unsigned char code[2048]; Sm4 s; ID3D11ComputeShader *cs; const u32 dim = array ? 8 : 3;
  memset(&s, 0, sizeof s); sm4_begin(&s, 0); s.w[0] = 0x00050050;
  sm4_op(&s, DCL_GLOBAL | 1 << 11);
  sm4_op(&s, DCL_UAV_TYPED | dim << 11); sm4_reg(&s, T_UAV, 0); sm4_word(&s, 0x4444);
  sm4_op(&s, DCL_INPUT); sm4_word(&s, 0x00020032);   // vThreadID.xy
  sm4_dcl_temps(&s, 2);
  sm4_op(&s, DCL_GROUP); sm4_word(&s, W); sm4_word(&s, H); sm4_word(&s, 1);
  // r0.xyzw = the texel's place (x, y, 0, 0); r1.x = its value
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_TEMP, 0, 15); sm4_imm4(&s, 0, 0, 0, 0);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_TEMP, 0, 3); sm4_word(&s, 0x00020046);
  sm4_op(&s, OP_IMAD); sm4_dst(&s, T_TEMP, 1, 1); sm4_one(&s, T_TEMP, 0, 1); imm(&s, W); sm4_one(&s, T_TEMP, 0, 0);
  sm4_op(&s, OP_IMAD); sm4_dst(&s, T_TEMP, 1, 1); sm4_one(&s, T_TEMP, 1, 0); imm(&s, 0x00c30105u); imm(&s, 0x00c00080u);
  if (what == 'e') {   // (x & 1) * 0xfffe0001 + 0x0000ffff
    sm4_op(&s, OP_AND); sm4_dst(&s, T_TEMP, 1, 1); sm4_one(&s, T_TEMP, 0, 0); imm(&s, 1);
    sm4_op(&s, OP_IMAD); sm4_dst(&s, T_TEMP, 1, 1); sm4_one(&s, T_TEMP, 1, 0); imm(&s, 0xfffe0001u); imm(&s, 0x0000ffffu);
  }
  if (what == 'a') {
    sm4_op(&s, OP_ATOMIC_IADD); sm4_reg(&s, T_UAV, 0); sm4_src(&s, T_TEMP, 0, XYZW); sm4_one(&s, T_TEMP, 1, 0);
    sm4_op(&s, OP_IADD); sm4_dst(&s, T_TEMP, 0, 1); sm4_one(&s, T_TEMP, 0, 0); imm(&s, W);
    sm4_op(&s, OP_ATOMIC_IADD); sm4_reg(&s, T_UAV, 0); sm4_src(&s, T_TEMP, 0, XYZW); sm4_one(&s, T_TEMP, 1, 0);
  } else {
    if (what == 'r') {
      sm4_op(&s, OP_LD_UAV); sm4_dst(&s, T_TEMP, 1, 1); sm4_src(&s, T_TEMP, 0, XYZW); sm4_src(&s, T_UAV, 0, XYZW);
      sm4_op(&s, OP_IADD); sm4_dst(&s, T_TEMP, 1, 1); sm4_one(&s, T_TEMP, 1, 0); imm(&s, 1);
    }
    sm4_op(&s, OP_STORE_UAV); sm4_dst(&s, T_UAV, 0, 15); sm4_src(&s, T_TEMP, 0, XYZW);
    if (what == 'n') { sm4_word(&s, 0x4002); for (int k = 0; k < 4; k++) sm4_word(&s, 0xffffffffu); } else sm4_src(&s, T_TEMP, 1, SWZ(0, 0, 0, 0));
  }
  sm4_op(&s, OP_RET); sm4_end(&s);
  unsigned n = dxbc_build(code, 0, 0, 0, 0, &s);
  check(ID3D11Device_CreateComputeShader(dev, code, n, 0, &cs), "CreateComputeShader");
  return cs;
}
// a thread a texel, 16 x 4: u0[xy] = t0's texel at xy (loaded), or t0 through s0 half a texel to the right of its middle:
// the mean of two texels with a linear filter. kind: 'f' (float4) or 'u' (uint4), of t0 and u0. 'w': no t0,
// u0[xy] = (x / 16, y / 4, 1/2, 1)
static ID3D11ComputeShader *view_shader(char kind, int filtered) {
  static unsigned char code[2048]; Sm4 s; ID3D11ComputeShader *cs; const u32 type = kind == 'u' ? 0x4444 : 0x5555;
  memset(&s, 0, sizeof s); sm4_begin(&s, 0); s.w[0] = 0x00050050;
  sm4_op(&s, DCL_GLOBAL | 1 << 11);
  if (filtered) sm4_dcl_sampler(&s, 0);
  if (kind != 'w') { sm4_op(&s, DCL_TEXTURE | 3 << 11); sm4_reg(&s, T_TEXTURE, 0); sm4_word(&s, type); }
  sm4_op(&s, DCL_UAV_TYPED | 3 << 11); sm4_reg(&s, T_UAV, 0); sm4_word(&s, type);
  sm4_op(&s, DCL_INPUT); sm4_word(&s, 0x00020032);
  sm4_dcl_temps(&s, 3);
  sm4_op(&s, DCL_GROUP); sm4_word(&s, W); sm4_word(&s, H); sm4_word(&s, 1);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_TEMP, 0, 15); sm4_imm4(&s, 0, 0, 0, 0);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_TEMP, 0, 3); sm4_word(&s, 0x00020046);
  if (filtered || kind == 'w') {
    const float at = kind == 'w' ? 0 : 1;
    sm4_op(&s, OP_UTOF); sm4_dst(&s, T_TEMP, 2, 15); sm4_src(&s, T_TEMP, 0, XYZW);
    sm4_op(&s, OP_MAD); sm4_dst(&s, T_TEMP, 1, 15); sm4_src(&s, T_TEMP, 2, XYZW); sm4_imm4(&s, 0.0625f, 0.25f, 0, 0); sm4_imm4(&s, 0.0625f * at, 0.125f * at, 0.5f, 1);
    if (filtered) { sm4_op(&s, OP_SAMPLE_L); sm4_dst(&s, T_TEMP, 1, 15); sm4_src(&s, T_TEMP, 1, XYZW); sm4_src(&s, T_TEXTURE, 0, XYZW); sm4_reg(&s, T_SAMPLER, 0); sm4_imm1(&s, 0); }
  } else { sm4_op(&s, OP_LD); sm4_dst(&s, T_TEMP, 1, 15); sm4_src(&s, T_TEMP, 0, XYZW); sm4_src(&s, T_TEXTURE, 0, XYZW); }
  sm4_op(&s, OP_STORE_UAV); sm4_dst(&s, T_UAV, 0, 15); sm4_src(&s, T_TEMP, 0, XYZW); sm4_src(&s, T_TEMP, 1, XYZW);
  sm4_op(&s, OP_RET); sm4_end(&s);
  unsigned n = dxbc_build(code, 0, 0, 0, 0, &s);
  check(ID3D11Device_CreateComputeShader(dev, code, n, 0, &cs), "CreateComputeShader");
  return cs;
}
static void dispatch(ID3D11ComputeShader *cs, ID3D11UnorderedAccessView *uav) {
  ID3D11UnorderedAccessView *none = 0;
  ID3D11DeviceContext_CSSetShader(ctx, cs, 0, 0); ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 1, &uav, 0);
  ID3D11DeviceContext_Dispatch(ctx, 1, 1, 1);
  ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 1, &none, 0);
}

static ID3D11Texture2D *texture(DXGI_FORMAT format, D3D11_USAGE usage, UINT bind) {
  D3D11_TEXTURE2D_DESC d = {W, H, 1, 1, format, {1, 0}, usage, bind, usage == D3D11_USAGE_STAGING ? D3D11_CPU_ACCESS_READ : 0, 0}; ID3D11Texture2D *t;
  check(ID3D11Device_CreateTexture2D(dev, &d, 0, &t), "CreateTexture2D"); return t;
}
// a texture's rows, one after another
static void read_back(ID3D11Texture2D *t, DXGI_FORMAT format, u32 texel, unsigned char *to) {
  ID3D11Texture2D *back = texture(format, D3D11_USAGE_STAGING, 0); D3D11_MAPPED_SUBRESOURCE m;
  ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)back, (ID3D11Resource *)t);
  check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)back, 0, D3D11_MAP_READ, 0, &m), "Map");
  for (u32 y = 0; y < H; y++) memcpy(to + y * W * texel, (char *)m.pData + y * m.RowPitch, W * texel);
  ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)back, 0); ID3D11Texture2D_Release(back);
}

// ---- the formats written: a float of 16 bits, and the texel of a format as floats ----
static float half(u32 v) { int e = (int)(v >> 10) & 31; float x = (float)(v & 1023) / 1024; return e ? ldexpf(1 + x, e - 15) : ldexpf(x, -14); }
static const struct { const char *name; DXGI_FORMAT format; u32 texel; } written[] = {
  {"R16G16B16A16_FLOAT", DXGI_FORMAT_R16G16B16A16_FLOAT, 8}, {"R32G32B32A32_FLOAT", DXGI_FORMAT_R32G32B32A32_FLOAT, 16}, {"R8G8B8A8_UNORM", DXGI_FORMAT_R8G8B8A8_UNORM, 4},
  {"R32_FLOAT", DXGI_FORMAT_R32_FLOAT, 4}, {"R10G10B10A2_UNORM", DXGI_FORMAT_R10G10B10A2_UNORM, 4},
};
static int texel_of(DXGI_FORMAT f, const unsigned char *p, float out[4]) {   // how many components it has
  u32 w; unsigned short h[4]; memcpy(&w, p, 4);
  switch (f) {
    case DXGI_FORMAT_R16G16B16A16_FLOAT: memcpy(h, p, 8); for (int k = 0; k < 4; k++) out[k] = half(h[k]); return 4;
    case DXGI_FORMAT_R32G32B32A32_FLOAT: memcpy(out, p, 16); return 4;
    case DXGI_FORMAT_R32_FLOAT: memcpy(out, p, 4); return 1;
    case DXGI_FORMAT_R10G10B10A2_UNORM: for (int k = 0; k < 3; k++) out[k] = (float)(w >> 10 * k & 1023) / 1023; out[3] = (float)(w >> 30) / 3; return 4;
    default: for (int k = 0; k < 4; k++) out[k] = (float)p[k] / 255; return 4;
  }
}

// ---- textures read through views ----
// a word's four components as a view of its format gives them to a shader: floats, or integers as they are
static float unorm(u32 v, int bits) { return (float)((double)v / (double)((1u << bits) - 1)); }
static void seen(DXGI_FORMAT f, u32 w, u32 out[4]) {
  float c[4] = {0, 0, 0, 1}; u32 i[4] = {0, 0, 0, 1}; int whole = 0;
  switch (f) {
    case DXGI_FORMAT_R16G16_UNORM: c[0] = unorm(w & 0xffff, 16); c[1] = unorm(w >> 16, 16); break;
    case DXGI_FORMAT_R16G16_FLOAT: c[0] = half(w & 0xffff); c[1] = half(w >> 16); break;
    case DXGI_FORMAT_R8G8B8A8_UNORM: for (int k = 0; k < 4; k++) c[k] = unorm(w >> 8 * k & 255, 8); break;
    case DXGI_FORMAT_R10G10B10A2_UNORM: for (int k = 0; k < 3; k++) c[k] = unorm(w >> 10 * k & 1023, 10); c[3] = unorm(w >> 30, 2); break;
    case DXGI_FORMAT_R32_FLOAT: memcpy(c, &w, 4); break;
    case DXGI_FORMAT_R16G16_UINT: i[0] = w & 0xffff; i[1] = w >> 16; whole = 1; break;
    case DXGI_FORMAT_R8G8B8A8_UINT: for (int k = 0; k < 4; k++) i[k] = w >> 8 * k & 255; whole = 1; break;
    case DXGI_FORMAT_R10G10B10A2_UINT: for (int k = 0; k < 3; k++) i[k] = w >> 10 * k & 1023; i[3] = w >> 30; whole = 1; break;
    default: i[0] = w; whole = 1;   // R32_UINT
  }
  memcpy(out, whole ? (void *)i : (void *)c, 16);
}
// a thread a texel: u0[xy] = t0 through s0 at one place of its first level (for an array its last number is the cube).
// dim: what the shader declares, of the bytecode's (3 2D, 5 3D, 6 cube, 10 cubes); type: of its numbers, 'f' or 'u' (a load)
static ID3D11ComputeShader *shape_shader(u32 dim, char type, float x, float y, float z, float cube) {
  static unsigned char code[2048]; Sm4 s; ID3D11ComputeShader *cs;
  memset(&s, 0, sizeof s); sm4_begin(&s, 0); s.w[0] = 0x00050050;
  sm4_op(&s, DCL_GLOBAL | 1 << 11);
  if (type == 'f') sm4_dcl_sampler(&s, 0);
  sm4_op(&s, DCL_TEXTURE | dim << 11); sm4_reg(&s, T_TEXTURE, 0); sm4_word(&s, type == 'u' ? 0x4444 : 0x5555);
  sm4_op(&s, DCL_UAV_TYPED | 3 << 11); sm4_reg(&s, T_UAV, 0); sm4_word(&s, 0x5555);
  sm4_op(&s, DCL_INPUT); sm4_word(&s, 0x00020032);
  sm4_dcl_temps(&s, 2);
  sm4_op(&s, DCL_GROUP); sm4_word(&s, W); sm4_word(&s, H); sm4_word(&s, 1);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_TEMP, 0, 15); sm4_imm4(&s, 0, 0, 0, 0);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_TEMP, 0, 3); sm4_word(&s, 0x00020046);
  if (type == 'u') { sm4_op(&s, OP_LD); sm4_dst(&s, T_TEMP, 1, 15); sm4_imm4(&s, 0, 0, 0, 0); sm4_src(&s, T_TEXTURE, 0, XYZW); }
  else { sm4_op(&s, OP_SAMPLE_L); sm4_dst(&s, T_TEMP, 1, 15); sm4_imm4(&s, x, y, z, cube); sm4_src(&s, T_TEXTURE, 0, XYZW); sm4_reg(&s, T_SAMPLER, 0); sm4_imm1(&s, 0); }
  sm4_op(&s, OP_STORE_UAV); sm4_dst(&s, T_UAV, 0, 15); sm4_src(&s, T_TEMP, 0, XYZW); sm4_src(&s, T_TEMP, 1, XYZW);
  sm4_op(&s, OP_RET); sm4_end(&s);
  unsigned n = dxbc_build(code, 0, 0, 0, 0, &s);
  check(ID3D11Device_CreateComputeShader(dev, code, n, 0, &cs), "CreateComputeShader");
  return cs;
}
static void shapes(void) {
  // two cubes of 4 x 4, each layer one colour: 10, 20 .. 120 of 255; and a texture of one layer, all 200
  enum { SIDE = 4, LAYERS = 12, CASES = 9 }; static unsigned char texels[LAYERS][SIDE * SIDE * 4], one[W * H * 4]; D3D11_SUBRESOURCE_DATA data[LAYERS], flat = {one, W * 4, 0};
  for (int l = 0; l < LAYERS; l++) { memset(texels[l], 10 * (l + 1), sizeof texels[l]); data[l] = (D3D11_SUBRESOURCE_DATA){texels[l], SIDE * 4, 0}; }
  memset(one, 200, sizeof one);
  D3D11_TEXTURE2D_DESC cd = {SIDE, SIDE, 1, LAYERS, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, D3D11_RESOURCE_MISC_TEXTURECUBE}, od = {W, H, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0};
  ID3D11Texture2D *cubes, *plain, *out[CASES]; ID3D11UnorderedAccessView *uav[CASES];
  check(ID3D11Device_CreateTexture2D(dev, &cd, data, &cubes), "CreateTexture2D"); check(ID3D11Device_CreateTexture2D(dev, &od, &flat, &plain), "CreateTexture2D");
  // what is bound (0 the plain texture, else the cubes through a view of that dimension, first layer, cubes), what the shader declares, where it reads, and what it gets
  static const struct { const char *what; u32 view, first, count, declared; char type; float x, y, z, cube; int want; } cases[CASES] = {
    {"a 2D texture as one", 0, 0, 0, 3, 'f', 0.5f, 0.5f, 0, 0, 200},
    {"a 2D texture as a cube", 0, 0, 0, 6, 'f', 0, 1, 0, 0, 0},
    {"a 2D texture as an array of cubes", 0, 0, 0, 10, 'f', 0, 1, 0, 0, 0},
    {"a 2D texture as a volume", 0, 0, 0, 5, 'f', 0.5f, 0.5f, 0.5f, 0, 0},
    {"a texture of floats as one of integers", 0, 0, 0, 3, 'u', 0, 0, 0, 0, 0},
    {"a cube as an array of cubes", D3D11_SRV_DIMENSION_TEXTURECUBE, 0, 1, 10, 'f', 0, 1, 0, 0, 30},
    {"a cube's first layer as an array of cubes", D3D11_SRV_DIMENSION_TEXTURE2D, 0, 1, 10, 'f', 0, 0, -1, 0, 60},
    {"the cubes from layer 6 on", D3D11_SRV_DIMENSION_TEXTURECUBEARRAY, 6, 0xFFFFFFFFu, 10, 'f', 1, 0, 0, 0, 70},
    {"the second of two cubes", D3D11_SRV_DIMENSION_TEXTURECUBEARRAY, 0, 2, 10, 'f', 0, 0, -1, 1, 120},
  };
  // all of them recorded before anything is read back: they are in one list of commands
  for (int q = 0; q < CASES; q++) {
    D3D11_SHADER_RESOURCE_VIEW_DESC d; ID3D11ShaderResourceView *srv, *none = 0;
    memset(&d, 0, sizeof d); d.Format = DXGI_FORMAT_R8G8B8A8_UNORM; d.ViewDimension = cases[q].view ? cases[q].view : D3D11_SRV_DIMENSION_TEXTURE2D;
    if (d.ViewDimension == D3D11_SRV_DIMENSION_TEXTURECUBEARRAY) { d.TextureCubeArray.MipLevels = 1; d.TextureCubeArray.First2DArrayFace = cases[q].first; d.TextureCubeArray.NumCubes = cases[q].count; } else d.Texture2D.MipLevels = 1;
    check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)(cases[q].view ? cubes : plain), &d, &srv), "CreateShaderResourceView");
    out[q] = texture(DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS); check(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)out[q], 0, &uav[q]), "CreateUnorderedAccessView");
    ID3D11DeviceContext_CSSetShaderResources(ctx, 0, 1, &srv); dispatch(shape_shader(cases[q].declared, cases[q].type, cases[q].x, cases[q].y, cases[q].z, cases[q].cube), uav[q]);
    ID3D11DeviceContext_CSSetShaderResources(ctx, 0, 1, &none); ID3D11ShaderResourceView_Release(srv);
  }
  for (int q = 0; q < CASES; q++) {
    static float got[4 * W * H]; int right = 0;
    read_back(out[q], DXGI_FORMAT_R32G32B32A32_FLOAT, 16, (unsigned char *)got);
    for (int k = 0; k < W * H; k++) right += fabsf(got[4 * k] * 255 - (float)cases[q].want) < 0.6f && fabsf(got[4 * k + 1] * 255 - (float)cases[q].want) < 0.6f;
    printf("views: gpu read %s: %d of 64 texels are %d\n", cases[q].what, right, cases[q].want);
    ID3D11UnorderedAccessView_Release(uav[q]); ID3D11Texture2D_Release(out[q]);
  }
}
static ID3D11ComputeShader *look[3];   // loads of floats, of integers, and the filter
static ID3D11Texture2D *result[2]; static ID3D11UnorderedAccessView *result_view[2];   // of floats, of integers
// t's texels through a view of format f as shader `how` reads them, into got[4 * texel]
static void through(ID3D11Texture2D *t, DXGI_FORMAT f, int how, u32 *got) {
  D3D11_SHADER_RESOURCE_VIEW_DESC d; ID3D11ShaderResourceView *srv, *none = 0;
  memset(&d, 0, sizeof d); d.Format = f; d.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; d.Texture2D.MipLevels = 1;
  check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)t, &d, &srv), "CreateShaderResourceView");
  ID3D11DeviceContext_CSSetShaderResources(ctx, 0, 1, &srv); dispatch(look[how], result_view[how == 1]); ID3D11DeviceContext_CSSetShaderResources(ctx, 0, 1, &none);
  read_back(result[how == 1], how == 1 ? DXGI_FORMAT_R32G32B32A32_UINT : DXGI_FORMAT_R32G32B32A32_FLOAT, 16, (unsigned char *)got); ID3D11ShaderResourceView_Release(srv);
}
// typeless block-compressed textures, each read through both of its views: as stored, and decoded from sRGB (the alpha as
// stored). Four blocks of one colour each, of values far from where the two agree
static float decoded(float v) { return v <= 0.04045f ? v / 12.92f : powf((v + 0.055f) / 1.055f, 2.4f); }
static void blocks(void) {
  static const struct { const char *name; DXGI_FORMAT of, plain, srgb; } bc[] = {
    {"BC1", DXGI_FORMAT_BC1_TYPELESS, DXGI_FORMAT_BC1_UNORM, DXGI_FORMAT_BC1_UNORM_SRGB}, {"BC2", DXGI_FORMAT_BC2_TYPELESS, DXGI_FORMAT_BC2_UNORM, DXGI_FORMAT_BC2_UNORM_SRGB},
    {"BC3", DXGI_FORMAT_BC3_TYPELESS, DXGI_FORMAT_BC3_UNORM, DXGI_FORMAT_BC3_UNORM_SRGB}, {"BC7", DXGI_FORMAT_BC7_TYPELESS, DXGI_FORMAT_BC7_UNORM, DXGI_FORMAT_BC7_UNORM_SRGB},
  };
  for (unsigned i = 0; i < sizeof bc / sizeof bc[0]; i++) {
    unsigned char data[W / 4 * 16]; float want[W / 4][4]; u32 size = i ? 16 : 8, got4[4 * W * H]; int right[2] = {0, 0};
    memset(data, 0, sizeof data);
    for (u32 b = 0; b < W / 4; b++) {
      unsigned char *p = data + b * size; u32 r = 8 + 5 * b, g = 44 - 9 * b, l = 11 + 3 * b;
      if (i < 3) {   // 5, 6 and 5 bits, both ends of the block's line the same, all texels at the first; before it the alpha
        u32 c = r << 11 | g << 5 | l; c |= c << 16; memcpy(p + size - 8, &c, 4);
        want[b][0] = (float)r / 31; want[b][1] = (float)g / 63; want[b][2] = (float)l / 31; want[b][3] = 1;
        if (i == 1) { memset(p, 0x88, 8); want[b][3] = 8.0f / 15; }
        if (i == 2) { p[0] = p[1] = 128; want[b][3] = 128.0f / 255; }
      } else {       // mode 6: 7 bits a number and one more (0) an end, the ends the same
        unsigned long long v[4] = {4 * r, 2 * g, 4 * l, 64}, bits = 64;
        for (int k = 0; k < 4; k++) { bits |= v[k] << (7 + 14 * k) | v[k] << (14 + 14 * k); want[b][k] = (float)(2 * v[k]) / 255; }
        memcpy(p, &bits, 8);
      }
    }
    D3D11_TEXTURE2D_DESC d = {W, H, 1, 1, bc[i].of, {1, 0}, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0}; D3D11_SUBRESOURCE_DATA init = {data, W / 4 * size, 0}; ID3D11Texture2D *t;
    check(ID3D11Device_CreateTexture2D(dev, &d, &init, &t), "CreateTexture2D");
    for (int srgb = 0; srgb < 2; srgb++) {
      through(t, srgb ? bc[i].srgb : bc[i].plain, 0, got4);
      for (u32 k = 0; k < W * H; k++) {
        const float *w = want[k % W / 4]; float a[4]; int ok = 1; memcpy(a, got4 + 4 * k, 16);
        for (int n = 0; n < 4; n++) ok &= fabsf(a[n] - (srgb && n < 3 ? decoded(w[n]) : w[n])) <= 0.008f;
        right[srgb] += ok;
      }
    }
    printf("views: gpu %s_TYPELESS: %d of 64 texels right read as UNORM, %d as UNORM_SRGB\n", bc[i].name, right[0], right[1]);
    ID3D11Texture2D_Release(t);
  }
}
// a BC1 volume, 16 x 4 x 2: each block of a slice one colour, read in the middle of a block of each slice
static void volume(void) {
  enum { SLICES = 2 }; static const u32 block[SLICES] = {1, 2}; u32 data[SLICES][W / 4][2]; static float got[4 * W * H]; int right[SLICES] = {0, 0};
  for (u32 z = 0; z < SLICES; z++) for (u32 b = 0; b < W / 4; b++) { u32 c = (3 + 4 * z + b) << 11 | (10 + 20 * z + 3 * b) << 5 | (20 - 9 * z - b); data[z][b][0] = c | c << 16; data[z][b][1] = 0; }
  D3D11_TEXTURE3D_DESC d = {W, H, SLICES, 1, DXGI_FORMAT_BC1_UNORM, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0}; D3D11_SUBRESOURCE_DATA init = {data, sizeof data[0], sizeof data[0]};
  ID3D11Texture3D *t; ID3D11ShaderResourceView *srv, *none = 0;
  check(ID3D11Device_CreateTexture3D(dev, &d, &init, &t), "CreateTexture3D"); check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)t, 0, &srv), "CreateShaderResourceView");
  for (u32 z = 0; z < SLICES; z++) {
    const u32 c = data[z][block[z]][0]; const float want[3] = {(float)(c >> 11 & 31) / 31, (float)(c >> 5 & 63) / 63, (float)(c & 31) / 31};
    ID3D11DeviceContext_CSSetShaderResources(ctx, 0, 1, &srv); dispatch(shape_shader(5, 'f', (4 * (float)block[z] + 2) / W, 0.5f, ((float)z + 0.5f) / SLICES, 0), result_view[0]); ID3D11DeviceContext_CSSetShaderResources(ctx, 0, 1, &none);
    read_back(result[0], DXGI_FORMAT_R32G32B32A32_FLOAT, 16, (unsigned char *)got);
    for (int k = 0; k < W * H; k++) right[z] += fabsf(got[4 * k] - want[0]) <= 0.008f && fabsf(got[4 * k + 1] - want[1]) <= 0.008f && fabsf(got[4 * k + 2] - want[2]) <= 0.008f;
  }
  printf("views: gpu BC1_UNORM volume: %d of 64 texels right read in the first slice, %d in the second\n", right[0], right[1]);
  ID3D11ShaderResourceView_Release(srv); ID3D11Texture3D_Release(t);
}
// compute shaders with a constant buffer, written before each of two dispatches: the second finds it at another place
// 't': u0[xy] = the four texels around the corner right of and below texel xy of t0 (uint, gathered through s0), + cb0[0]
// 'b': word i of u0 = word i of t0, both buffers of bytes, + cb0[0].x
static ID3D11ComputeShader *constant_shader(char what) {
  static unsigned char code[2048]; Sm4 s; ID3D11ComputeShader *cs;
  memset(&s, 0, sizeof s); sm4_begin(&s, 0); s.w[0] = 0x00050050;
  sm4_op(&s, DCL_GLOBAL | 1 << 11); sm4_dcl_cb(&s, 0, 1);
  if (what == 't') {
    sm4_dcl_sampler(&s, 0); sm4_op(&s, DCL_TEXTURE | 3 << 11); sm4_reg(&s, T_TEXTURE, 0); sm4_word(&s, 0x4444);
    sm4_op(&s, DCL_UAV_TYPED | 3 << 11); sm4_reg(&s, T_UAV, 0); sm4_word(&s, 0x4444);
  } else { sm4_op(&s, DCL_RAW); sm4_reg(&s, T_TEXTURE, 0); sm4_op(&s, DCL_UAV_RAW); sm4_reg(&s, T_UAV, 0); }
  sm4_op(&s, DCL_INPUT); sm4_word(&s, 0x00020032);
  sm4_dcl_temps(&s, 3);
  sm4_op(&s, DCL_GROUP); sm4_word(&s, W); sm4_word(&s, H); sm4_word(&s, 1);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_TEMP, 0, 15); sm4_imm4(&s, 0, 0, 0, 0);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_TEMP, 0, 3); sm4_word(&s, 0x00020046);
  if (what == 't') {
    sm4_op(&s, OP_UTOF); sm4_dst(&s, T_TEMP, 1, 15); sm4_src(&s, T_TEMP, 0, XYZW);
    sm4_op(&s, OP_MAD); sm4_dst(&s, T_TEMP, 1, 15); sm4_src(&s, T_TEMP, 1, XYZW); sm4_imm4(&s, 0.0625f, 0.25f, 0, 0); sm4_imm4(&s, 0.0625f, 0.25f, 0, 0);
    sm4_op(&s, OP_GATHER4); sm4_dst(&s, T_TEMP, 1, 15); sm4_src(&s, T_TEMP, 1, XYZW); sm4_src(&s, T_TEXTURE, 0, XYZW); sm4_one(&s, T_SAMPLER, 0, 0);
    sm4_op(&s, OP_IADD); sm4_dst(&s, T_TEMP, 1, 15); sm4_src(&s, T_TEMP, 1, XYZW); sm4_cb(&s, 0, 0, XYZW);
    sm4_op(&s, OP_STORE_UAV); sm4_dst(&s, T_UAV, 0, 15); sm4_src(&s, T_TEMP, 0, XYZW); sm4_src(&s, T_TEMP, 1, XYZW);
  } else {
    sm4_op(&s, OP_IMAD); sm4_dst(&s, T_TEMP, 1, 1); sm4_one(&s, T_TEMP, 0, 1); imm(&s, 4 * W); sm4_one(&s, T_TEMP, 0, 0);
    sm4_op(&s, OP_IMAD); sm4_dst(&s, T_TEMP, 1, 1); sm4_one(&s, T_TEMP, 0, 0); imm(&s, 3); sm4_one(&s, T_TEMP, 1, 0);   // 4 * (16 y + x)
    sm4_op(&s, OP_LD_RAW); sm4_dst(&s, T_TEMP, 2, 1); sm4_one(&s, T_TEMP, 1, 0); sm4_src(&s, T_TEXTURE, 0, SWZ(0, 0, 0, 0));
    sm4_op(&s, OP_IADD); sm4_dst(&s, T_TEMP, 2, 1); sm4_one(&s, T_TEMP, 2, 0); sm4_cb(&s, 0, 0, SWZ(0, 0, 0, 0));
    sm4_op(&s, OP_STORE_RAW); sm4_dst(&s, T_UAV, 0, 1); sm4_one(&s, T_TEMP, 1, 0); sm4_one(&s, T_TEMP, 2, 0);
  }
  sm4_op(&s, OP_RET); sm4_end(&s);
  unsigned n = dxbc_build(code, 0, 0, 0, 0, &s);
  check(ID3D11Device_CreateComputeShader(dev, code, n, 0, &cs), "CreateComputeShader");
  return cs;
}
static ID3D11Buffer *raw_buffer(u32 bytes, D3D11_USAGE usage, UINT bind, UINT cpu, UINT misc, const void *data) {
  D3D11_BUFFER_DESC d = {bytes, usage, bind, cpu, misc, 0}; D3D11_SUBRESOURCE_DATA init = {data, 0, 0}; ID3D11Buffer *b;
  check(ID3D11Device_CreateBuffer(dev, &d, data ? &init : 0, &b), "CreateBuffer"); return b;
}
static void constants(void) {
  u32 words[W * H]; static u32 got[4 * W * H]; int right[2][2] = {{0, 0}, {0, 0}}; static const u32 add[2][4] = {{1000, 2000, 3000, 4000}, {70000, 80000, 90000, 100000}};
  for (u32 k = 0; k < W * H; k++) words[k] = value(k % W, k / W);
  ID3D11Buffer *cb = raw_buffer(16, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0), *from = raw_buffer(sizeof words, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS, words), *to[2];
  D3D11_TEXTURE2D_DESC td = {W, H, 1, 1, DXGI_FORMAT_R32_UINT, {1, 0}, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0}; D3D11_SUBRESOURCE_DATA ti = {words, 4 * W, 0}; ID3D11Texture2D *t, *out[2]; ID3D11ShaderResourceView *srv[2], *none = 0; ID3D11UnorderedAccessView *uav[2][2];
  D3D11_SHADER_RESOURCE_VIEW_DESC sd; D3D11_UNORDERED_ACCESS_VIEW_DESC ud; ID3D11Buffer *no_buffer = 0;
  check(ID3D11Device_CreateTexture2D(dev, &td, &ti, &t), "CreateTexture2D"); check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)t, 0, &srv[0]), "CreateShaderResourceView");
  memset(&sd, 0, sizeof sd); sd.Format = DXGI_FORMAT_R32_TYPELESS; sd.ViewDimension = D3D11_SRV_DIMENSION_BUFFEREX; sd.BufferEx.NumElements = W * H; sd.BufferEx.Flags = D3D11_BUFFEREX_SRV_FLAG_RAW;
  check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)from, &sd, &srv[1]), "CreateShaderResourceView");
  memset(&ud, 0, sizeof ud); ud.Format = DXGI_FORMAT_R32_TYPELESS; ud.ViewDimension = D3D11_UAV_DIMENSION_BUFFER; ud.Buffer.NumElements = W * H; ud.Buffer.Flags = D3D11_BUFFER_UAV_FLAG_RAW;
  for (int k = 0; k < 2; k++) {
    out[k] = texture(DXGI_FORMAT_R32G32B32A32_UINT, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS); check(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)out[k], 0, &uav[0][k]), "CreateUnorderedAccessView");
    to[k] = raw_buffer(sizeof words, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS, 0); check(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)to[k], &ud, &uav[1][k]), "CreateUnorderedAccessView");
  }
  ID3D11DeviceContext_CSSetConstantBuffers(ctx, 0, 1, &cb);
  // (all four dispatches before anything is read back: they are in one list of commands)
  for (int buffers = 0; buffers < 2; buffers++) {
    ID3D11ComputeShader *cs = constant_shader(buffers ? 'b' : 't'); ID3D11DeviceContext_CSSetShaderResources(ctx, 0, 1, &srv[buffers]);
    for (int k = 0; k < 2; k++) {
      D3D11_MAPPED_SUBRESOURCE m; check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m), "Map"); memcpy(m.pData, add[k], 16); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)cb, 0);
      dispatch(cs, uav[buffers][k]);
    }
    ID3D11DeviceContext_CSSetShaderResources(ctx, 0, 1, &none);
  }
  ID3D11DeviceContext_CSSetConstantBuffers(ctx, 0, 1, &no_buffer);
  for (int k = 0; k < 2; k++) {
    read_back(out[k], DXGI_FORMAT_R32G32B32A32_UINT, 16, (unsigned char *)got);
    for (u32 y = 0; y < H; y++) for (u32 x = 0; x < W; x++) {   // (the four: left below, right below, right above, left above; held at the edges)
      const u32 r = x + 1 < W ? x + 1 : x, b = y + 1 < H ? y + 1 : y, *g = got + 4 * (y * W + x);
      right[0][k] += g[0] == value(x, b) + add[k][0] && g[1] == value(r, b) + add[k][1] && g[2] == value(r, y) + add[k][2] && g[3] == value(x, y) + add[k][3];
    }
    ID3D11Buffer *back = raw_buffer(sizeof words, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0, 0); D3D11_MAPPED_SUBRESOURCE m;
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)back, (ID3D11Resource *)to[k]); check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)back, 0, D3D11_MAP_READ, 0, &m), "Map");
    for (u32 n = 0; n < W * H; n++) right[1][k] += ((u32 *)m.pData)[n] == words[n] + add[k][0];
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)back, 0); ID3D11Buffer_Release(back);
  }
  printf("views: gpu gathered from R32_UINT, and a constant added: %d of 64 texels right, %d with the constant at another place\n", right[0][0], right[0][1]);
  printf("views: gpu a buffer's words, and a constant added: %d of 64 right, %d with the constant at another place\n", right[1][0], right[1][1]);
}
// a depth buffer read level by level and layer by layer
// the pixel shader: the depth is that of t0 at the pixel's place, and an eighth
static ID3D11PixelShader *deeper(void) {
  static unsigned char code[2048]; Sm4 s; ID3D11PixelShader *p; static const Sig out[] = {{"SV_Depth", 0, 0, 0xffffffffu, 1, 1}};
  memset(&s, 0, sizeof s); sm4_begin(&s, 0); s.w[0] = 0x50;
  sm4_dcl_texture2d(&s, 0);
  sm4_op(&s, DCL_INPUT_PS_SIV | 4 << 11); sm4_dst(&s, T_IN, 0, 3); sm4_word(&s, 1);
  sm4_op(&s, DCL_OUTPUT); sm4_word(&s, 0xc001); sm4_dcl_temps(&s, 1);   // oDepth
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_TEMP, 0, 15); sm4_imm4(&s, 0, 0, 0, 0);
  sm4_op(&s, OP_FTOI); sm4_dst(&s, T_TEMP, 0, 3); sm4_src(&s, T_IN, 0, XYXX);
  sm4_op(&s, OP_LD); sm4_dst(&s, T_TEMP, 0, 15); sm4_src(&s, T_TEMP, 0, XYZW); sm4_src(&s, T_TEXTURE, 0, XYZW);
  sm4_op(&s, OP_ADD); sm4_word(&s, 0xc001); sm4_one(&s, T_TEMP, 0, 0); sm4_imm1(&s, 0.125f);
  sm4_op(&s, OP_RET); sm4_end(&s);
  unsigned n = dxbc_build(code, ps_in, 1, out, 1, &s);
  check(ID3D11Device_CreatePixelShader(dev, code, n, 0, &p), "CreatePixelShader");
  return p;
}
// a thread a texel, 16 x 4: u0[xy] = t0's texel (x & 3, y & 1) of the level x >> 2, or of that layer of an array (first:
// its first component alone, in all four)
static ID3D11ComputeShader *part_shader(int layers, int first) {
  static unsigned char code[2048]; Sm4 s; ID3D11ComputeShader *cs;
  memset(&s, 0, sizeof s); sm4_begin(&s, 0); s.w[0] = 0x00050050;
  sm4_op(&s, DCL_GLOBAL | 1 << 11);
  sm4_op(&s, DCL_TEXTURE | (layers ? 8 : 3) << 11); sm4_reg(&s, T_TEXTURE, 0); sm4_word(&s, 0x5555);
  sm4_op(&s, DCL_UAV_TYPED | 3 << 11); sm4_reg(&s, T_UAV, 0); sm4_word(&s, 0x5555);
  sm4_op(&s, DCL_INPUT); sm4_word(&s, 0x00020032);
  sm4_dcl_temps(&s, 2);
  sm4_op(&s, DCL_GROUP); sm4_word(&s, W); sm4_word(&s, H); sm4_word(&s, 1);
  for (unsigned r = 0; r < 2; r++) { sm4_op(&s, OP_MOV); sm4_dst(&s, T_TEMP, r, 15); sm4_imm4(&s, 0, 0, 0, 0); }
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_TEMP, 0, 3); sm4_word(&s, 0x00020046);
  sm4_op(&s, OP_AND); sm4_dst(&s, T_TEMP, 1, 1); sm4_one(&s, T_TEMP, 0, 0); imm(&s, 3);
  sm4_op(&s, OP_AND); sm4_dst(&s, T_TEMP, 1, 2); sm4_one(&s, T_TEMP, 0, 1); imm(&s, 1);
  sm4_op(&s, OP_USHR); sm4_dst(&s, T_TEMP, 1, layers ? 4 : 8); sm4_one(&s, T_TEMP, 0, 0); imm(&s, 2);
  sm4_op(&s, OP_LD); sm4_dst(&s, T_TEMP, 1, first ? 1 : 15); sm4_src(&s, T_TEMP, 1, XYZW); sm4_src(&s, T_TEXTURE, 0, XYZW);
  sm4_op(&s, OP_STORE_UAV); sm4_dst(&s, T_UAV, 0, 15); sm4_src(&s, T_TEMP, 0, XYZW); sm4_src(&s, T_TEMP, 1, first ? SWZ(0, 0, 0, 0) : XYZW);
  sm4_op(&s, OP_RET); sm4_end(&s);
  unsigned n = dxbc_build(code, 0, 0, 0, 0, &s);
  check(ID3D11Device_CreateComputeShader(dev, code, n, 0, &cs), "CreateComputeShader");
  return cs;
}
enum { PARTS = 4 };   // levels, and layers
// (all four components of a depth read as floats: the depth, 0, 0 and 1)
static int parts_right(ID3D11ComputeShader *cs, ID3D11ShaderResourceView *srv, const float want[PARTS], int first) {
  static float got[4 * W * H]; ID3D11ShaderResourceView *none = 0; int right = 0;
  ID3D11DeviceContext_CSSetShaderResources(ctx, 0, 1, &srv); dispatch(cs, result_view[0]); ID3D11DeviceContext_CSSetShaderResources(ctx, 0, 1, &none);
  read_back(result[0], DXGI_FORMAT_R32G32B32A32_FLOAT, 16, (unsigned char *)got);
  for (int k = 0; k < W * H; k++) right += fabsf(got[4 * k] - want[k % W >> 2]) <= 1e-6f && (first || (got[4 * k + 1] == 0 && got[4 * k + 2] == 0 && got[4 * k + 3] == 1));
  return right;
}
static void depth_parts(void) {
  ID3D11ShaderResourceView *none = 0; ID3D11DepthStencilView *dsv[PARTS]; ID3D11ShaderResourceView *above[PARTS], *all; ID3D11Texture2D *t; D3D11_DEPTH_STENCIL_VIEW_DESC dd; D3D11_SHADER_RESOURCE_VIEW_DESC sd;
  // ---- levels: 32 x 16 to 4 x 2, a quarter and an eighth more each ----
  D3D11_TEXTURE2D_DESC d = {32, 16, PARTS, 1, DXGI_FORMAT_R24G8_TYPELESS, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE, 0, 0}; float want[PARTS] = {0.25f, 0.375f, 0.5f, 0.625f}; int right[4], stencil = 0;
  check(ID3D11Device_CreateTexture2D(dev, &d, 0, &t), "CreateTexture2D");
  memset(&dd, 0, sizeof dd); dd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT; dd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
  memset(&sd, 0, sizeof sd); sd.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS; sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; sd.Texture2D.MipLevels = 1;
  for (UINT m = 0; m < PARTS; m++) {
    dd.Texture2D.MipSlice = m; check(ID3D11Device_CreateDepthStencilView(dev, (ID3D11Resource *)t, &dd, &dsv[m]), "CreateDepthStencilView");
    sd.Texture2D.MostDetailedMip = m; check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)t, &sd, &above[m]), "CreateShaderResourceView");
  }
  sd.Texture2D.MostDetailedMip = 0; sd.Texture2D.MipLevels = PARTS; check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)t, &sd, &all), "CreateShaderResourceView");
  D3D11_DEPTH_STENCIL_DESC state; ID3D11DepthStencilState *written_state, *stencil_state; ID3D11ComputeShader *cs = part_shader(0, 0);
  memset(&state, 0, sizeof state); state.DepthEnable = TRUE; state.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL; state.DepthFunc = D3D11_COMPARISON_ALWAYS; check(ID3D11Device_CreateDepthStencilState(dev, &state, &written_state), "CreateDepthStencilState");
  state.DepthEnable = FALSE; state.StencilEnable = TRUE; state.StencilReadMask = state.StencilWriteMask = 255;
  state.FrontFace.StencilFunc = D3D11_COMPARISON_ALWAYS; state.FrontFace.StencilFailOp = state.FrontFace.StencilDepthFailOp = state.FrontFace.StencilPassOp = D3D11_STENCIL_OP_REPLACE; state.BackFace = state.FrontFace; check(ID3D11Device_CreateDepthStencilState(dev, &state, &stencil_state), "CreateDepthStencilState");
  ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv[0], D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, want[0], 0);
  ID3D11DeviceContext_PSSetShader(ctx, deeper(), 0, 0); ID3D11DeviceContext_OMSetDepthStencilState(ctx, written_state, 0);
  for (UINT m = 1; m < PARTS; m++) {
    D3D11_VIEWPORT vp = {0, 0, (float)(32 >> m), (float)(16 >> m), 0, 1}; ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &none); ID3D11DeviceContext_OMSetRenderTargets(ctx, 0, 0, dsv[m]); ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &above[m - 1]); ID3D11DeviceContext_Draw(ctx, 3, 0);
  }
  ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &none); ID3D11DeviceContext_OMSetRenderTargets(ctx, 0, 0, 0);
  right[0] = parts_right(cs, all, want, 0);
  // the stencil alone: a draw into the first level, then a clear of the second; then the third level's depth
  D3D11_VIEWPORT vp = {0, 0, 32, 16, 0, 1}; static u32 got4[4 * W * H];
  ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp); ID3D11DeviceContext_PSSetShader(ctx, 0, 0, 0); ID3D11DeviceContext_OMSetDepthStencilState(ctx, stencil_state, 0x5a);
  ID3D11DeviceContext_OMSetRenderTargets(ctx, 0, 0, dsv[0]); ID3D11DeviceContext_Draw(ctx, 3, 0); ID3D11DeviceContext_OMSetRenderTargets(ctx, 0, 0, 0); ID3D11DeviceContext_OMSetDepthStencilState(ctx, 0, 0);
  right[1] = parts_right(cs, all, want, 0); through(t, DXGI_FORMAT_X24_TYPELESS_G8_UINT, 1, got4); for (int k = 0; k < W * H; k++) stencil += got4[4 * k + 1] == 0x5a;
  ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv[1], D3D11_CLEAR_STENCIL, 1, 7); right[2] = parts_right(cs, all, want, 0);
  ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv[2], D3D11_CLEAR_DEPTH, want[2] = 0.75f, 0); right[3] = parts_right(cs, all, want, 0);
  printf("views: gpu a depth buffer's four levels: %d of 64 texels right, %d after a draw into the stencil (%d of 64 of it), %d after a clear of the stencil, %d after a clear of one level\n", right[0], right[1], stencil, right[2], right[3]);
  for (UINT m = 0; m < PARTS; m++) { ID3D11DepthStencilView_Release(dsv[m]); ID3D11ShaderResourceView_Release(above[m]); } ID3D11ShaderResourceView_Release(all); ID3D11Texture2D_Release(t);
  // ---- layers ----
  d.MipLevels = 1; d.ArraySize = PARTS; check(ID3D11Device_CreateTexture2D(dev, &d, 0, &t), "CreateTexture2D");
  memset(&dd, 0, sizeof dd); dd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT; dd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DARRAY; dd.Texture2DArray.ArraySize = 1;
  memset(&sd, 0, sizeof sd); sd.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS; sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY; sd.Texture2DArray.MipLevels = 1; sd.Texture2DArray.ArraySize = PARTS;
  check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)t, &sd, &all), "CreateShaderResourceView"); cs = part_shader(1, 0);
  for (UINT l = 0; l < PARTS; l++) {
    dd.Texture2DArray.FirstArraySlice = l; check(ID3D11Device_CreateDepthStencilView(dev, (ID3D11Resource *)t, &dd, &dsv[l]), "CreateDepthStencilView");
    ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv[l], D3D11_CLEAR_DEPTH, want[l] = 0.125f + 0.25f * (float)l, 0);
  }
  right[0] = parts_right(cs, all, want, 0);
  ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv[2], D3D11_CLEAR_DEPTH, want[2] = 0.75f, 0); right[1] = parts_right(cs, all, want, 0);
  printf("views: gpu a depth buffer's four layers: %d of 64 texels right, %d after a clear of one\n", right[0], right[1]);
  for (UINT l = 0; l < PARTS; l++) ID3D11DepthStencilView_Release(dsv[l]); ID3D11ShaderResourceView_Release(all); ID3D11Texture2D_Release(t);
}
// the pixel shader: v in all four channels
static ID3D11PixelShader *constant_colour(float v) {
  static unsigned char code[2048]; Sm4 s; ID3D11PixelShader *p;
  memset(&s, 0, sizeof s); sm4_begin(&s, 0); s.w[0] = 0x50; sm4_dcl_output(&s, 0, 15);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 0, 15); sm4_imm4(&s, v, v, v, v);
  sm4_op(&s, OP_RET); sm4_end(&s);
  unsigned n = dxbc_build(code, ps_in, 1, ps_out, 1, &s);
  check(ID3D11Device_CreatePixelShader(dev, code, n, 0, &p), "CreatePixelShader");
  return p;
}
// the pixel shader: t0's texel at the pixel's place, or its middle through s0, its first component in all four channels
static ID3D11PixelShader *first_shader(int sampled) {
  static unsigned char code[2048]; Sm4 s; ID3D11PixelShader *p;
  memset(&s, 0, sizeof s); sm4_begin(&s, 0); s.w[0] = 0x50;
  if (sampled) sm4_dcl_sampler(&s, 0);
  sm4_dcl_texture2d(&s, 0);
  sm4_op(&s, DCL_INPUT_PS_SIV | 4 << 11); sm4_dst(&s, T_IN, 0, 3); sm4_word(&s, 1);
  sm4_dcl_output(&s, 0, 15); sm4_dcl_temps(&s, 1);
  if (sampled) { sm4_op(&s, OP_SAMPLE_L); sm4_dst(&s, T_TEMP, 0, 1); sm4_imm4(&s, 0.5f, 0.5f, 0, 0); sm4_src(&s, T_TEXTURE, 0, XYZW); sm4_reg(&s, T_SAMPLER, 0); sm4_imm1(&s, 0); }
  else {
    sm4_op(&s, OP_MOV); sm4_dst(&s, T_TEMP, 0, 15); sm4_imm4(&s, 0, 0, 0, 0);
    sm4_op(&s, OP_FTOI); sm4_dst(&s, T_TEMP, 0, 3); sm4_src(&s, T_IN, 0, XYXX);
    sm4_op(&s, OP_LD); sm4_dst(&s, T_TEMP, 0, 1); sm4_src(&s, T_TEMP, 0, XYZW); sm4_src(&s, T_TEXTURE, 0, XYZW);
  }
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 0, 15); sm4_src(&s, T_TEMP, 0, SWZ(0, 0, 0, 0));
  sm4_op(&s, OP_RET); sm4_end(&s);
  unsigned n = dxbc_build(code, ps_in, 1, ps_out, 1, &s);
  check(ID3D11Device_CreatePixelShader(dev, code, n, 0, &p), "CreatePixelShader");
  return p;
}
// the first component of a depth buffer, read where the host needs no copy of it and where it does
enum { DW = 32, DH = 16 };
static ID3D11Texture2D *colour; static ID3D11RenderTargetView *colour_view[2];   // 32 x 16 floats, and a level of 16 x 8
static void size_to(int level, float depth) { D3D11_VIEWPORT vp = {0, 0, (float)(DW >> level), (float)(DH >> level), depth, depth}; ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp); }
// a draw of ps into a level of the colours with a depth buffer (or none), t0 bound after the targets
static void draw_first(ID3D11PixelShader *ps, int level, ID3D11DepthStencilView *dsv, ID3D11ShaderResourceView *srv) {
  ID3D11ShaderResourceView *none = 0; ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &none);
  ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &colour_view[level], dsv); ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &srv);
  ID3D11DeviceContext_PSSetShader(ctx, ps, 0, 0); ID3D11DeviceContext_Draw(ctx, 3, 0);
}
static int all_are(int level, float want) {   // (in 64ths of the level's pixels)
  D3D11_TEXTURE2D_DESC d = {DW, DH, 1, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, {1, 0}, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0}; ID3D11Texture2D *back; D3D11_MAPPED_SUBRESOURCE m; int right = 0;
  check(ID3D11Device_CreateTexture2D(dev, &d, 0, &back), "CreateTexture2D");
  ID3D11DeviceContext_CopySubresourceRegion(ctx, (ID3D11Resource *)back, 0, 0, 0, 0, (ID3D11Resource *)colour, (UINT)level, 0);
  check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)back, 0, D3D11_MAP_READ, 0, &m), "Map");
  for (int y = 0; y < DH >> level; y++) for (int x = 0; x < DW >> level; x++) right += fabsf(((const float *)((const char *)m.pData + (UINT)y * m.RowPitch))[4 * x] - want) <= 1e-6f;
  ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)back, 0); ID3D11Texture2D_Release(back);
  return right * 64 / ((DW >> level) * (DH >> level));
}
static void depth_in_place(void) {
  D3D11_TEXTURE2D_DESC d = {DW, DH, PARTS, 1, DXGI_FORMAT_R24G8_TYPELESS, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE, 0, 0}; float want[PARTS] = {0.25f, 0.375f, 0.5f, 0.625f};
  ID3D11Texture2D *t; ID3D11DepthStencilView *dsv[PARTS], *kept[2]; ID3D11ShaderResourceView *one, *all, *none = 0; D3D11_DEPTH_STENCIL_VIEW_DESC dd; D3D11_SHADER_RESOURCE_VIEW_DESC sd; ID3D11DepthStencilState *written, *off; D3D11_DEPTH_STENCIL_DESC state;
  check(ID3D11Device_CreateTexture2D(dev, &d, 0, &t), "CreateTexture2D");
  d.MipLevels = 2; d.Format = DXGI_FORMAT_R32G32B32A32_FLOAT; d.BindFlags = D3D11_BIND_RENDER_TARGET; check(ID3D11Device_CreateTexture2D(dev, &d, 0, &colour), "CreateTexture2D");
  memset(&dd, 0, sizeof dd); dd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT; dd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
  for (UINT m = 0; m < PARTS; m++) {
    dd.Texture2D.MipSlice = m; dd.Flags = 0; check(ID3D11Device_CreateDepthStencilView(dev, (ID3D11Resource *)t, &dd, &dsv[m]), "CreateDepthStencilView");
    // (a view the draws only read: Direct3D 11 takes one beside a shader's view of the same level)
    if (m < 2) { dd.Flags = D3D11_DSV_READ_ONLY_DEPTH | D3D11_DSV_READ_ONLY_STENCIL; check(ID3D11Device_CreateDepthStencilView(dev, (ID3D11Resource *)t, &dd, &kept[m]), "CreateDepthStencilView"); }
    ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv[m], D3D11_CLEAR_DEPTH, want[m], 0);
  }
  D3D11_RENDER_TARGET_VIEW_DESC rd; memset(&rd, 0, sizeof rd); rd.Format = d.Format; rd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
  for (UINT m = 0; m < 2; m++) { rd.Texture2D.MipSlice = m; check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)colour, &rd, &colour_view[m]), "CreateRenderTargetView"); }
  memset(&sd, 0, sizeof sd); sd.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS; sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; sd.Texture2D.MipLevels = 1; check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)t, &sd, &one), "CreateShaderResourceView");
  sd.Texture2D.MipLevels = PARTS; check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)t, &sd, &all), "CreateShaderResourceView");
  memset(&state, 0, sizeof state); state.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL; state.DepthFunc = D3D11_COMPARISON_ALWAYS; check(ID3D11Device_CreateDepthStencilState(dev, &state, &off), "CreateDepthStencilState");
  state.DepthEnable = TRUE; check(ID3D11Device_CreateDepthStencilState(dev, &state, &written), "CreateDepthStencilState");
  ID3D11PixelShader *load = first_shader(0), *sample = first_shader(1), *plain = constant_colour(0.25f); int right[8];
  // no copy: read as cleared; cleared again between two draws of the same targets; after a draw into it
  ID3D11DeviceContext_OMSetDepthStencilState(ctx, off, 0); size_to(0, 0); draw_first(load, 0, 0, one); right[0] = all_are(0, want[0]);
  draw_first(load, 0, 0, one); ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv[0], D3D11_CLEAR_DEPTH, 0.375f, 0); ID3D11DeviceContext_Draw(ctx, 3, 0); right[1] = all_are(0, 0.375f);
  ID3D11DeviceContext_OMSetDepthStencilState(ctx, written, 0); size_to(0, 0.5f); draw_first(plain, 0, dsv[0], 0);
  ID3D11DeviceContext_OMSetDepthStencilState(ctx, off, 0); draw_first(load, 0, 0, one); right[2] = all_are(0, 0.5f);
  // no copy: the level above the draw's depth buffer; by a compute shader, the depth buffer still bound for draws
  size_to(1, 0); draw_first(load, 1, dsv[1], one); right[3] = all_are(1, 0.5f);
  draw_first(plain, 0, kept[0], 0); want[0] = 0.5f; right[4] = parts_right(part_shader(0, 1), all, want, 1);
  // a copy: the draw's own depth buffer, which an earlier draw of the same pass has written; a view with that level among
  // others; through a sampler, after another clear
  ID3D11DeviceContext_OMSetDepthStencilState(ctx, written, 0); size_to(0, 0.625f); draw_first(plain, 0, dsv[0], 0);
  ID3D11DeviceContext_OMSetDepthStencilState(ctx, off, 0); draw_first(load, 0, kept[0], one); right[5] = all_are(0, 0.625f);
  size_to(1, 0); draw_first(load, 1, kept[1], all); right[6] = all_are(1, 0.625f);
  ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv[0], D3D11_CLEAR_DEPTH, 0.75f, 0); size_to(0, 0); draw_first(sample, 0, 0, one); right[7] = all_are(0, 0.75f);
  printf("views: gpu a depth buffer's first component: %d of 64 texels right, %d after a clear between two draws, %d after a draw into it, %d of the level above the draw's, %d by a compute shader\n", right[0], right[1], right[2], right[3], right[4]);
  printf("views: gpu a depth buffer's first component, through a copy: %d of 64 texels right of the draw's own depth, %d of a view with its level among others, %d through a sampler\n", right[5], right[6], right[7]);
  ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &none); ID3D11DeviceContext_OMSetRenderTargets(ctx, 0, 0, 0); ID3D11DeviceContext_OMSetDepthStencilState(ctx, 0, 0);
  for (int m = 0; m < PARTS; m++) ID3D11DepthStencilView_Release(dsv[m]);
  for (int m = 0; m < 2; m++) { ID3D11DepthStencilView_Release(kept[m]); ID3D11RenderTargetView_Release(colour_view[m]); }
  ID3D11ShaderResourceView_Release(one); ID3D11ShaderResourceView_Release(all); ID3D11Texture2D_Release(t); ID3D11Texture2D_Release(colour);
}
// a thread a texel: u0[xy] = 1 where 1/2 is no more than t0 in its middle (sample_c_lz through s1), else 0 (what 'c'), or
// u0[xy] = v (what 's')
static ID3D11ComputeShader *compare_shader(char what, float v) {
  static unsigned char code[2048]; Sm4 s; ID3D11ComputeShader *cs;
  memset(&s, 0, sizeof s); sm4_begin(&s, 0); s.w[0] = 0x00050050;
  sm4_op(&s, DCL_GLOBAL | 1 << 11);
  if (what == 'c') { sm4_op(&s, DCL_SAMPLER | 1 << 11); sm4_reg(&s, T_SAMPLER, 1); sm4_dcl_texture2d(&s, 0); }
  sm4_op(&s, DCL_UAV_TYPED | 3 << 11); sm4_reg(&s, T_UAV, 0); sm4_word(&s, 0x5555);
  sm4_op(&s, DCL_INPUT); sm4_word(&s, 0x00020032);
  sm4_dcl_temps(&s, 2);
  sm4_op(&s, DCL_GROUP); sm4_word(&s, W); sm4_word(&s, H); sm4_word(&s, 1);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_TEMP, 0, 15); sm4_imm4(&s, 0, 0, 0, 0);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_TEMP, 0, 3); sm4_word(&s, 0x00020046);
  if (what == 'c') { sm4_op(&s, OP_SAMPLE_C_LZ); sm4_dst(&s, T_TEMP, 1, 1); sm4_imm4(&s, 0.5f, 0.5f, 0, 0); sm4_src(&s, T_TEXTURE, 0, SWZ(0, 0, 0, 0)); sm4_reg(&s, T_SAMPLER, 1); sm4_imm1(&s, 0.5f); }
  else { sm4_op(&s, OP_MOV); sm4_dst(&s, T_TEMP, 1, 1); sm4_imm1(&s, v); }
  sm4_op(&s, OP_STORE_UAV); sm4_dst(&s, T_UAV, 0, 15); sm4_src(&s, T_TEMP, 0, XYZW); sm4_src(&s, T_TEMP, 1, SWZ(0, 0, 0, 0));
  sm4_op(&s, OP_RET); sm4_end(&s);
  unsigned n = dxbc_build(code, 0, 0, 0, 0, &s);
  check(ID3D11Device_CreateComputeShader(dev, code, n, 0, &cs), "CreateComputeShader");
  return cs;
}
// textures of floats compared as depths, written in each way there is between two comparisons
static void floats_compared(void) {
  enum { CPU, COPIED, PART_COPIED, CLEARED, DRAWN, STORED, CLEARED_STORAGE, RESOLVED, LEVELS, WAYS };
  static const char *const way[WAYS] = {"UpdateSubresource", "CopyResource", "CopySubresourceRegion", "ClearRenderTargetView", "a draw", "a compute shader", "ClearUnorderedAccessViewFloat", "ResolveSubresource", "GenerateMips"};
  static const float value[3] = {0.75f, 0.25f, 0.75f}; static float texels[3][W * H]; ID3D11ShaderResourceView *none = 0; ID3D11SamplerState *compares; ID3D11Texture2D *from[2], *t, *many, *half, *levels;
  D3D11_SAMPLER_DESC sd = {0}; sd.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_MIP_POINT; sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; sd.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL; sd.MaxAnisotropy = 1; sd.MaxLOD = D3D11_FLOAT32_MAX;
  check(ID3D11Device_CreateSamplerState(dev, &sd, &compares), "CreateSamplerState"); ID3D11DeviceContext_CSSetSamplers(ctx, 1, 1, &compares);
  for (int k = 0; k < 3; k++) for (int n = 0; n < W * H; n++) texels[k][n] = value[k];
  D3D11_TEXTURE2D_DESC d = {W, H, 1, 1, DXGI_FORMAT_R32_FLOAT, {1, 0}, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0};
  for (int k = 0; k < 2; k++) { D3D11_SUBRESOURCE_DATA init = {texels[k], 4 * W, 0}; check(ID3D11Device_CreateTexture2D(dev, &d, &init, &from[k]), "CreateTexture2D"); }
  t = texture(DXGI_FORMAT_R32_FLOAT, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET | D3D11_BIND_UNORDERED_ACCESS);
  half = texture(DXGI_FORMAT_R16_FLOAT, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET);
  d.Usage = D3D11_USAGE_DEFAULT; d.Format = DXGI_FORMAT_R16_FLOAT; d.SampleDesc.Count = 4; d.BindFlags = D3D11_BIND_RENDER_TARGET; check(ID3D11Device_CreateTexture2D(dev, &d, 0, &many), "CreateTexture2D");
  d.Format = DXGI_FORMAT_R32_FLOAT; d.SampleDesc.Count = 1; d.Width = 2 * W; d.Height = 2 * H; d.MipLevels = 2; d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE; d.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS; check(ID3D11Device_CreateTexture2D(dev, &d, 0, &levels), "CreateTexture2D");
  ID3D11RenderTargetView *target, *many_target, *level_target; ID3D11UnorderedAccessView *storage; ID3D11ShaderResourceView *read, *half_read, *all_levels, *second;
  check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)t, 0, &target), "CreateRenderTargetView"); check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)many, 0, &many_target), "CreateRenderTargetView");
  D3D11_RENDER_TARGET_VIEW_DESC rd; memset(&rd, 0, sizeof rd); rd.Format = DXGI_FORMAT_R32_FLOAT; rd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D; check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)levels, &rd, &level_target), "CreateRenderTargetView");
  check(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)t, 0, &storage), "CreateUnorderedAccessView");
  check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)t, 0, &read), "CreateShaderResourceView"); check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)half, 0, &half_read), "CreateShaderResourceView"); check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)levels, 0, &all_levels), "CreateShaderResourceView");
  D3D11_SHADER_RESOURCE_VIEW_DESC vd; memset(&vd, 0, sizeof vd); vd.Format = DXGI_FORMAT_R32_FLOAT; vd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; vd.Texture2D.MostDetailedMip = 1; vd.Texture2D.MipLevels = 1; check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)levels, &vd, &second), "CreateShaderResourceView");
  ID3D11ComputeShader *cs = compare_shader('c', 0), *store[2] = {compare_shader('s', value[0]), compare_shader('s', value[1])}; ID3D11PixelShader *ps[2] = {constant_colour(value[0]), constant_colour(value[1])};
  D3D11_VIEWPORT vp = {0, 0, W, H, 0, 1}; ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp); ID3D11DeviceContext_OMSetDepthStencilState(ctx, 0, 0);
  for (int w = 0; w < WAYS; w++) {
    static float got[4 * W * H]; int right[3] = {0, 0, 0};
    for (int k = 0; k < 3; k++) {
      const float v = value[k], four[4] = {v, v, v, v}; const D3D11_BOX box = {0, 0, 0, W, H, 1}; ID3D11ShaderResourceView *srv = w == RESOLVED ? half_read : w == LEVELS ? second : read;
      switch (w) {
        case CPU: ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)t, 0, 0, texels[k], 4 * W, 0); break;
        case COPIED: ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)t, (ID3D11Resource *)from[k & 1]); break;
        case PART_COPIED: ID3D11DeviceContext_CopySubresourceRegion(ctx, (ID3D11Resource *)t, 0, 0, 0, 0, (ID3D11Resource *)from[k & 1], 0, &box); break;
        case CLEARED: ID3D11DeviceContext_ClearRenderTargetView(ctx, target, four); break;
        case DRAWN: ID3D11DeviceContext_PSSetShader(ctx, ps[k & 1], 0, 0); ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &target, 0); ID3D11DeviceContext_Draw(ctx, 3, 0); ID3D11DeviceContext_OMSetRenderTargets(ctx, 0, 0, 0); break;
        case STORED: dispatch(store[k & 1], storage); break;
        case CLEARED_STORAGE: ID3D11DeviceContext_ClearUnorderedAccessViewFloat(ctx, storage, four); break;
        case RESOLVED: ID3D11DeviceContext_ClearRenderTargetView(ctx, many_target, four); ID3D11DeviceContext_ResolveSubresource(ctx, (ID3D11Resource *)half, 0, (ID3D11Resource *)many, 0, DXGI_FORMAT_R16_FLOAT); break;
        default: ID3D11DeviceContext_ClearRenderTargetView(ctx, level_target, four); ID3D11DeviceContext_GenerateMips(ctx, all_levels); break;
      }
      ID3D11DeviceContext_CSSetShaderResources(ctx, 0, 1, &srv); dispatch(cs, result_view[0]); ID3D11DeviceContext_CSSetShaderResources(ctx, 0, 1, &none);
      read_back(result[0], DXGI_FORMAT_R32G32B32A32_FLOAT, 16, (unsigned char *)got); for (int n = 0; n < W * H; n++) right[k] += got[4 * n] == (v >= 0.5f);
    }
    printf("views: gpu floats compared as depths, written by %s: %d of 64 texels right, %d written again, %d once more\n", way[w], right[0], right[1], right[2]);
  }
  ID3D11RenderTargetView_Release(target); ID3D11RenderTargetView_Release(many_target); ID3D11RenderTargetView_Release(level_target); ID3D11UnorderedAccessView_Release(storage);
  ID3D11ShaderResourceView_Release(read); ID3D11ShaderResourceView_Release(half_read); ID3D11ShaderResourceView_Release(all_levels); ID3D11ShaderResourceView_Release(second);
  ID3D11Texture2D_Release(t); ID3D11Texture2D_Release(half); ID3D11Texture2D_Release(many); ID3D11Texture2D_Release(levels); for (int k = 0; k < 2; k++) ID3D11Texture2D_Release(from[k]);
}
// how many of the 64 texels a view gives as words[] has them: loaded (how 0 floats, 1 integers) or filtered (2)
static int right_through(ID3D11Texture2D *t, DXGI_FORMAT f, int how, const u32 *words, float off) {
  static u32 got[4 * W * H]; int right = 0;
  through(t, f, how, got);
  for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
    u32 a[4], b[4]; int ok = 1; const u32 *g = got + 4 * (y * W + x);
    seen(f, words[y * W + x], a); seen(f, words[y * W + (x < W - 1 ? x + 1 : x)], b);
    for (int k = 0; k < 4; k++) {
      float p, q, r; memcpy(&p, &a[k], 4); memcpy(&q, &b[k], 4); memcpy(&r, &g[k], 4);
      if (how == 2) ok &= fabsf(r - (p + q) / 2) <= 0.002f * (fabsf(p) + fabsf(q)) + 1e-6f;
      else ok &= how == 1 ? g[k] == a[k] : fabsf(r - p) <= off;
    }
    right += ok;
  }
  return right;
}

int main(void) {
  static const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0}; D3D_FEATURE_LEVEL level;
  static const float corners[12] = {-1, -1, 0, 1, 3, -1, 0, 1, -1, 3, 0, 1}, clear[4] = {0, 0, 0, 0}; static unsigned char got[W * H * 16];
  check(D3D11CreateDevice(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, levels, 1, D3D11_SDK_VERSION, &dev, &level, &ctx), "D3D11CreateDevice");
  D3D11_BUFFER_DESC bd = {sizeof corners, D3D11_USAGE_DEFAULT, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0}; D3D11_SUBRESOURCE_DATA init = {corners, 0, 0}; ID3D11Buffer *vb;
  check(ID3D11Device_CreateBuffer(dev, &bd, &init, &vb), "CreateBuffer");
  D3D11_RASTERIZER_DESC rd = {0}; ID3D11RasterizerState *rs; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE;
  check(ID3D11Device_CreateRasterizerState(dev, &rd, &rs), "CreateRasterizerState");
  ID3D11Texture2D *target = texture(DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET); ID3D11RenderTargetView *rtv;
  check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)target, 0, &rtv), "CreateRenderTargetView");
  // t0: four texels, 64 and 192 by turns: 128 in the middle with a linear filter; cb0: a half
  static const unsigned char four[16] = {64, 64, 64, 64, 192, 192, 192, 192, 192, 192, 192, 192, 64, 64, 64, 64}; static const float halves[4] = {0.5f, 0.5f, 0.5f, 0.5f};
  D3D11_TEXTURE2D_DESC td = {2, 2, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0}; D3D11_SUBRESOURCE_DATA ti = {four, 8, 0}, ci = {halves, 0, 0};
  ID3D11Texture2D *small; ID3D11ShaderResourceView *srv; ID3D11SamplerState *sampler; ID3D11Buffer *cb; D3D11_BUFFER_DESC cd = {sizeof halves, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0};
  D3D11_SAMPLER_DESC sd = {0}; sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; sd.ComparisonFunc = D3D11_COMPARISON_NEVER; sd.MaxAnisotropy = 1; sd.MaxLOD = D3D11_FLOAT32_MAX;
  check(ID3D11Device_CreateTexture2D(dev, &td, &ti, &small), "CreateTexture2D"); check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)small, 0, &srv), "CreateShaderResourceView");
  check(ID3D11Device_CreateSamplerState(dev, &sd, &sampler), "CreateSamplerState"); check(ID3D11Device_CreateBuffer(dev, &cd, &ci, &cb), "CreateBuffer");
  ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &srv); ID3D11DeviceContext_PSSetSamplers(ctx, 0, 1, &sampler); ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &cb);
  UINT stride = 16, zero = 0; D3D11_VIEWPORT vp = {0, 0, W, H, 0, 1};
  ID3D11DeviceContext_VSSetShader(ctx, vertex_shader(), 0, 0); ID3D11DeviceContext_PSSetShader(ctx, pixel_shader(), 0, 0);
  ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &zero); ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  ID3D11DeviceContext_RSSetState(ctx, rs); ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);

  // ---- a pixel shader's stores ----
  for (unsigned i = 0; i < sizeof written / sizeof written[0]; i++) {
    ID3D11Texture2D *t = texture(written[i].format, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS); ID3D11UnorderedAccessView *uav, *none = 0; int right = 0, drawn = 0;
    check(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)t, 0, &uav), "CreateUnorderedAccessView");
    ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, clear);
    ID3D11DeviceContext_OMSetRenderTargetsAndUnorderedAccessViews(ctx, 1, &rtv, 0, 1, 1, &uav, 0);
    ID3D11DeviceContext_Draw(ctx, 3, 0);
    ID3D11DeviceContext_OMSetRenderTargetsAndUnorderedAccessViews(ctx, 1, &rtv, 0, 1, 1, &none, 0);
    read_back(t, written[i].format, written[i].texel, got);
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
      const float want[4] = {(float)x / 16, (float)y / 4, 0.5f, 1}; float a[4]; int n = texel_of(written[i].format, got + (y * W + x) * (int)written[i].texel, a), ok = 1;
      for (int k = 0; k < n; k++) ok &= fabsf(a[k] - want[k]) <= 0.0021f;
      right += ok;
    }
    read_back(target, DXGI_FORMAT_R8G8B8A8_UNORM, 4, got);
    for (int k = 0; k < W * H; k++) drawn += got[4 * k] == 64;
    printf("views: gpu a pixel shader writes %s: %d of 64 texels right, %d pixels drawn\n", written[i].name, right, drawn);
    ID3D11UnorderedAccessView_Release(uav); ID3D11Texture2D_Release(t);
  }

  // ---- a compute shader's integers in a texture of another format ----
  static const struct { const char *name; DXGI_FORMAT format; } typeless[] = {
    {"R16G16_TYPELESS", DXGI_FORMAT_R16G16_TYPELESS}, {"R8G8B8A8_TYPELESS", DXGI_FORMAT_R8G8B8A8_TYPELESS}, {"R10G10B10A2_TYPELESS", DXGI_FORMAT_R10G10B10A2_TYPELESS}, {"R32_TYPELESS", DXGI_FORMAT_R32_TYPELESS},
  };
  ID3D11ComputeShader *store = compute_shader('s', 0), *more = compute_shader('r', 0), *add = compute_shader('a', 0), *add_array = compute_shader('a', 1);
  D3D11_UNORDERED_ACCESS_VIEW_DESC ud; u32 words[W * H];
  for (unsigned i = 0; i < sizeof typeless / sizeof typeless[0]; i++) {
    ID3D11Texture2D *t = texture(typeless[i].format, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS); ID3D11UnorderedAccessView *uav; int right[3] = {0};
    memset(&ud, 0, sizeof ud); ud.Format = DXGI_FORMAT_R32_UINT; ud.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;
    check(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)t, &ud, &uav), "CreateUnorderedAccessView");
    // stored, then read and stored, then added to: each on what the one before left
    ID3D11ComputeShader *steps[3] = {store, more, add};
    for (int k = 0; k < 3; k++) {
      dispatch(steps[k], uav); read_back(t, typeless[i].format, 4, (unsigned char *)words);
      for (u32 y = 0; y < H; y++) for (u32 x = 0; x < W; x++) right[k] += words[y * W + x] == (k < 2 ? value(x, y) + (u32)k : 2 * value(x, y) + 1);
    }
    printf("views: gpu a compute shader's R32_UINT view of %s: %d of 64 texels right stored, %d read and stored, %d added to\n", typeless[i].name, right[0], right[1], right[2]);
    ID3D11UnorderedAccessView_Release(uav); ID3D11Texture2D_Release(t);
  }
  // ---- a view of another kind of number than the shader's ----
  {
    ID3D11ComputeShader *constant = compute_shader('n', 0), *numbers = view_shader('w', 0);
    static const struct { const char *name; DXGI_FORMAT format; } kinds[] = {{"R32_FLOAT", DXGI_FORMAT_R32_FLOAT}, {"R32_SINT", DXGI_FORMAT_R32_SINT}};
    for (int i = 0; i < 2; i++) {
      ID3D11Texture2D *t = texture(kinds[i].format, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS); ID3D11UnorderedAccessView *uav; int right[3] = {0};
      check(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)t, 0, &uav), "CreateUnorderedAccessView");
      ID3D11ComputeShader *steps[3] = {store, more, constant};
      for (int k = 0; k < 3; k++) {
        dispatch(steps[k], uav); read_back(t, kinds[i].format, 4, (unsigned char *)words);
        // (the bits of a NaN may be another NaN's)
        for (u32 n = 0; n < W * H; n++) right[k] += k < 2 ? words[n] == value(n % W, n / W) + (u32)k : i ? words[n] == 0xffffffffu : (words[n] & 0x7fffffff) > 0x7f800000;
      }
      printf("views: gpu a compute shader's unsigned integers in %s: %d of 64 texels right stored, %d read and stored, %d of a constant\n", kinds[i].name, right[0], right[1], right[2]);
      ID3D11UnorderedAccessView_Release(uav); ID3D11Texture2D_Release(t);
    }
    // floats in a texture of integers, by a compute shader and by the pixel shader
    for (int pixel = 0; pixel < 2; pixel++) {
      ID3D11Texture2D *t = texture(DXGI_FORMAT_R32G32B32A32_UINT, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS); ID3D11UnorderedAccessView *uav, *none = 0; int right = 0;
      check(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)t, 0, &uav), "CreateUnorderedAccessView");
      if (pixel) { ID3D11DeviceContext_OMSetRenderTargetsAndUnorderedAccessViews(ctx, 1, &rtv, 0, 1, 1, &uav, 0); ID3D11DeviceContext_Draw(ctx, 3, 0); ID3D11DeviceContext_OMSetRenderTargetsAndUnorderedAccessViews(ctx, 1, &rtv, 0, 1, 1, &none, 0); }
      else dispatch(numbers, uav);
      read_back(t, DXGI_FORMAT_R32G32B32A32_UINT, 16, got);
      for (int n = 0; n < W * H; n++) { float a[4]; memcpy(a, got + 16 * n, 16); right += fabsf(a[0] - (float)(n % W) / 16) <= 1e-6f && fabsf(a[1] - (float)(n / W) / 4) <= 1e-6f && a[2] == 0.5f && a[3] == 1; }
      printf("views: gpu a %s shader's floats in R32G32B32A32_UINT: %d of 64 texels right\n", pixel ? "pixel" : "compute", right);
      ID3D11UnorderedAccessView_Release(uav); ID3D11Texture2D_Release(t);
    }
  }
  // the pixel shader's output, 64/255 in floats, in a target of integers; what it stores at the same time, floats in integers too
  for (int i = 0; i < 2; i++) {
    const DXGI_FORMAT f = i ? DXGI_FORMAT_R32_SINT : DXGI_FORMAT_R32_UINT; ID3D11Texture2D *t = texture(f, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET), *u = texture(DXGI_FORMAT_R32G32B32A32_UINT, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS);
    ID3D11RenderTargetView *whole; ID3D11UnorderedAccessView *uav, *none = 0; int right = 0, stored = 0;
    check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)t, 0, &whole), "CreateRenderTargetView"); check(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)u, 0, &uav), "CreateUnorderedAccessView");
    ID3D11DeviceContext_ClearRenderTargetView(ctx, whole, clear); ID3D11DeviceContext_OMSetRenderTargetsAndUnorderedAccessViews(ctx, 1, &whole, 0, 1, 1, &uav, 0); ID3D11DeviceContext_Draw(ctx, 3, 0);
    ID3D11DeviceContext_OMSetRenderTargetsAndUnorderedAccessViews(ctx, 1, &rtv, 0, 1, 1, &none, 0);
    read_back(t, f, 4, (unsigned char *)words); for (int n = 0; n < W * H; n++) { float a; memcpy(&a, words + n, 4); right += fabsf(a - 64.0f / 255) <= 0.002f; }
    read_back(u, DXGI_FORMAT_R32G32B32A32_UINT, 16, got); for (int n = 0; n < W * H; n++) { float a[4]; memcpy(a, got + 16 * n, 16); stored += fabsf(a[0] - (float)(n % W) / 16) <= 1e-6f && a[2] == 0.5f; }
    printf("views: gpu a pixel shader's floats into a target of %s: %d of 64 texels right, %d stored beside it\n", i ? "R32_SINT" : "R32_UINT", right, stored);
    ID3D11RenderTargetView_Release(whole); ID3D11UnorderedAccessView_Release(uav); ID3D11Texture2D_Release(t); ID3D11Texture2D_Release(u);
  }
  // the second of two levels, and the second of three slices, each added to twice; nothing else changes
  for (int array = 0; array < 2; array++) {
    D3D11_TEXTURE2D_DESC d = {array ? W : 2 * W, array ? H : 2 * H, array ? 1 : 2, array ? 3 : 1, DXGI_FORMAT_R32_UINT, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, 0}; ID3D11Texture2D *t, *back;
    static const u32 zeros[4 * W * H]; D3D11_SUBRESOURCE_DATA init3[3] = {{zeros, 8 * W, 0}, {zeros, 8 * W, 0}, {zeros, 8 * W, 0}}; ID3D11UnorderedAccessView *uav; int right = 0, kept = 0;
    check(ID3D11Device_CreateTexture2D(dev, &d, init3, &t), "CreateTexture2D");
    memset(&ud, 0, sizeof ud); ud.Format = DXGI_FORMAT_R32_UINT;
    if (array) { ud.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2DARRAY; ud.Texture2DArray.FirstArraySlice = 1; ud.Texture2DArray.ArraySize = 1; }
    else { ud.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D; ud.Texture2D.MipSlice = 1; }
    check(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)t, &ud, &uav), "CreateUnorderedAccessView");
    dispatch(array ? add_array : add, uav); dispatch(array ? add_array : add, uav);
    d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ; check(ID3D11Device_CreateTexture2D(dev, &d, 0, &back), "CreateTexture2D");
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)back, (ID3D11Resource *)t);
    for (UINT sub = 0; sub < (array ? 3u : 2u); sub++) {
      D3D11_MAPPED_SUBRESOURCE m; u32 w = array || sub ? W : 2 * W, h = array || sub ? H : 2 * H;
      check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)back, sub, D3D11_MAP_READ, 0, &m), "Map");
      for (u32 y = 0; y < h; y++) for (u32 x = 0; x < w; x++) { u32 v = ((u32 *)((char *)m.pData + y * m.RowPitch))[x]; if (sub == 1) right += v == 2 * value(x, y); else kept += v == 0; }
      ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)back, sub);
    }
    printf("views: gpu two atomic additions to %s: %d of 64 texels right, %d of %d others kept\n", array ? "a slice of an array" : "a level", right, kept, array ? 128 : 256);
    ID3D11UnorderedAccessView_Release(uav); ID3D11Texture2D_Release(back); ID3D11Texture2D_Release(t);
  }

  // ---- bits written as R32_UINT, read through views of other formats ----
  static const struct { const char *name; DXGI_FORMAT of, view; int whole; } views[] = {
    {"R16G16_UNORM", DXGI_FORMAT_R16G16_TYPELESS, DXGI_FORMAT_R16G16_UNORM, 0}, {"R16G16_FLOAT", DXGI_FORMAT_R16G16_TYPELESS, DXGI_FORMAT_R16G16_FLOAT, 0}, {"R16G16_UINT", DXGI_FORMAT_R16G16_TYPELESS, DXGI_FORMAT_R16G16_UINT, 1},
    {"R8G8B8A8_UNORM", DXGI_FORMAT_R8G8B8A8_TYPELESS, DXGI_FORMAT_R8G8B8A8_UNORM, 0}, {"R8G8B8A8_UINT", DXGI_FORMAT_R8G8B8A8_TYPELESS, DXGI_FORMAT_R8G8B8A8_UINT, 1},
    {"R10G10B10A2_UNORM", DXGI_FORMAT_R10G10B10A2_TYPELESS, DXGI_FORMAT_R10G10B10A2_UNORM, 0}, {"R10G10B10A2_UINT", DXGI_FORMAT_R10G10B10A2_TYPELESS, DXGI_FORMAT_R10G10B10A2_UINT, 1},
    {"R32_FLOAT", DXGI_FORMAT_R32_TYPELESS, DXGI_FORMAT_R32_FLOAT, 0}, {"R32_UINT", DXGI_FORMAT_R32_TYPELESS, DXGI_FORMAT_R32_UINT, 1},
  };
  look[0] = view_shader('f', 0); look[1] = view_shader('u', 0); look[2] = view_shader('f', 1); ID3D11DeviceContext_CSSetSamplers(ctx, 0, 1, &sampler);
  for (int k = 0; k < 2; k++) { result[k] = texture(k ? DXGI_FORMAT_R32G32B32A32_UINT : DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS); check(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)result[k], 0, &result_view[k]), "CreateUnorderedAccessView"); }
  ID3D11ComputeShader *ends = compute_shader('e', 0), *floats = view_shader('w', 0); u32 end_words[W * H];
  for (u32 k = 0; k < W * H; k++) { words[k] = value(k % W, k / W); end_words[k] = k & 1 ? 0xffff0000u : 0x0000ffffu; }
  memset(&ud, 0, sizeof ud); ud.Format = DXGI_FORMAT_R32_UINT; ud.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;
  for (unsigned i = 0; i < sizeof views / sizeof views[0]; i++) {
    ID3D11Texture2D *t = texture(views[i].of, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE); ID3D11UnorderedAccessView *uav; int again;
    check(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)t, &ud, &uav), "CreateUnorderedAccessView");
    dispatch(store, uav);
    printf("views: gpu read as %s: %d of 64 texels right", views[i].name, right_through(t, views[i].view, views[i].whole, words, 1e-6f));
    if (!views[i].whole) printf(", %d filtered", right_through(t, views[i].view, 2, words, 0));
    // written again: the ends of the 16-bit range, exactly 0 and 1 (not as floats: some would be no numbers)
    if (views[i].view != DXGI_FORMAT_R16G16_FLOAT && views[i].view != DXGI_FORMAT_R32_FLOAT) { dispatch(ends, uav); again = right_through(t, views[i].view, views[i].whole, end_words, 0); printf(", %d written again", again); }
    printf("\n"); ID3D11UnorderedAccessView_Release(uav); ID3D11Texture2D_Release(t);
  }
  // read as integers, written as floats by a shader, read as integers again
  { ID3D11Texture2D *t = texture(DXGI_FORMAT_R8G8B8A8_TYPELESS, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE); ID3D11UnorderedAccessView *uav, *uav_floats; int first, right = 0; static u32 got4[4 * W * H];
    check(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)t, &ud, &uav), "CreateUnorderedAccessView");
    ud.Format = DXGI_FORMAT_R8G8B8A8_UNORM; check(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)t, &ud, &uav_floats), "CreateUnorderedAccessView");
    dispatch(store, uav); first = right_through(t, DXGI_FORMAT_R8G8B8A8_UINT, 1, words, 0);
    dispatch(floats, uav_floats); through(t, DXGI_FORMAT_R8G8B8A8_UINT, 1, got4);
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) { const u32 *g = got4 + 4 * (y * W + x); right += abs((int)g[0] - (int)(x * 255.0f / 16 + 0.5f)) <= 1 && abs((int)g[1] - (int)(y * 255.0f / 4 + 0.5f)) <= 1 && g[2] - 127 <= 1 && g[3] == 255; }
    printf("views: gpu integers of a texture: %d of 64 texels right, %d after a shader wrote it as floats\n", first, right); }
  // a depth buffer's stencil, in the view's green, cleared to two values
  { D3D11_DEPTH_STENCIL_VIEW_DESC dd; ID3D11DepthStencilView *dsv; ID3D11Texture2D *t = texture(DXGI_FORMAT_R24G8_TYPELESS, D3D11_USAGE_DEFAULT, D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE); static u32 got4[4 * W * H]; int right[2] = {0, 0};
    memset(&dd, 0, sizeof dd); dd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT; dd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D; check(ID3D11Device_CreateDepthStencilView(dev, (ID3D11Resource *)t, &dd, &dsv), "CreateDepthStencilView");
    for (int k = 0; k < 2; k++) {
      ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 0.5f, k ? 0xa5 : 0x5a); through(t, DXGI_FORMAT_X24_TYPELESS_G8_UINT, 1, got4);
      for (int i = 0; i < W * H; i++) right[k] += got4[4 * i] == 0 && got4[4 * i + 1] == (k ? 0xa5u : 0x5au);
    }
    printf("views: gpu a stencil: %d of 64 texels right, %d after another clear\n", right[0], right[1]); }
  constants();
  depth_parts();
  depth_in_place();
  floats_compared();
  blocks();
  volume();
  shapes();
  printf("views: done\n"); fflush(stdout);
  return 0;
}
