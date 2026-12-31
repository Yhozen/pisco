// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-typed/typed.c: Direct3D 11's typed buffers (Buffer<float>, RWBuffer<uint4>), whose elements are what
// the view bound says: its format, its first element and how many. A Windows program of our own that writes its
// compute shaders itself (../d3d11-many/sm4.h): no shader compiler, no game file.
//   - each format read: a view of 10 elements, the first the 3rd, of a buffer of 4,096 bytes, read at 16 indices and
//     asked for its length. Past the 10th a component the format has is 0; one it lacks is 0, the fourth 1
//   - each format written, at 16 indices of such a view: what is before and after it stays, also in the same word
//   - an integer format read and written by a shader of the other integers (a view of R32_UINT for a Buffer<int>, as
//     Unreal Engine binds one): the format says how an element is read, and the shader has its bits
//   - a draw whose vertex shader and pixel shader each read a typed buffer at t0, through views of different formats:
//     each stage has its own views in Direct3D 11
//   - RWBuffer<uint> with an atomic addition at 16 indices of a view of 8, then read by the same shader's kind
//   - R32G32B32_UINT, whose 12 bytes do not divide a buffer's 4,096, read after each of three writes in one batch: of a
//     dynamic buffer (Map with DISCARD) and of a default one (UpdateSubresource). Each write goes to another copy of the
//     buffer, and the view is of the one written last
//   - 16 buffers of 12 to 192 bytes with their data, eight default ones and eight immutable, read side by side: they share
//     one buffer of the back end's (rt/windows/d3d11.c, in_slabs). Then a word of one is written, one is copied into another
//     (WebGPU copies within no buffer), one into itself, and all are read again; and once more after half of them were let
//     go and as many made. Eight more, by turns raw ones and structures of 48 bytes, which do not divide 256
//   - 480 draws with one pipeline state and one slot, each of a buffer made before it, the one before let go, the format
//     another at every fourth: a view's format is part of a pipeline, and the one of the draw before is not this one's
//   - 16 draws of one format whose pixel shader has 12 constant buffers, as many as a stage may have in WebGPU: there is
//     none left to say where a view's elements are, so that is part of the pipeline as well. The views begin at eight
//     places, two at each, which end at another byte of a word
// The buffers are read back and compared with what this program works out by itself. A line a format (" gpu ": Node's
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
static void check(HRESULT hr, const char *what) {
  if (FAILED(hr)) { printf("typed: %s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
}
static ID3D11Device *dev; static ID3D11DeviceContext *ctx;

// ---- the formats: the class ('f' float, 'h' half, 's' the small floats of R11G11B10, 'n' unorm, 'm' snorm, 'u', 'i'),
// each component's bits, whether red and blue change places
typedef struct { const char *name; DXGI_FORMAT format; char cls; int bits[4]; int swap; } Format;
#define F(n, c, ...) {#n, DXGI_FORMAT_##n, c, {__VA_ARGS__}, 0}
static const Format formats[] = {
  F(R32_FLOAT, 'f', 32), F(R32G32_FLOAT, 'f', 32, 32), F(R32G32B32_FLOAT, 'f', 32, 32, 32), F(R32G32B32A32_FLOAT, 'f', 32, 32, 32, 32),
  F(R16_FLOAT, 'h', 16), F(R16G16_FLOAT, 'h', 16, 16), F(R16G16B16A16_FLOAT, 'h', 16, 16, 16, 16), F(R11G11B10_FLOAT, 's', 11, 11, 10),
  F(R8_UNORM, 'n', 8), F(R8G8_UNORM, 'n', 8, 8), F(R8G8B8A8_UNORM, 'n', 8, 8, 8, 8), {"B8G8R8A8_UNORM", DXGI_FORMAT_B8G8R8A8_UNORM, 'n', {8, 8, 8, 8}, 1},
  F(R16_UNORM, 'n', 16), F(R16G16_UNORM, 'n', 16, 16), F(R16G16B16A16_UNORM, 'n', 16, 16, 16, 16), F(R10G10B10A2_UNORM, 'n', 10, 10, 10, 2),
  F(R8_SNORM, 'm', 8), F(R8G8B8A8_SNORM, 'm', 8, 8, 8, 8), F(R16G16_SNORM, 'm', 16, 16), F(R16G16B16A16_SNORM, 'm', 16, 16, 16, 16),
  F(R32_UINT, 'u', 32), F(R32G32_UINT, 'u', 32, 32), F(R32G32B32_UINT, 'u', 32, 32, 32), F(R32G32B32A32_UINT, 'u', 32, 32, 32, 32),
  F(R16_UINT, 'u', 16), F(R16G16_UINT, 'u', 16, 16), F(R16G16B16A16_UINT, 'u', 16, 16, 16, 16), F(R8_UINT, 'u', 8), F(R8G8B8A8_UINT, 'u', 8, 8, 8, 8), F(R10G10B10A2_UINT, 'u', 10, 10, 10, 2),
  F(R32_SINT, 'i', 32), F(R32G32B32A32_SINT, 'i', 32, 32, 32, 32), F(R16G16_SINT, 'i', 16, 16), F(R8_SINT, 'i', 8), F(R8G8B8A8_SINT, 'i', 8, 8, 8, 8),
};
static int bits_of(const Format *f) { return f->bits[0] + f->bits[1] + f->bits[2] + f->bits[3]; }
static char kind_of(const Format *f) { return f->cls == 'u' || f->cls == 'i' ? f->cls : 'f'; }
static u32 as_u32(float f) { u32 u; memcpy(&u, &f, 4); return u; }
static float as_float(u32 u) { float f; memcpy(&f, &u, 4); return f; }
// a float of 5 bits of exponent and `m` of mantissa (no infinity or NaN here), and back (exact numbers only)
static float small_float(u32 v, int m) { int e = (int)(v >> m) & 31; float x = (float)(v & ((1u << m) - 1)) / (float)(1u << m); return e ? ldexpf(1 + x, e - 15) : ldexpf(x, -14); }
static u32 to_small(float f, int m) { int e; if (f == 0) return 0; float x = frexpf(f, &e); return (u32)(e + 14) << m | (u32)((2 * x - 1) * (float)(1u << m)); }
static u32 field(const unsigned char *p, int at, int bits) { unsigned long long w; memcpy(&w, p + at / 32 * 4, 8); return (u32)(w >> at % 32) & (bits == 32 ? ~0u : (1u << bits) - 1); }
static int sign(u32 v, int bits) { return bits == 32 ? (int)v : (int)(v << (32 - bits)) >> (32 - bits); }
static int component(const Format *f, int c) { return f->swap && c != 1 && c != 3 ? 2 - c : c; }
// element's four words as a shader has them (p NULL: past the end)
static void decode(const Format *f, const unsigned char *p, u32 out[4]) {
  int at = 0;
  out[0] = out[1] = out[2] = 0; out[3] = kind_of(f) == 'f' ? as_u32(1) : 1;
  for (int c = 0; c < 4 && f->bits[c]; at += f->bits[c++]) {
    int b = f->bits[c]; u32 v = 0, *o = &out[component(f, c)];
    if (!p) { *o = 0; continue; }
    v = field(p, at, b);
    switch (f->cls) {
      case 'h': *o = as_u32((v & 0x8000 ? -1 : 1) * small_float(v & 0x7fff, 10)); break;
      case 's': *o = as_u32(small_float(v, b - 5)); break;
      case 'n': *o = as_u32((float)v / (float)((1u << b) - 1)); break;
      case 'm': { float x = (float)sign(v, b) / (float)((1 << (b - 1)) - 1); *o = as_u32(x < -1 ? -1 : x); break; }
      case 'i': *o = (u32)sign(v, b); break;
      default: *o = v;
    }
  }
}
// the element a shader's four words are stored as
static void encode(const Format *f, const u32 in[4], unsigned char *p) {
  u32 w[4] = {0}; int at = 0;
  for (int c = 0; c < 4 && f->bits[c]; at += f->bits[c++]) {
    int b = f->bits[c]; u32 v = in[component(f, c)], most = b == 32 ? ~0u : (1u << b) - 1; float x = as_float(v);
    switch (f->cls) {
      case 'h': v = to_small(x, 10); break;
      case 's': v = to_small(x, b - 5); break;
      case 'n': v = (u32)((x > 1 ? 1 : x) * (float)most + 0.5f); break;
      case 'm': v = (u32)(int)floorf((x > 1 ? 1 : x) * (float)(most >> 1) + 0.5f) & most; break;
      case 'i': { int s = (int)v, top = (int)(most >> 1); v = (u32)(s > top ? top : s < -top - 1 ? -top - 1 : s) & most; break; }
      default: v = v > most ? most : v;
    }
    w[at / 32] |= v << at % 32;
  }
  memcpy(p, w, (size_t)bits_of(f) / 8);
}
static int same(u32 a, u32 b, int is_float) { return a == b || (is_float && fabsf(as_float(a) - as_float(b)) <= 1e-6f); }

// ---- the shaders (compute, 5.0): v is the thread's index ----
enum { T_IMM = 4, T_UAV = 30, T_THREAD = 32, OP_IADD = 30, OP_IMAD = 35, OP_ISHL = 41, OP_LD = 45, OP_UTOF = 86, DCL_GLOBAL = 106, OP_BUFINFO = 121, OP_FTOI = 27,
       DCL_GROUP = 155, DCL_UAV_TYPED = 156, DCL_UAV_RAW = 157, OP_LD_UAV = 163, OP_STORE_UAV = 164, OP_STORE_RAW = 166, OP_ATOMIC_IADD = 173,
       DCL_READ_RAW = 161, DCL_READ_ITEMS = 162, OP_LD_RAW = 165, OP_LD_ITEM = 167 };
static u32 type_of(char kind) { return kind == 'u' ? 0x4444 : kind == 'i' ? 0x3333 : 0x5555; }
static void thread(Sm4 *s) { sm4_word(s, 0x00020006); }   // vThreadID.xxxx
static void begin(Sm4 *s, int typed, char kind) {
  memset(s, 0, sizeof *s); sm4_begin(s, 0); s->w[0] = 0x00050050;
  sm4_op(s, DCL_GLOBAL | 1 << 11);
  if (typed == T_TEXTURE) { sm4_op(s, DCL_TEXTURE | 1 << 11); sm4_reg(s, T_TEXTURE, 0); sm4_word(s, type_of(kind)); }
  if (typed == T_UAV) { sm4_op(s, DCL_UAV_TYPED | 1 << 11); sm4_reg(s, T_UAV, 1); sm4_word(s, type_of(kind)); }
}
static void rest(Sm4 *s) {
  sm4_op(s, DCL_INPUT); sm4_word(s, 0x00020012);
  sm4_dcl_temps(s, 2);
  sm4_op(s, DCL_GROUP); sm4_word(s, 16); sm4_word(s, 1); sm4_word(s, 1);
}
static void dcl_out(Sm4 *s) { sm4_op(s, DCL_UAV_RAW); sm4_reg(s, T_UAV, 0); }
// r0 to the raw buffer u0, 16 bytes a thread
static void put_r0(Sm4 *s) {
  sm4_op(s, OP_ISHL); sm4_dst(s, T_TEMP, 1, 1); thread(s); sm4_word(s, 0x4001); sm4_word(s, 4);
  sm4_op(s, OP_STORE_RAW); sm4_dst(s, T_UAV, 0, 15); sm4_one(s, T_TEMP, 1, 0); sm4_src(s, T_TEMP, 0, XYZW);
}
static ID3D11ComputeShader *made(Sm4 *s) {
  static unsigned char code[4096]; ID3D11ComputeShader *cs;
  sm4_op(s, OP_RET); sm4_end(s);
  unsigned n = dxbc_build(code, 0, 0, 0, 0, s);
  check(ID3D11Device_CreateComputeShader(dev, code, n, 0, &cs), "CreateComputeShader");
  return cs;
}
// t0's elements, and its length after them
static ID3D11ComputeShader *cs_read(char kind) {
  Sm4 s; begin(&s, T_TEXTURE, kind); dcl_out(&s); rest(&s);
  sm4_op(&s, OP_LD); sm4_dst(&s, T_TEMP, 0, 15); thread(&s); sm4_src(&s, T_TEXTURE, 0, XYZW);
  put_r0(&s);
  sm4_op(&s, OP_BUFINFO); sm4_dst(&s, T_TEMP, 0, 1); sm4_src(&s, T_TEXTURE, 0, XYZW);
  sm4_op(&s, OP_STORE_RAW); sm4_dst(&s, T_UAV, 0, 1); sm4_word(&s, 0x4001); sm4_word(&s, 256); sm4_one(&s, T_TEMP, 0, 0);
  return made(&s);
}
// t0's: the 16 bytes at 16 * v of a raw buffer (item 0), or the last 16 of structure v, of `item` bytes
static ID3D11ComputeShader *cs_read_items(u32 item) {
  Sm4 s; begin(&s, 0, 'u'); sm4_op(&s, item ? DCL_READ_ITEMS : DCL_READ_RAW); sm4_reg(&s, T_TEXTURE, 0); if (item) sm4_word(&s, item);
  dcl_out(&s); rest(&s);
  if (item) { sm4_op(&s, OP_LD_ITEM); sm4_dst(&s, T_TEMP, 0, 15); thread(&s); sm4_word(&s, 0x4001); sm4_word(&s, item - 16); sm4_src(&s, T_TEXTURE, 0, XYZW); }
  else { sm4_op(&s, OP_ISHL); sm4_dst(&s, T_TEMP, 1, 1); thread(&s); sm4_word(&s, 0x4001); sm4_word(&s, 4); sm4_op(&s, OP_LD_RAW); sm4_dst(&s, T_TEMP, 0, 15); sm4_one(&s, T_TEMP, 1, 0); sm4_src(&s, T_TEXTURE, 0, XYZW); }
  put_r0(&s);
  return made(&s);
}
// u1's elements written: v * 100 + (1, 2, 3, 4), or v / 16 + (0, 1/8, 1/4, 3/8)
static ID3D11ComputeShader *cs_write(char kind) {
  Sm4 s; begin(&s, T_UAV, kind); rest(&s);
  if (kind == 'f') {
    sm4_op(&s, OP_UTOF); sm4_dst(&s, T_TEMP, 0, 15); thread(&s);
    sm4_op(&s, OP_MAD); sm4_dst(&s, T_TEMP, 0, 15); sm4_src(&s, T_TEMP, 0, XYZW); sm4_imm4(&s, 0.0625f, 0.0625f, 0.0625f, 0.0625f); sm4_imm4(&s, 0, 0.125f, 0.25f, 0.375f);
  } else {
    sm4_op(&s, OP_IMAD); sm4_dst(&s, T_TEMP, 0, 15); thread(&s);
    sm4_word(&s, 0x4001); sm4_word(&s, 100); sm4_word(&s, 0x4002); for (u32 k = 1; k <= 4; k++) sm4_word(&s, k);
  }
  sm4_op(&s, OP_STORE_UAV); sm4_dst(&s, T_UAV, 1, 15); thread(&s); sm4_src(&s, T_TEMP, 0, XYZW);
  return made(&s);
}
static void written(char kind, u32 v, u32 out[4]) { for (u32 k = 0; k < 4; k++) out[k] = kind == 'f' ? as_u32((float)v * 0.0625f + 0.125f * (float)k) : v * 100 + k + 1; }
// 1000 + v added to u1's elements
static ID3D11ComputeShader *cs_add(void) {
  Sm4 s; begin(&s, T_UAV, 'u'); rest(&s);
  sm4_op(&s, OP_IADD); sm4_dst(&s, T_TEMP, 0, 1); thread(&s); sm4_word(&s, 0x4001); sm4_word(&s, 1000);
  sm4_op(&s, OP_ATOMIC_IADD); sm4_reg(&s, T_UAV, 1); thread(&s); sm4_one(&s, T_TEMP, 0, 0);
  return made(&s);
}
// u1's elements read as a UAV
static ID3D11ComputeShader *cs_read_uav(void) {
  Sm4 s; begin(&s, T_UAV, 'u'); dcl_out(&s); rest(&s);
  sm4_op(&s, OP_LD_UAV); sm4_dst(&s, T_TEMP, 0, 15); thread(&s); sm4_src(&s, T_UAV, 1, XYZW);
  put_r0(&s);
  return made(&s);
}

// a draw's: the position is t0's element at the vertex's number, the colour t0's element at the pixel's column
static ID3D11VertexShader *vs_read(void) {
  static const Sig in[] = {{"NUMBER", 0, 0, 0, 1, 1}}, out[] = {{"SV_Position", 0, 1, 0, 15, 15}}; static unsigned char code[2048];
  Sm4 s; memset(&s, 0, sizeof s); sm4_begin(&s, 1); ID3D11VertexShader *v; ID3D11InputLayout *l;
  sm4_op(&s, DCL_TEXTURE | 1 << 11); sm4_reg(&s, T_TEXTURE, 0); sm4_word(&s, type_of('f'));
  sm4_dcl_input(&s, 0, 1); sm4_dcl_position(&s, 0); sm4_dcl_temps(&s, 1);
  sm4_op(&s, OP_FTOI); sm4_dst(&s, T_TEMP, 0, 15); sm4_src(&s, T_IN, 0, 0);
  sm4_op(&s, OP_LD); sm4_dst(&s, T_OUT, 0, 15); sm4_src(&s, T_TEMP, 0, XYZW); sm4_src(&s, T_TEXTURE, 0, XYZW);
  sm4_op(&s, OP_RET); sm4_end(&s);
  unsigned n = dxbc_build(code, in, 1, out, 1, &s);
  check(ID3D11Device_CreateVertexShader(dev, code, n, 0, &v), "CreateVertexShader");
  D3D11_INPUT_ELEMENT_DESC e = {"NUMBER", 0, DXGI_FORMAT_R32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0};
  check(ID3D11Device_CreateInputLayout(dev, &e, 1, code, n, &l), "CreateInputLayout"); ID3D11DeviceContext_IASetInputLayout(ctx, l);
  return v;
}
// (order: the element's components as the target gets them, a swizzle; cbs: constant buffers, whose first is added)
static ID3D11PixelShader *ps_read(u32 order, u32 cbs) {
  static const Sig in[] = {{"SV_Position", 0, 1, 0, 15, 1}}, out[] = {{"SV_Target", 0, 0, 0, 15, 15}}; static unsigned char code[2048];
  Sm4 s; memset(&s, 0, sizeof s); sm4_begin(&s, 0); ID3D11PixelShader *p;
  for (u32 k = 0; k < cbs; k++) sm4_dcl_cb(&s, k, 1);
  sm4_op(&s, DCL_TEXTURE | 1 << 11); sm4_reg(&s, T_TEXTURE, 0); sm4_word(&s, type_of('f'));
  sm4_op(&s, DCL_INPUT_PS_SIV | 4 << 11); sm4_dst(&s, T_IN, 0, 1); sm4_word(&s, 1);
  sm4_dcl_output(&s, 0, 15); sm4_dcl_temps(&s, 1);
  sm4_op(&s, OP_FTOI); sm4_dst(&s, T_TEMP, 0, 15); sm4_src(&s, T_IN, 0, 0);
  sm4_op(&s, OP_LD); sm4_dst(&s, cbs ? T_TEMP : T_OUT, 0, 15); sm4_src(&s, T_TEMP, 0, XYZW); sm4_src(&s, T_TEXTURE, 0, order);
  for (u32 k = 0; k < cbs; k++) { sm4_op(&s, OP_ADD); sm4_dst(&s, k + 1 < cbs ? T_TEMP : T_OUT, 0, 15); sm4_src(&s, T_TEMP, 0, XYZW); sm4_cb(&s, k, 0, XYZW); }
  sm4_op(&s, OP_RET); sm4_end(&s);
  unsigned n = dxbc_build(code, in, 1, out, 1, &s);
  check(ID3D11Device_CreatePixelShader(dev, code, n, 0, &p), "CreatePixelShader");
  return p;
}

#define SIZE 4096
static unsigned char data[SIZE];
static ID3D11Buffer *buffer(UINT bind, UINT misc, const void *init) {
  D3D11_BUFFER_DESC d = {SIZE, D3D11_USAGE_DEFAULT, bind, 0, misc, 0}; D3D11_SUBRESOURCE_DATA i = {init, 0, 0}; ID3D11Buffer *b;
  check(ID3D11Device_CreateBuffer(dev, &d, init ? &i : 0, &b), "CreateBuffer"); return b;
}
static void read_back(ID3D11Buffer *b, unsigned char *to) {
  static ID3D11Buffer *staging; D3D11_MAPPED_SUBRESOURCE m;
  if (!staging) { D3D11_BUFFER_DESC d = {SIZE, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0, 0}; check(ID3D11Device_CreateBuffer(dev, &d, 0, &staging), "CreateBuffer (staging)"); }
  ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)staging, (ID3D11Resource *)b);
  check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, 0, &m), "Map");
  memcpy(to, m.pData, SIZE); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)staging, 0);
}
static ID3D11UnorderedAccessView *uav(ID3D11Buffer *b, DXGI_FORMAT format, UINT first, UINT count, UINT flags) {
  D3D11_UNORDERED_ACCESS_VIEW_DESC d = {0}; ID3D11UnorderedAccessView *v;
  d.Format = format; d.ViewDimension = D3D11_UAV_DIMENSION_BUFFER; d.Buffer.FirstElement = first; d.Buffer.NumElements = count; d.Buffer.Flags = flags;
  check(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)b, &d, &v), "CreateUnorderedAccessView"); return v;
}
static void run(ID3D11ComputeShader *cs, ID3D11ShaderResourceView *t0, ID3D11UnorderedAccessView *u0, ID3D11UnorderedAccessView *u1) {
  ID3D11UnorderedAccessView *u[2] = {u0, u1}, *no[2] = {0}; ID3D11ShaderResourceView *none = 0;
  ID3D11DeviceContext_CSSetShader(ctx, cs, 0, 0); ID3D11DeviceContext_CSSetShaderResources(ctx, 0, 1, &t0); ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 2, u, 0);
  ID3D11DeviceContext_Dispatch(ctx, 1, 1, 1);
  ID3D11DeviceContext_CSSetShaderResources(ctx, 0, 1, &none); ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 2, no, 0);
}

