// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-views/views.c: textures seen through views, in Direct3D 11. A Windows program of our own that writes
// its shaders itself (../d3d11-many/sm4.h): no shader compiler, no game file.
//   - a pixel shader writes a texture through an unordered access view (RWTexture2D<float4>), in formats the shader
//     does not name: the view has them. Each draw covers a target of 16 x 4 pixels, and writes the texture's 64 texels.
//     The same shader reads a constant buffer, and another texture through a filter
//   - a compute shader writes 32-bit integers through an R32_UINT view of a texture of another format of 4 bytes: the
//     texture has their bits. And it adds to texels at once (InterlockedAdd), of an R32_UINT texture's second level, one
//     slice of an array, and of an R16G16_TYPELESS texture
// The textures are read back and compared with what this program works out by itself. A line a format (" gpu ": Node's
// null back end runs no shader).
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <math.h>
#include <stdio.h>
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
       T_THREAD = 32, OP_IADD = 30, OP_IMAD = 35, DCL_GLOBAL = 106, DCL_GROUP = 155, OP_LD_UAV = 163, OP_ATOMIC_IADD = 173 };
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
// outside the texture, which changes none. value: a texel's number * 0x01030507 + 0x00c00080
static void imm(Sm4 *s, u32 v) { sm4_word(s, 0x4001); sm4_word(s, v); }
static u32 value(u32 x, u32 y) { return (y * W + x) * 0x01030507u + 0x00c00080u; }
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
  sm4_op(&s, OP_IMAD); sm4_dst(&s, T_TEMP, 1, 1); sm4_one(&s, T_TEMP, 1, 0); imm(&s, 0x01030507u); imm(&s, 0x00c00080u);
  if (what == 'a') {
    sm4_op(&s, OP_ATOMIC_IADD); sm4_reg(&s, T_UAV, 0); sm4_src(&s, T_TEMP, 0, XYZW); sm4_one(&s, T_TEMP, 1, 0);
    sm4_op(&s, OP_IADD); sm4_dst(&s, T_TEMP, 0, 1); sm4_one(&s, T_TEMP, 0, 0); imm(&s, W);
    sm4_op(&s, OP_ATOMIC_IADD); sm4_reg(&s, T_UAV, 0); sm4_src(&s, T_TEMP, 0, XYZW); sm4_one(&s, T_TEMP, 1, 0);
  } else {
    if (what == 'r') {
      sm4_op(&s, OP_LD_UAV); sm4_dst(&s, T_TEMP, 1, 1); sm4_src(&s, T_TEMP, 0, XYZW); sm4_src(&s, T_UAV, 0, XYZW);
      sm4_op(&s, OP_IADD); sm4_dst(&s, T_TEMP, 1, 1); sm4_one(&s, T_TEMP, 1, 0); imm(&s, 1);
    }
    sm4_op(&s, OP_STORE_UAV); sm4_dst(&s, T_UAV, 0, 15); sm4_src(&s, T_TEMP, 0, XYZW); sm4_src(&s, T_TEMP, 1, SWZ(0, 0, 0, 0));
  }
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
  printf("views: done\n"); fflush(stdout);
  return 0;
}
