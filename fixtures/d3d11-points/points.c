// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-points/points.c: geometry shaders that make a triangle strip of each point (docs/spec/shaders.md, "A
// geometry shader of points"). A Windows program of our own; its shaders are points.asm's (no shader compiler, no game
// file).
//
// Each draw is of points into a target of 16 x 6 pixels: point k of the vertex buffer is at pixel 4 * (k % 4) of its
// row, with the tag 100 + k, and an instance's row is twice its number. The vertex shader reads the point's number and
// the instance's, which count from 0 whatever the draw's first ones. The pixel keeps both, the tag and a fourth value;
// the program reads them back and prints a picture, each pixel the number of its point (.: nothing drawn), and how many
// had all four as Direct3D's rules give them (the lines with " gpu ": Node's null back end draws nothing).
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <stdio.h>
#include "points.h"

static void check(HRESULT hr, const char *what) {
  if (FAILED(hr)) { printf("points: %s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
}
static ID3D11Device *dev; static ID3D11DeviceContext *ctx;
enum { W = 16, H = 6, PLACES = 12 };

static ID3D11Buffer *buffer(UINT bind, const void *data, UINT size) {
  D3D11_BUFFER_DESC d = {size, D3D11_USAGE_DEFAULT, bind, 0, 0, 0}; D3D11_SUBRESOURCE_DATA s = {data, 0, 0}; ID3D11Buffer *b;
  check(ID3D11Device_CreateBuffer(dev, &d, &s, &b), "CreateBuffer"); return b;
}
static ID3D11Texture2D *target(int staging) {
  D3D11_TEXTURE2D_DESC d = {W, H, 1, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, {1, 0}, staging ? D3D11_USAGE_STAGING : D3D11_USAGE_DEFAULT, staging ? 0 : D3D11_BIND_RENDER_TARGET, staging ? D3D11_CPU_ACCESS_READ : 0, 0};
  ID3D11Texture2D *t; check(ID3D11Device_CreateTexture2D(dev, &d, 0, &t), "CreateTexture2D"); return t;
}

enum { QUAD, SPARSE, VARIED, LADDER, FIVE, TWICE, NONE };
enum { FRONT = 1, INDEXED = 2, TRIANGLES = 4, DEFERRED = 8 };   // front faces culled; DrawIndexedInstanced; a list of triangles; by a deferred context
typedef struct { const char *name; int shader, how; UINT count, first, instances, first_instance; } Case;
static const Case cases[] = {
  {"4 vertices", QUAD, 0, 4, 0, 3, 0},
  {"4 vertices, from point 5 and instance 2", QUAD, 0, 4, 5, 3, 2},
  {"4 vertices, 1 instance from point 2", QUAD, 0, 4, 2, 1, 0},
  {"4 vertices, front faces culled", QUAD, FRONT, 4, 0, 3, 0},
  {"none for the points a texture says, from point 1", SPARSE, 0, 4, 1, 2, 0},
  {"2, 4 or 6 vertices by the point's number", VARIED, 0, 4, 0, 2, 0},
  {"18 vertices and a second output, from point 1", LADDER, 0, 1, 1, 2, 0},
  {"shader model 5's streams", FIVE, 0, 4, 0, 1, 0},
  {"4 vertices, by a deferred context", QUAD, DEFERRED, 4, 0, 2, 0},
  {"no geometry shader after them", NONE, 0, 4, 0, 2, 0},
  {"two strips of a point, from point 1", TWICE, 0, 3, 1, 2, 0},
  // what PISCO leaves out, and says
  {"left out: indexed", QUAD, INDEXED, 4, 0, 2, 0},
  {"left out: a list of triangles", QUAD, TRIANGLES, 6, 0, 2, 0},
};

int main(void) {
  static const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0}; D3D_FEATURE_LEVEL level;
  static float points[PLACES][2]; static unsigned char texels[W]; static const unsigned short indices[4] = {0, 1, 2, 3};
  check(D3D11CreateDevice(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, levels, 1, D3D11_SDK_VERSION, &dev, &level, &ctx), "D3D11CreateDevice");
  for (int k = 0; k < PLACES; k++) { points[k][0] = (float)(4 * (k % 4)); points[k][1] = 100 + (float)k; }
  for (int k = 0; k < W; k++) texels[k] = k % 3 ? 255 : 0;

  static const D3D11_INPUT_ELEMENT_DESC elements[] = {
    {"PLACE", 0, DXGI_FORMAT_R32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0}, {"TAG", 0, DXGI_FORMAT_R32_FLOAT, 0, 4, D3D11_INPUT_PER_VERTEX_DATA, 0}};
  ID3D11InputLayout *layout; ID3D11VertexShader *vs; ID3D11GeometryShader *gs[NONE + 1] = {0}; ID3D11PixelShader *ps, *ps_long;
  static const struct { const unsigned char *code; SIZE_T size; } made[NONE] = {{quad_code, sizeof quad_code}, {sparse_code, sizeof sparse_code}, {some_code, sizeof some_code}, {long_code, sizeof long_code}, {five_code, sizeof five_code}, {twice_code, sizeof twice_code}};
  check(ID3D11Device_CreateInputLayout(dev, elements, 2, vs_code, sizeof vs_code, &layout), "CreateInputLayout");
  check(ID3D11Device_CreateVertexShader(dev, vs_code, sizeof vs_code, 0, &vs), "CreateVertexShader");
  for (int k = 0; k < NONE; k++) check(ID3D11Device_CreateGeometryShader(dev, made[k].code, made[k].size, 0, &gs[k]), "CreateGeometryShader");
  check(ID3D11Device_CreatePixelShader(dev, ps_code, sizeof ps_code, 0, &ps), "CreatePixelShader");
  check(ID3D11Device_CreatePixelShader(dev, ps_long_code, sizeof ps_long_code, 0, &ps_long), "CreatePixelShader");

  // (each stage's b0: pixels to clip space, a pixel's size there, the pixel's fourth value)
  static const float vs_b0[4] = {2.0f / W, -2.0f / H, -1, 1}, gs_b0[4] = {2.0f / W, -2.0f / H, 0, 0}, ps_b0[4] = {7, 0, 0, 0};
  ID3D11Buffer *vb = buffer(D3D11_BIND_VERTEX_BUFFER, points, sizeof points), *ib = buffer(D3D11_BIND_INDEX_BUFFER, indices, sizeof indices);
  ID3D11Buffer *b0[3] = {buffer(D3D11_BIND_CONSTANT_BUFFER, vs_b0, 16), buffer(D3D11_BIND_CONSTANT_BUFFER, gs_b0, 16), buffer(D3D11_BIND_CONSTANT_BUFFER, ps_b0, 16)};
  D3D11_TEXTURE2D_DESC td = {W, 1, 1, 1, DXGI_FORMAT_R8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, 0}; D3D11_SUBRESOURCE_DATA ts = {texels, W, 0};
  ID3D11Texture2D *dark; ID3D11ShaderResourceView *srv; ID3D11SamplerState *smp; ID3D11RasterizerState *rast[2];
  check(ID3D11Device_CreateTexture2D(dev, &td, &ts, &dark), "CreateTexture2D");
  check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)dark, 0, &srv), "CreateShaderResourceView");
  D3D11_SAMPLER_DESC sd = {D3D11_FILTER_MIN_MAG_MIP_POINT, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP, 0, 1, D3D11_COMPARISON_NEVER, {0}, 0, D3D11_FLOAT32_MAX};
  check(ID3D11Device_CreateSamplerState(dev, &sd, &smp), "CreateSamplerState");
  for (int k = 0; k < 2; k++) {
    D3D11_RASTERIZER_DESC rd = {D3D11_FILL_SOLID, k ? D3D11_CULL_FRONT : D3D11_CULL_BACK, FALSE, 0, 0, 0, TRUE, FALSE, FALSE, FALSE};
    check(ID3D11Device_CreateRasterizerState(dev, &rd, &rast[k]), "CreateRasterizerState");
  }
  ID3D11Texture2D *t = target(0), *back = target(1); ID3D11RenderTargetView *rtv; ID3D11DeviceContext *later;
  check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)t, 0, &rtv), "CreateRenderTargetView");
  check(ID3D11Device_CreateDeferredContext(dev, 0, &later), "CreateDeferredContext");
  const D3D11_VIEWPORT vp = {0, 0, W, H, 0, 1}; const float clear[4] = {-1, -1, -1, -1};

  // the stage's bindings are kept, and given back
  ID3D11GeometryShader *g = 0; ID3D11Buffer *b = 0; ID3D11ShaderResourceView *v = 0; ID3D11SamplerState *s = 0;
  ID3D11DeviceContext_GSSetShader(ctx, gs[QUAD], 0, 0); ID3D11DeviceContext_GSSetConstantBuffers(ctx, 0, 1, &b0[1]); ID3D11DeviceContext_GSSetShaderResources(ctx, 0, 1, &srv); ID3D11DeviceContext_GSSetSamplers(ctx, 0, 1, &smp);
  ID3D11DeviceContext_GSGetShader(ctx, &g, 0, 0); ID3D11DeviceContext_GSGetConstantBuffers(ctx, 0, 1, &b); ID3D11DeviceContext_GSGetShaderResources(ctx, 0, 1, &v); ID3D11DeviceContext_GSGetSamplers(ctx, 0, 1, &s);
  printf("points: the geometry stage's shader, buffer, view and sampler given back: %s\n", g == gs[QUAD] && b == b0[1] && v == srv && s == smp ? "yes" : "no");
  const int n = sizeof cases / sizeof cases[0];
  printf("points: %d draws\n", n);

  for (int i = 0; i < n; i++) {
    const Case *k = &cases[i]; ID3D11DeviceContext *c = k->how & DEFERRED ? later : ctx; const UINT stride = 8, offset = 0;
    ID3D11DeviceContext_ClearState(ctx);
    ID3D11DeviceContext_OMSetRenderTargets(c, 1, &rtv, 0); ID3D11DeviceContext_RSSetViewports(c, 1, &vp); ID3D11DeviceContext_RSSetState(c, rast[k->how & FRONT ? 1 : 0]);
    ID3D11DeviceContext_ClearRenderTargetView(c, rtv, clear);
    ID3D11DeviceContext_IASetPrimitiveTopology(c, k->how & TRIANGLES ? D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST : D3D11_PRIMITIVE_TOPOLOGY_POINTLIST);
    ID3D11DeviceContext_IASetInputLayout(c, layout); ID3D11DeviceContext_IASetVertexBuffers(c, 0, 1, &vb, &stride, &offset); ID3D11DeviceContext_IASetIndexBuffer(c, ib, DXGI_FORMAT_R16_UINT, 0);
    ID3D11DeviceContext_VSSetShader(c, vs, 0, 0); ID3D11DeviceContext_GSSetShader(c, gs[k->shader], 0, 0); ID3D11DeviceContext_PSSetShader(c, k->shader == LADDER ? ps_long : ps, 0, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(c, 0, 1, &b0[0]); ID3D11DeviceContext_GSSetConstantBuffers(c, 0, 1, &b0[1]); ID3D11DeviceContext_PSSetConstantBuffers(c, 0, 1, &b0[2]);
    ID3D11DeviceContext_GSSetShaderResources(c, 0, 1, &srv); ID3D11DeviceContext_GSSetSamplers(c, 0, 1, &smp);
    if (k->how & INDEXED) ID3D11DeviceContext_DrawIndexedInstanced(c, k->count, k->instances, 0, (INT)k->first, k->first_instance);
    else if (k->instances == 1) ID3D11DeviceContext_Draw(c, k->count, k->first);
    else ID3D11DeviceContext_DrawInstanced(c, k->count, k->instances, k->first, k->first_instance);
    if (k->how & DEFERRED) {
      ID3D11CommandList *list; check(ID3D11DeviceContext_FinishCommandList(later, FALSE, &list), "FinishCommandList");
      ID3D11DeviceContext_ExecuteCommandList(ctx, list, FALSE); ID3D11CommandList_Release(list);
    }
    D3D11_MAPPED_SUBRESOURCE m;
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)back, (ID3D11Resource *)t);
    check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)back, 0, D3D11_MAP_READ, 0, &m), "Map");
    char picture[H * (W + 1) + 1]; int at = 0, drawn = 0, right = 0;
    for (int y = 0; y < H; y++) {
      if (y) picture[at++] = '/';
      for (int x = 0; x < W; x++) {
        const float *p = (const float *)((const char *)m.pData + (size_t)y * m.RowPitch) + 4 * x; const int number = (int)p[0];
        if (p[0] == -1) { picture[at++] = '.'; continue; }
        picture[at++] = number >= 0 && number < 10 ? (char)('0' + number) : '?'; drawn++;
        const float fourth = k->shader == LADDER ? (float)(2 * (x - 4 * (int)((k->first + (UINT)number) % 4)) + 1) : 7, off = p[3] - fourth;
        right += p[0] == (float)number && p[1] == (float)(y / 2) && p[2] == 100 + (float)(k->first + (UINT)number) && off < 0.01f && off > -0.01f;
      }
    }
    picture[at] = 0;
    printf("points: gpu %s: %s; %d of %d pixels with their data\n", k->name, picture, right, drawn);
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)back, 0);
  }
  printf("points: done\n"); fflush(stdout);
  return 0;
}