static ID3D11ShaderResourceView *srv_of(const void *init, DXGI_FORMAT format, UINT first, UINT count) {
  D3D11_SHADER_RESOURCE_VIEW_DESC d = {0}; ID3D11ShaderResourceView *v; d.Format = format; d.ViewDimension = D3D11_SRV_DIMENSION_BUFFER; d.Buffer.FirstElement = first; d.Buffer.NumElements = count;
  check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)buffer(D3D11_BIND_SHADER_RESOURCE, 0, init), &d, &v), "CreateShaderResourceView"); return v;
}
// a view of twelve-byte elements, the first the 3rd, after each of three writes of the whole buffer with no wait between
// them. Word w of write n is n * 10000 + w, so the first word read is n * 10000 + 9. rt/windows/d3d11.c has the dynamic
// buffer's writes in its slots 1, 2 and 3, and the default one's third in slot 1 of 2: 4,096 bytes a slot, which are 341
// elements and 4 bytes. read: cs_read('u'); each run writes a part of `out` of its own, 512 bytes
static void rewritten(ID3D11ComputeShader *read, ID3D11Buffer *out) {
  static const Format f = F(R32G32B32_UINT, 'u', 32, 32, 32); static u32 words[3][SIZE / 4]; static unsigned char got[SIZE];
  for (int dynamic = 1; dynamic >= 0; dynamic--) {
    D3D11_BUFFER_DESC bd = {SIZE, dynamic ? D3D11_USAGE_DYNAMIC : D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, dynamic ? D3D11_CPU_ACCESS_WRITE : 0, 0, 0}; ID3D11Buffer *b;
    D3D11_SHADER_RESOURCE_VIEW_DESC vd = {0}; ID3D11ShaderResourceView *v; vd.Format = f.format; vd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER; vd.Buffer.FirstElement = 3; vd.Buffer.NumElements = 10;
    check(ID3D11Device_CreateBuffer(dev, &bd, 0, &b), "CreateBuffer (rewritten)"); check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)b, &vd, &v), "CreateShaderResourceView (rewritten)");
    for (u32 n = 0; n < 3; n++) {
      for (u32 w = 0; w < SIZE / 4; w++) words[n][w] = (n + 1) * 10000 + w;
      if (dynamic) {
        D3D11_MAPPED_SUBRESOURCE m; check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)b, 0, D3D11_MAP_WRITE_DISCARD, 0, &m), "Map (DISCARD)");
        memcpy(m.pData, words[n], SIZE); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)b, 0);
      } else ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)b, 0, 0, words[n], 0, 0);
      ID3D11UnorderedAccessView *part = uav(out, DXGI_FORMAT_R32_TYPELESS, 128 * n, 128, D3D11_BUFFER_UAV_FLAG_RAW);
      run(read, v, part, 0); ID3D11UnorderedAccessView_Release(part);
    }
    read_back(out, got);
    for (u32 n = 0; n < 3; n++) {
      int right = 0; u32 a[4], w[4];
      for (int j = 0; j < 16; j++) { memcpy(a, got + 512 * n + 16 * j, 16); decode(&f, j < 10 ? (unsigned char *)words[n] + (3 + j) * 12 : 0, w); right += !memcmp(a, w, 16); }
      memcpy(a, got + 512 * n, 4);
      printf("typed: gpu R32G32B32_UINT of a %s buffer, write %u: %d of 16 right, its first word %u\n", dynamic ? "dynamic" : "default", n + 1, right, a[0]);
    }
    ID3D11ShaderResourceView_Release(v); ID3D11Buffer_Release(b);
  }
}
// Buffers of a few twelve-byte elements, side by side. Word w of buffer i, made as the n-th, is n * 1000 + w; its view begins
// at its second element, where it has one. Eight are read in a batch, each run into 512 bytes of `out`
static ID3D11Buffer *few[16]; static u32 has[16][48]; static u32 few_made;
static UINT elements(int i) { return 1 + (UINT)i % 16; }
static void few_new(int i) {
  D3D11_BUFFER_DESC d = {12 * elements(i), i < 8 ? D3D11_USAGE_DEFAULT : D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE | (i % 2 ? D3D11_BIND_VERTEX_BUFFER : 0), 0, 0, 0}; D3D11_SUBRESOURCE_DATA s = {has[i], 0, 0};
  few_made++; for (u32 w = 0; w < 48; w++) has[i][w] = w < 3 * elements(i) ? few_made * 1000 + w : 0;
  check(ID3D11Device_CreateBuffer(dev, &d, &s, &few[i]), "CreateBuffer (a small one)");
}
static int few_right(ID3D11ComputeShader *read, ID3D11Buffer *out) {
  static const Format f = F(R32G32B32_UINT, 'u', 32, 32, 32); static unsigned char got[SIZE]; int right = 0;
  for (int from = 0; from < 16; from += 8) {
    for (int i = 0; i < 8; i++) {
      UINT n = elements(from + i), first = n > 1; D3D11_SHADER_RESOURCE_VIEW_DESC vd = {0}; ID3D11ShaderResourceView *v; vd.Format = f.format; vd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER; vd.Buffer.FirstElement = first; vd.Buffer.NumElements = n - first;
      check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)few[from + i], &vd, &v), "CreateShaderResourceView (a small one)");
      ID3D11UnorderedAccessView *part = uav(out, DXGI_FORMAT_R32_TYPELESS, 128 * (UINT)i, 128, D3D11_BUFFER_UAV_FLAG_RAW); run(read, v, part, 0);
      ID3D11UnorderedAccessView_Release(part); ID3D11ShaderResourceView_Release(v);
    }
    read_back(out, got);
    for (int i = 0; i < 8; i++) {
      UINT n = elements(from + i), first = n > 1; int ok = 1; u32 a[4], w[4];
      for (UINT j = 0; j < 16; j++) { memcpy(a, got + 512 * i + 16 * j, 16); decode(&f, j < n - first ? (unsigned char *)has[from + i] + (first + j) * 12 : 0, w); ok &= !memcmp(a, w, 16); }
      right += ok;
    }
  }
  return right;
}
static void small_ones(ID3D11ComputeShader *read, ID3D11Buffer *out) {
  for (int i = 0; i < 16; i++) few_new(i);
  int first = few_right(read, out);
  // a word of the 5th; the 8th's elements 1 to 3 to the 4th's 2nd to 4th, and the 7th's first onto its fifth
  D3D11_BOX word = {16, 0, 0, 20, 1, 1}, three = {12, 0, 0, 48, 1, 1}, one = {0, 0, 0, 12, 1, 1}; u32 value = 77777;
  ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)few[4], 0, &word, &value, 0, 0); has[4][4] = value;
  ID3D11DeviceContext_CopySubresourceRegion(ctx, (ID3D11Resource *)few[3], 0, 12, 0, 0, (ID3D11Resource *)few[7], 0, &three); memcpy(&has[3][3], &has[7][3], 36);
  ID3D11DeviceContext_CopySubresourceRegion(ctx, (ID3D11Resource *)few[6], 0, 48, 0, 0, (ID3D11Resource *)few[6], 0, &one); memcpy(&has[6][12], &has[6][0], 12);
  int then = few_right(read, out);
  for (int i = 0; i < 16; i += 2) { ID3D11Buffer_Release(few[i]); few_new(i); }
  int last = few_right(read, out);
  printf("typed: gpu 16 small buffers side by side: %d right; written in part and copied into each other: %d; half of them made anew: %d\n", first, then, last);
  for (int i = 0; i < 16; i++) ID3D11Buffer_Release(few[i]);
  // raw ones of 32 to 128 bytes, and one to four structures of 48 (only what is there is compared: a read past
  // the end may give another word of the view, docs/spec/shaders.md)
  ID3D11ComputeShader *by[2] = {cs_read_items(0), cs_read_items(48)}; static u32 words[8][48]; static unsigned char got[SIZE]; int right = 0;
  for (int i = 0; i < 8; i++) {
    UINT n = i % 2 ? 1 + (UINT)i / 2 : 8 + 4 * (UINT)i; ID3D11Buffer *b; ID3D11ShaderResourceView *v; D3D11_SHADER_RESOURCE_VIEW_DESC vd = {0};
    D3D11_BUFFER_DESC d = {i % 2 ? 48 * n : 4 * n, i < 4 ? D3D11_USAGE_DEFAULT : D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, i % 2 ? D3D11_RESOURCE_MISC_BUFFER_STRUCTURED : D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS, i % 2 ? 48 : 0};
    for (u32 w = 0; w < d.ByteWidth / 4; w++) words[i][w] = (u32)(i + 1) * 1000 + w;
    D3D11_SUBRESOURCE_DATA s = {words[i], 0, 0}; check(ID3D11Device_CreateBuffer(dev, &d, &s, &b), "CreateBuffer (raw, structured)");
    vd.Format = i % 2 ? DXGI_FORMAT_UNKNOWN : DXGI_FORMAT_R32_TYPELESS; vd.ViewDimension = D3D11_SRV_DIMENSION_BUFFEREX; vd.BufferEx.NumElements = n; vd.BufferEx.Flags = i % 2 ? 0 : D3D11_BUFFEREX_SRV_FLAG_RAW;
    check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)b, &vd, &v), "CreateShaderResourceView (raw, structured)");
    ID3D11UnorderedAccessView *part = uav(out, DXGI_FORMAT_R32_TYPELESS, 128 * (UINT)i, 128, D3D11_BUFFER_UAV_FLAG_RAW); run(by[i % 2], v, part, 0);
    ID3D11UnorderedAccessView_Release(part); ID3D11ShaderResourceView_Release(v); ID3D11Buffer_Release(b);
  }
  read_back(out, got);
  for (int i = 0; i < 8; i++) {
    int ok = 1;
    for (u32 j = 0; j < 16; j++) { u32 at = i % 2 ? 12 * j + 8 : 4 * j; if (at < (i % 2 ? 12 * (1 + (u32)i / 2) : 8 + 4 * (u32)i)) ok &= !memcmp(got + 512 * i + 16 * j, words[i] + at, 16); }
    right += ok;
  }
  printf("typed: gpu 8 small raw and structured buffers side by side: %d right\n", right);
}
// a triangle over a target of 16 pixels: t0 is R32G32_FLOAT to the vertex shader and R8G8B8A8_UNORM to the pixel shader
static void drawn(void) {
  static float places[SIZE / 4] = {0, 0, -1, -1, 3, -1, -1, 3}, numbers[SIZE / 4] = {0, 1, 2}; static unsigned char colours[SIZE];
  static const Format unorm = F(R8G8B8A8_UNORM, 'n', 8, 8, 8, 8);
  D3D11_TEXTURE2D_DESC d = {16, 1, 1, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0}; ID3D11Texture2D *t, *back; ID3D11RenderTargetView *rtv; D3D11_MAPPED_SUBRESOURCE m;
  for (int k = 0; k < SIZE; k++) colours[k] = (unsigned char)(k * 37 + 11);
  check(ID3D11Device_CreateTexture2D(dev, &d, 0, &t), "CreateTexture2D"); check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)t, 0, &rtv), "CreateRenderTargetView");
  d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ; check(ID3D11Device_CreateTexture2D(dev, &d, 0, &back), "CreateTexture2D (staging)");
  ID3D11ShaderResourceView *place = srv_of(places, DXGI_FORMAT_R32G32_FLOAT, 1, 3), *colour = srv_of(colours, DXGI_FORMAT_R8G8B8A8_UNORM, 3, 10);
  ID3D11Buffer *vb = buffer(D3D11_BIND_VERTEX_BUFFER, 0, numbers); UINT stride = 4, zero = 0; D3D11_VIEWPORT vp = {0, 0, 16, 1, 0, 1}; const float clear[4] = {9, 9, 9, 9}; int right = 0;
  ID3D11DeviceContext_VSSetShader(ctx, vs_read(), 0, 0); ID3D11DeviceContext_PSSetShader(ctx, ps_read(XYZW, 0), 0, 0);
  ID3D11DeviceContext_VSSetShaderResources(ctx, 0, 1, &place); ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &colour);
  ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &zero); ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  ID3D11RasterizerState *rs; D3D11_RASTERIZER_DESC rd = {0}; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE;
  check(ID3D11Device_CreateRasterizerState(dev, &rd, &rs), "CreateRasterizerState"); ID3D11DeviceContext_RSSetState(ctx, rs); ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
  ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, 0); ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, clear);
  ID3D11DeviceContext_Draw(ctx, 3, 0);
  ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)back, (ID3D11Resource *)t);
  check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)back, 0, D3D11_MAP_READ, 0, &m), "Map (texture)");
  for (int j = 0; j < 16; j++) {
    u32 a[4], w[4]; memcpy(a, (char *)m.pData + 16 * j, 16); decode(&unorm, j < 10 ? colours + (3 + j) * 4 : 0, w);
    right += same(a[0], w[0], 1) && same(a[1], w[1], 1) && same(a[2], w[2], 1) && same(a[3], w[3], 1);
  }
  ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)back, 0);
  printf("typed: gpu a draw, t0 of another format in each stage: %d of 16 pixels right\n", right);
  // sixteen draws of a pixel each in one list, eight with each of two more shaders, whose views of the colours begin at
  // 16 places: one pipeline a shader, the second asked for while the first draw waits for its own
  // (tests/gfx/d3d11-typed.sh counts them)
  static const u32 orders[2] = {0x1b, 0x39}; ID3D11PixelShader *ps[2] = {ps_read(orders[0], 0), ps_read(orders[1], 0)};
  ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, clear);
  for (int j = 0; j < 16; j++) {
    ID3D11ShaderResourceView *v = srv_of(colours, DXGI_FORMAT_R8G8B8A8_UNORM, 3 + 5 * j, 16); D3D11_VIEWPORT one = {(float)j, 0, 1, 1, 0, 1};
    if (j % 8 == 0) ID3D11DeviceContext_PSSetShader(ctx, ps[j / 8], 0, 0);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &v); ID3D11DeviceContext_RSSetViewports(ctx, 1, &one); ID3D11DeviceContext_Draw(ctx, 3, 0);
  }
  ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)back, (ID3D11Resource *)t);
  check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)back, 0, D3D11_MAP_READ, 0, &m), "Map (texture)"); right = 0;
  for (int j = 0; j < 16; j++) {
    u32 a[4], w[4]; int all = 1; memcpy(a, (char *)m.pData + 16 * j, 16); decode(&unorm, colours + (3 + 5 * j + j) * 4, w);
    for (int c = 0; c < 4; c++) all &= same(a[c], w[orders[j / 8] >> 2 * c & 3], 1);
    right += all;
  }
  ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)back, 0);
  printf("typed: gpu 16 draws whose views begin at 16 places: %d of 16 pixels right\n", right);
  // sixteen draws of a pixel each, 30 times: one pipeline state and one slot, before each draw a buffer and a view made
  // and the ones of the draw before let go. The format changes at every fourth draw, the first element at each, so what
  // the last draw had is no answer for the next; a pipeline a format. Every tenth time the target is read back
  static const Format four[4] = {F(R8G8B8A8_UNORM, 'n', 8, 8, 8, 8), F(R32G32_FLOAT, 'f', 32, 32), F(R10G10B10A2_UNORM, 'n', 10, 10, 10, 2), F(R16_UNORM, 'n', 16)};
  static float floats[SIZE / 4]; ID3D11Buffer *last = 0; ID3D11ShaderResourceView *lastv = 0; int all = 0;
  for (int k = 0; k < SIZE / 4; k++) floats[k] = (float)(k % 89) / 4 - 7;
  ID3D11DeviceContext_PSSetShader(ctx, ps_read(0x4e, 0), 0, 0);
  for (int n = 0; n < 30; n++) {
    ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, clear);
    for (int j = 0; j < 16; j++) {
      const Format *f = &four[(j / 4 + n) % 4]; D3D11_SHADER_RESOURCE_VIEW_DESC vd = {0}; D3D11_VIEWPORT one = {(float)j, 0, 1, 1, 0, 1}; ID3D11ShaderResourceView *v;
      ID3D11Buffer *b = buffer(D3D11_BIND_SHADER_RESOURCE, 0, f->cls == 'f' ? (void *)floats : (void *)colours);
      vd.Format = f->format; vd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER; vd.Buffer.FirstElement = (UINT)(n + 3 * j); vd.Buffer.NumElements = 16;
      check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)b, &vd, &v), "CreateShaderResourceView");
      ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &v); ID3D11DeviceContext_RSSetViewports(ctx, 1, &one); ID3D11DeviceContext_Draw(ctx, 3, 0);
      if (last) { ID3D11ShaderResourceView_Release(lastv); ID3D11Buffer_Release(last); }
      last = b; lastv = v;
    }
    if (n % 10 != 9) continue;
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)back, (ID3D11Resource *)t);
    check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)back, 0, D3D11_MAP_READ, 0, &m), "Map (texture)");
    for (int j = 0; j < 16; j++) {
      const Format *f = &four[(j / 4 + n) % 4]; u32 a[4], w[4]; int ok = 1; memcpy(a, (char *)m.pData + 16 * j, 16);
      decode(f, (f->cls == 'f' ? (unsigned char *)floats : colours) + (n + 3 * j + j) * bits_of(f) / 8, w);
      for (int c = 0; c < 4; c++) ok &= same(a[c], w[0x4e >> 2 * c & 3], 1);
      all += ok;
    }
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)back, 0);
  }
  printf("typed: gpu 480 draws, each of a buffer made before it, in four formats: %d of 48 pixels right\n", all);
  // sixteen draws of a pixel each whose pixel shader has no uniform buffer left: two views at each of eight places. Pixel
  // j reads element j: of an even one's view, which ends with a word, it is there; the odd one's ends just before it,
  // three bytes before the word's end, and it reads as 0. A pipeline a view (tests/gfx/d3d11-typed.sh counts them)
  static const Format small = F(R8_UNORM, 'n', 8); static unsigned char zeros[SIZE]; ID3D11Buffer *cb[12]; cb[0] = buffer(D3D11_BIND_CONSTANT_BUFFER, 0, zeros);
  for (int k = 1; k < 12; k++) cb[k] = cb[0];
  ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 12, cb); ID3D11DeviceContext_PSSetShader(ctx, ps_read(XYZW, 12), 0, 0);
  ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, clear);
  for (int j = 0; j < 16; j++) {
    ID3D11ShaderResourceView *v = srv_of(colours, small.format, (UINT)(j / 2 * 14), (UINT)(j % 2 ? j : j + 4)); D3D11_VIEWPORT one = {(float)j, 0, 1, 1, 0, 1};
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &v); ID3D11DeviceContext_RSSetViewports(ctx, 1, &one); ID3D11DeviceContext_Draw(ctx, 3, 0);
  }
  ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)back, (ID3D11Resource *)t);
  check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)back, 0, D3D11_MAP_READ, 0, &m), "Map (texture)"); right = 0;
  for (int j = 0; j < 16; j++) {
    u32 a[4], w[4]; int ok = 1; memcpy(a, (char *)m.pData + 16 * j, 16); decode(&small, j % 2 ? 0 : colours + j / 2 * 14 + j, w);
    for (int c = 0; c < 4; c++) ok &= same(a[c], w[c], 1);
    right += ok;
  }
  ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)back, 0);
  printf("typed: gpu 16 draws whose views are at 16 places, with 12 constant buffers: %d of 16 pixels right\n", right);
}

