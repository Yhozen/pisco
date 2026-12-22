// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-early/early.c: pixel shaders that count the pixels they run for behind a wall, in Direct3D 11, with
// and without [earlydepthstencil]. A Windows program of our own that writes its shaders itself (../d3d11-many/sm4.h).
// Direct3D runs such a shader as if the depth test came after it, so without the attribute it counts what the wall
// hides too; with it, the test comes first and hidden pixels count nothing. The target is 64 x 64; the wall is its left
// half at depth 0.25, the counted square all of it at 0.5. Counts: pixels of the left half, of the right half.
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <stdio.h>
#include <string.h>
#include "../d3d11-many/sm4.h"

enum { SIDE = 64, T_UAV = 30, OP_ATOMIC_IADD = 173, OP_FTOU = 28, OP_IMAD = 35, DCL_UAV_RAW = 157, DCL_GLOBAL = 106 };
static void check(HRESULT hr, const char *what) {
  if (FAILED(hr)) { printf("early: %s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
}
static ID3D11Device *dev; static ID3D11DeviceContext *ctx;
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
// counts: u1[4 * floor(x / 32)] += 1 (a RWByteAddressBuffer), and the target gets 1; early: with the attribute.
// Without counts it only colours (version 5.0)
static ID3D11PixelShader *pixel_shader(int counts, int early) {
  static unsigned char code[2048]; Sm4 s; ID3D11PixelShader *p;
  memset(&s, 0, sizeof s); sm4_begin(&s, 0); s.w[0] = 0x50;
  if (early) sm4_op(&s, DCL_GLOBAL | 1 << 11 | 1 << 13);   // (refactoringAllowed, forceEarlyDepthStencil)
  if (counts) { sm4_op(&s, DCL_UAV_RAW); sm4_reg(&s, T_UAV, 1); }
  sm4_op(&s, DCL_INPUT_PS_SIV | 4 << 11); sm4_dst(&s, T_IN, 0, 1); sm4_word(&s, 1);
  sm4_dcl_output(&s, 0, 15); sm4_dcl_temps(&s, 1);
  if (counts) {
    sm4_op(&s, OP_MUL); sm4_dst(&s, T_TEMP, 0, 1); sm4_one(&s, T_IN, 0, 0); sm4_imm1(&s, 1.0f / 32);
    sm4_op(&s, OP_FTOU); sm4_dst(&s, T_TEMP, 0, 1); sm4_one(&s, T_TEMP, 0, 0);
    sm4_op(&s, OP_IMAD); sm4_dst(&s, T_TEMP, 0, 1); sm4_one(&s, T_TEMP, 0, 0); sm4_word(&s, 0x4001); sm4_word(&s, 4); sm4_word(&s, 0x4001); sm4_word(&s, 0);
    sm4_op(&s, OP_ATOMIC_IADD); sm4_reg(&s, T_UAV, 1); sm4_one(&s, T_TEMP, 0, 0); sm4_word(&s, 0x4001); sm4_word(&s, 1);
  }
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 0, 15); sm4_imm4(&s, 1, 1, 1, 1);
  sm4_op(&s, OP_RET); sm4_end(&s);
  unsigned n = dxbc_build(code, ps_in, 1, ps_out, 1, &s);
  check(ID3D11Device_CreatePixelShader(dev, code, n, 0, &p), "CreatePixelShader");
  return p;
}
// a depth state: written or not, its comparison; stencil: 0 none, 'r' replaces it with 1 where drawn, 'e' draws where it is 1
static ID3D11DepthStencilState *depth_state(int write, D3D11_COMPARISON_FUNC func, char stencil) {
  D3D11_DEPTH_STENCIL_DESC d; ID3D11DepthStencilState *s;
  memset(&d, 0, sizeof d); d.DepthEnable = TRUE; d.DepthWriteMask = write ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO; d.DepthFunc = func;
  d.StencilEnable = stencil != 0; d.StencilReadMask = d.StencilWriteMask = 255;
  d.FrontFace.StencilFailOp = d.FrontFace.StencilDepthFailOp = D3D11_STENCIL_OP_KEEP; d.FrontFace.StencilPassOp = stencil == 'r' ? D3D11_STENCIL_OP_REPLACE : D3D11_STENCIL_OP_KEEP;
  d.FrontFace.StencilFunc = stencil == 'e' ? D3D11_COMPARISON_EQUAL : D3D11_COMPARISON_ALWAYS; d.BackFace = d.FrontFace;
  check(ID3D11Device_CreateDepthStencilState(dev, &d, &s), "CreateDepthStencilState"); return s;
}
static ID3D11Texture2D *texture(DXGI_FORMAT f, D3D11_USAGE usage, UINT bind) {
  D3D11_TEXTURE2D_DESC d = {SIDE, SIDE, 1, 1, f, {1, 0}, usage, bind, usage == D3D11_USAGE_STAGING ? D3D11_CPU_ACCESS_READ : 0, 0}; ID3D11Texture2D *t;
  check(ID3D11Device_CreateTexture2D(dev, &d, 0, &t), "CreateTexture2D"); return t;
}

int main(void) {
  static const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0}; D3D_FEATURE_LEVEL level; static const float black[4] = {0};
  check(D3D11CreateDevice(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, levels, 1, D3D11_SDK_VERSION, &dev, &level, &ctx), "D3D11CreateDevice");
  // squares of six corners: the wall (left half, 0.25), the counted one (all, 0.5), a second wall (the right quarter,
  // 0.125), a decal at the wall's own depth (all, 0.25), one beyond the far plane (all, 1.5)
  enum { WALL, COUNTED, SECOND, DECAL, BEYOND, SQUARES };
  static const float squares[SQUARES][3] = {{-1, 0, 0.25f}, {-1, 1, 0.5f}, {0.5f, 1, 0.125f}, {-1, 1, 0.25f}, {-1, 1, 1.5f}}; float v[6 * SQUARES][4];
  for (int q = 0; q < SQUARES; q++) for (int k = 0; k < 6; k++) { static const int right[6] = {0, 1, 0, 0, 1, 1}, up[6] = {0, 0, 1, 1, 0, 1}; float *p = v[6 * q + k]; p[0] = squares[q][right[k]]; p[1] = up[k] ? 1.0f : -1.0f; p[2] = squares[q][2]; p[3] = 1; }
  D3D11_BUFFER_DESC bd = {sizeof v, D3D11_USAGE_DEFAULT, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0}, cd = {16, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS, 0}, sd = {16, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0, 0};
  D3D11_SUBRESOURCE_DATA init = {v, 0, 0}; ID3D11Buffer *vb, *counter, *back; ID3D11UnorderedAccessView *uav, *none = 0;
  check(ID3D11Device_CreateBuffer(dev, &bd, &init, &vb), "CreateBuffer"); check(ID3D11Device_CreateBuffer(dev, &cd, 0, &counter), "CreateBuffer"); check(ID3D11Device_CreateBuffer(dev, &sd, 0, &back), "CreateBuffer");
  D3D11_UNORDERED_ACCESS_VIEW_DESC ud; memset(&ud, 0, sizeof ud); ud.Format = DXGI_FORMAT_R32_TYPELESS; ud.ViewDimension = D3D11_UAV_DIMENSION_BUFFER; ud.Buffer.NumElements = 4; ud.Buffer.Flags = D3D11_BUFFER_UAV_FLAG_RAW;
  check(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)counter, &ud, &uav), "CreateUnorderedAccessView");
  D3D11_RASTERIZER_DESC rd = {0}; ID3D11RasterizerState *rs, *nearer, *unclipped; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE;
  check(ID3D11Device_CreateRasterizerState(dev, &rd, &rs), "CreateRasterizerState");
  rd.DepthBias = -1000; check(ID3D11Device_CreateRasterizerState(dev, &rd, &nearer), "CreateRasterizerState");   // (of 2^24: toward the viewer)
  rd.DepthBias = 0; rd.DepthClipEnable = FALSE; check(ID3D11Device_CreateRasterizerState(dev, &rd, &unclipped), "CreateRasterizerState");
  ID3D11Texture2D *target = texture(DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET), *depth = texture(DXGI_FORMAT_D24_UNORM_S8_UINT, D3D11_USAGE_DEFAULT, D3D11_BIND_DEPTH_STENCIL), *seen = texture(DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_USAGE_STAGING, 0);
  ID3D11RenderTargetView *rtv; ID3D11DepthStencilView *dsv;
  check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)target, 0, &rtv), "CreateRenderTargetView"); check(ID3D11Device_CreateDepthStencilView(dev, (ID3D11Resource *)depth, 0, &dsv), "CreateDepthStencilView");
  ID3D11PixelShader *plain = pixel_shader(0, 0), *count[2] = {pixel_shader(1, 0), pixel_shader(1, 1)};
  ID3D11DepthStencilState *wall = depth_state(1, D3D11_COMPARISON_ALWAYS, 0), *equal = depth_state(0, D3D11_COMPARISON_ALWAYS, 'e');
  UINT stride = 16, zero = 0; D3D11_VIEWPORT vp = {0, 0, SIDE, SIDE, 0, 1};
  ID3D11DeviceContext_VSSetShader(ctx, vertex_shader(), 0, 0); ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &zero); ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  ID3D11DeviceContext_RSSetState(ctx, rs); ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
  const struct { const char *what; int early, again; D3D11_COMPARISON_FUNC func; int square; ID3D11RasterizerState *raster; int beyond; } cases[] = {
    {"after the shader, less or equal", 0, 0, D3D11_COMPARISON_LESS_EQUAL, COUNTED, rs, 0}, {"before it, less or equal", 1, 0, D3D11_COMPARISON_LESS_EQUAL, COUNTED, rs, 0}, {"before it, greater", 1, 0, D3D11_COMPARISON_GREATER, COUNTED, rs, 0},
    {"before it, always", 1, 0, D3D11_COMPARISON_ALWAYS, COUNTED, rs, 0}, {"before it, and again behind a second wall", 1, 1, D3D11_COMPARISON_LESS, COUNTED, rs, 0},
    // the depth that is tested is not the one interpolated: a decal on the wall, passed by its bias alone; a square beyond
    // the far plane that is not clipped, its depth held at 1, as the one drawn before it in the wall's place; and in a
    // viewport of depths 0 to 0.5, held at 0.5 (beyond: twice the viewport's end)
    {"before it, a decal on the wall with a bias", 1, 0, D3D11_COMPARISON_LESS, DECAL, nearer, 0}, {"before it, beyond the far plane, not clipped", 1, 0, D3D11_COMPARISON_EQUAL, BEYOND, unclipped, 2},
    {"before it, beyond the end of a viewport's depths, not clipped", 1, 0, D3D11_COMPARISON_EQUAL, BEYOND, unclipped, 1},
  };
  for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; i++) {
    static const UINT zeros[4]; D3D11_MAPPED_SUBRESOURCE m; unsigned n[2], drawn = 0; ID3D11DepthStencilState *tested = depth_state(0, cases[i].func, 'r');
    ID3D11DeviceContext_ClearUnorderedAccessViewUint(ctx, uav, zeros); ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, black); ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1, 0);
    ID3D11DeviceContext_OMSetRenderTargetsAndUnorderedAccessViews(ctx, 1, &rtv, dsv, 1, 1, &uav, 0);
    vp.MaxDepth = cases[i].beyond == 1 ? 0.5f : 1; ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
    for (int k = 0; k <= cases[i].again; k++) {
      ID3D11DeviceContext_PSSetShader(ctx, plain, 0, 0); ID3D11DeviceContext_OMSetDepthStencilState(ctx, wall, 0); ID3D11DeviceContext_RSSetState(ctx, cases[i].beyond ? unclipped : rs); ID3D11DeviceContext_Draw(ctx, 6, 6 * (cases[i].beyond ? BEYOND : k ? SECOND : WALL));
      ID3D11DeviceContext_PSSetShader(ctx, count[cases[i].early], 0, 0); ID3D11DeviceContext_OMSetDepthStencilState(ctx, tested, 1); ID3D11DeviceContext_RSSetState(ctx, cases[i].raster); ID3D11DeviceContext_Draw(ctx, 6, 6 * cases[i].square);
    }
    // the stencil has 1 where the counted square passed: drawn there alone
    ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, black); ID3D11DeviceContext_PSSetShader(ctx, plain, 0, 0); ID3D11DeviceContext_OMSetDepthStencilState(ctx, equal, 1); ID3D11DeviceContext_RSSetState(ctx, rs); ID3D11DeviceContext_Draw(ctx, 6, 6 * COUNTED);
    ID3D11DeviceContext_OMSetRenderTargetsAndUnorderedAccessViews(ctx, 0, 0, 0, 1, 1, &none, 0);
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)back, (ID3D11Resource *)counter); ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)seen, (ID3D11Resource *)target);
    check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)back, 0, D3D11_MAP_READ, 0, &m), "Map"); memcpy(n, m.pData, 8); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)back, 0);
    check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)seen, 0, D3D11_MAP_READ, 0, &m), "Map");
    for (int y = 0; y < SIDE; y++) for (int x = 0; x < SIDE; x++) drawn += ((unsigned char *)m.pData)[y * (int)m.RowPitch + 4 * x] == 255;
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)seen, 0);
    printf("early: gpu tested %s: %u and %u counted, %u pixels passed\n", cases[i].what, n[0], n[1], drawn);
  }
  printf("early: done\n"); fflush(stdout);
  return 0;
}