int main(void) {
  static const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0}; D3D_FEATURE_LEVEL level;
  static unsigned char got[SIZE], want[SIZE];
  check(D3D11CreateDevice(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, levels, 1, D3D11_SDK_VERSION, &dev, &level, &ctx), "D3D11CreateDevice");
  ID3D11ComputeShader *reads[3] = {cs_read('f'), cs_read('u'), cs_read('i')}, *writes[3] = {cs_write('f'), cs_write('u'), cs_write('i')}, *add = cs_add(), *read_uav = cs_read_uav();
  ID3D11Buffer *out = buffer(D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS, 0);
  ID3D11UnorderedAccessView *raw = uav(out, DXGI_FORMAT_R32_TYPELESS, 0, SIZE / 4, D3D11_BUFFER_UAV_FLAG_RAW);
  const int n = sizeof formats / sizeof formats[0];
  printf("typed: %d formats\n", n);

  // ---- read (the second round: the integer formats, by the shader of the other integers) ----
  for (int i = 0; i < 2 * n; i++) {
    const Format *f = &formats[i % n]; const int e = bits_of(f) / 8, other = i >= n, k = kind_of(f) == 'f' ? 0 : (kind_of(f) == 'u') != other ? 1 : 2;
    if (other && !k) continue;
    // bytes of no order, or numbers a float has: k / 4 in 32 bits; in 16 and fewer, exponents that are no infinity
    u32 seed = 12345;
    for (int b = 0; b < SIZE; b++) { seed = seed * 1103515245 + 12345; data[b] = (unsigned char)(seed >> 16); }
    if (f->cls == 'f') for (int w = 0; w < SIZE / 4; w++) { u32 v = as_u32((float)(w % 97) / 4 - 5); memcpy(data + 4 * w, &v, 4); }
    if (f->cls == 'h') for (int w = 0; w < SIZE / 2; w++) data[2 * w + 1] &= 0xBF;
    if (f->cls == 's') for (int w = 0; w < SIZE / 4; w++) { u32 v; memcpy(&v, data + 4 * w, 4); v &= ~(1u << 10 | 1u << 21 | 1u << 31); memcpy(data + 4 * w, &v, 4); }
    ID3D11Buffer *b = buffer(D3D11_BIND_SHADER_RESOURCE, 0, data); ID3D11ShaderResourceView *srv; int right = 0; u32 len;
    D3D11_SHADER_RESOURCE_VIEW_DESC d = {0}; d.Format = f->format; d.ViewDimension = D3D11_SRV_DIMENSION_BUFFER; d.Buffer.FirstElement = 3; d.Buffer.NumElements = 10;
    check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)b, &d, &srv), f->name);
    run(reads[k], srv, raw, 0); read_back(out, got); memcpy(&len, got + 256, 4);
    for (int j = 0; j < 16; j++) {
      u32 a[4], w[4]; memcpy(a, got + 16 * j, 16); decode(f, j < 10 ? data + (3 + j) * e : 0, w);
      right += same(a[0], w[0], !k) && same(a[1], w[1], !k) && same(a[2], w[2], !k) && same(a[3], w[3], !k);
    }
    printf("typed: gpu %s read%s: %d of 16 right, its length %u\n", f->name, !other ? "" : k == 1 ? " as uint" : " as int", right, len);
    ID3D11ShaderResourceView_Release(srv); ID3D11Buffer_Release(b);
  }
  // ---- written (the same) ----
  for (int i = 0; i < 2 * n; i++) {
    const Format *f = &formats[i % n]; const int e = bits_of(f) / 8, other = i >= n, k = kind_of(f) == 'f' ? 0 : (kind_of(f) == 'u') != other ? 1 : 2;
    if (other && !k) continue;
    if (e == 12 || f->swap) continue;   // (three components and B8G8R8A8: no such UAV in Direct3D 11)
    memset(data, 0xA5, SIZE); memcpy(want, data, SIZE);
    for (int j = 0; j < 10; j++) { u32 w[4]; written(kind_of(f), (u32)j, w); encode(f, w, want + (3 + j) * e); }
    ID3D11Buffer *b = buffer(D3D11_BIND_UNORDERED_ACCESS, 0, data); ID3D11UnorderedAccessView *v = uav(b, f->format, 3, 10, 0);
    run(writes[k], 0, 0, v); read_back(b, got);
    int right = 0, outside = 0;
    for (int j = 0; j < 10; j++) right += !memcmp(got + (3 + j) * e, want + (3 + j) * e, (size_t)e);
    for (int j = 0; j < SIZE; j++) if (j < 3 * e || j >= 13 * e) outside += got[j] != 0xA5;
    printf("typed: gpu %s written%s: %d of 10 right, %d bytes changed outside the view\n", f->name, !other ? "" : k == 1 ? " as uint" : " as int", right, outside);
    ID3D11UnorderedAccessView_Release(v); ID3D11Buffer_Release(b);
  }
  // ---- added to, then read as a UAV ----
  u32 words[SIZE / 4]; for (u32 w = 0; w < SIZE / 4; w++) words[w] = w * 7;
  ID3D11Buffer *b = buffer(D3D11_BIND_UNORDERED_ACCESS, 0, words); ID3D11UnorderedAccessView *v = uav(b, DXGI_FORMAT_R32_UINT, 5, 8, 0);
  run(add, 0, 0, v); read_back(b, got);
  int right = 0; for (u32 w = 0; w < SIZE / 4; w++) { u32 a; memcpy(&a, got + 4 * w, 4); right += a == w * 7 + (w >= 5 && w < 13 ? 1000 + w - 5 : 0); }
  printf("typed: gpu R32_UINT added to: %d of 1024 words right\n", right);
  run(read_uav, 0, raw, v); read_back(out, got); right = 0;
  for (u32 j = 0; j < 16; j++) { u32 a[4]; memcpy(a, got + 16 * j, 16); right += a[0] == (j < 8 ? (j + 5) * 7 + 1000 + j : 0) && !a[1] && !a[2] && a[3] == 1; }
  printf("typed: gpu R32_UINT read as a UAV: %d of 16 right\n", right);
  rewritten(reads[1], out);
  small_ones(reads[1], out);
  drawn();
  printf("typed: done\n"); fflush(stdout);
  return 0;
}
