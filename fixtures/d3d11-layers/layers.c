// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-layers/layers.c: draws whose shaders choose the layer of the target (SV_RenderTargetArrayIndex;
// docs/spec/shaders.md, "A layer of the target"). A Windows program of our own; its shaders are layers.asm's (no shader
// compiler, no game file).
//
// Each draw is of rectangles, one an instance, the k-th k + 1 pixels wide and of the value first + k, into the slices of a
// volume, an array or a cube. The program reads every slice back and prints its first row, a digit a pixel (the value; .:
// nothing drawn), whether its other rows are the same, and how many pixels read the layer they were sent to. Lines with
// " gpu " are of the pixels: Node's null back end draws nothing.
//
// `layers.exe bench [<layers> <width> <height> <draws> <slices a draw>]` (default 200 320 180 14 20) prints the time on
// the GPU of draws that add to two volumes of that size instead, a frame, the median of 60 (tests/run.sh does not run it).
// `layers.exe faces` draws depth alone into the layers of cubes and arrays instead (faces.c).
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11_3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "layers.h"

static void check(HRESULT hr, const char *what) {
  if (FAILED(hr)) { printf("layers: %s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
}
static ID3D11Device *dev; static ID3D11DeviceContext *ctx;
enum { W = 8 };
#define COLOUR DXGI_FORMAT_R32G32B32A32_FLOAT

static ID3D11Buffer *buffer(UINT bind, const void *data, UINT size) {
  D3D11_BUFFER_DESC d = {size, D3D11_USAGE_DEFAULT, bind, 0, 0, 0}; D3D11_SUBRESOURCE_DATA s = {data, 0, 0}; ID3D11Buffer *b;
  check(ID3D11Device_CreateBuffer(dev, &d, &s, &b), "CreateBuffer"); return b;
}
// a target: a volume, an array or a cube of `layers` slices and `mips` levels, and its view of n slices from `first`
// (n 0: the view made without a description)
enum { VOLUME, ARRAY, CUBE };
typedef struct { ID3D11Resource *r; int kind; UINT layers, mips; } Target;
static Target target(int kind, UINT layers, UINT mips) {
  Target t = {0, kind, layers, mips};
  if (kind == VOLUME) {
    D3D11_TEXTURE3D_DESC d = {W, W, layers, mips, COLOUR, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0};
    check(ID3D11Device_CreateTexture3D(dev, &d, 0, (ID3D11Texture3D **)&t.r), "CreateTexture3D");
  } else {
    D3D11_TEXTURE2D_DESC d = {W, W, mips, layers, COLOUR, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET | (kind == CUBE ? D3D11_BIND_SHADER_RESOURCE : 0), 0, kind == CUBE ? D3D11_RESOURCE_MISC_TEXTURECUBE : 0};
    check(ID3D11Device_CreateTexture2D(dev, &d, 0, (ID3D11Texture2D **)&t.r), "CreateTexture2D");
  }
  return t;
}
static ID3D11RenderTargetView *view(const Target *t, UINT mip, UINT first, UINT n) {
  D3D11_RENDER_TARGET_VIEW_DESC d; memset(&d, 0, sizeof d); d.Format = COLOUR; ID3D11RenderTargetView *v;
  if (t->kind == VOLUME) { d.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE3D; d.Texture3D.MipSlice = mip; d.Texture3D.FirstWSlice = first; d.Texture3D.WSize = n; }
  else { d.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY; d.Texture2DArray.MipSlice = mip; d.Texture2DArray.FirstArraySlice = first; d.Texture2DArray.ArraySize = n; }
  check(ID3D11Device_CreateRenderTargetView(dev, t->r, n ? &d : 0, &v), "CreateRenderTargetView"); return v;
}
static ID3D11DepthStencilView *depths(UINT layers) {
  D3D11_TEXTURE2D_DESC d = {W, W, 1, layers, DXGI_FORMAT_D32_FLOAT, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_DEPTH_STENCIL, 0, 0}; ID3D11Texture2D *t; ID3D11DepthStencilView *v;
  check(ID3D11Device_CreateTexture2D(dev, &d, 0, &t), "CreateTexture2D");
  D3D11_DEPTH_STENCIL_VIEW_DESC vd; memset(&vd, 0, sizeof vd); vd.Format = d.Format; vd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DARRAY; vd.Texture2DArray.ArraySize = layers;
  check(ID3D11Device_CreateDepthStencilView(dev, (ID3D11Resource *)t, &vd, &v), "CreateDepthStencilView"); return v;
}
// what the views say of themselves (GetDesc): the dimension, the level, the first slice and how many
static void told(const char *name, ID3D11RenderTargetView *v) {
  D3D11_RENDER_TARGET_VIEW_DESC d; memset(&d, 0xEE, sizeof d); ID3D11RenderTargetView_GetDesc(v, &d);   // (an array's and a volume's have their numbers in the same places)
  printf("layers: %s: dimension %d, level %u, %u slices from %u\n", name, (int)d.ViewDimension, d.Texture2DArray.MipSlice, d.Texture2DArray.ArraySize, d.Texture2DArray.FirstArraySlice);
}
static void told_depth(const char *name, ID3D11DepthStencilView *v) {
  D3D11_DEPTH_STENCIL_VIEW_DESC d; memset(&d, 0xEE, sizeof d); ID3D11DepthStencilView_GetDesc(v, &d);
  printf("layers: %s: dimension %d, level %u, %u slices from %u\n", name, (int)d.ViewDimension, d.Texture2DArray.MipSlice, d.Texture2DArray.ArraySize, d.Texture2DArray.FirstArraySlice);
}
static const float nothing[4] = {-1, -1, -1, -1};

// what is in a level's slices: the first row of each, whether the others are like it, the layers read. from: the first
// slice of the view that was drawn through (a layer counts from there); over: a layer out of the view's range may be read
// in its first slice
static ID3D11Texture2D *back;
static void show(const char *name, const Target *t, UINT mip, UINT from, int over) {
  const UINT w = W >> mip, n = t->kind == VOLUME ? (t->layers >> mip ? t->layers >> mip : 1) : t->layers;
  char out[512]; int at = 0, drawn = 0, right = 0, alike = 1;
  for (UINT k = 0; k < n; k++) {
    const D3D11_BOX box = {0, 0, t->kind == VOLUME ? k : 0, w, w, t->kind == VOLUME ? k + 1 : 1}; D3D11_MAPPED_SUBRESOURCE m;
    ID3D11DeviceContext_CopySubresourceRegion(ctx, (ID3D11Resource *)back, 0, 0, 0, 0, t->r, t->kind == VOLUME ? mip : mip + k * t->mips, &box);
    check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)back, 0, D3D11_MAP_READ, 0, &m), "Map");
    if (k) out[at++] = ' ';
    for (UINT y = 0; y < w; y++) for (UINT x = 0; x < w; x++) {
      const float *p = (const float *)((const char *)m.pData + (size_t)y * m.RowPitch) + 4 * x, *p0 = (const float *)m.pData + 4 * x; const int v = (int)p[0];
      if (y) alike &= p[0] == p0[0]; else out[at++] = p[0] == -1 ? '.' : v >= 0 && v < 10 ? (char)('0' + v) : '?';
      if (p[0] == -1) continue;
      drawn++; right += k >= from && (p[1] == (float)(k - from) || (over && k == from && p[1] > 0));
    }
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)back, 0);
  }
  out[at] = 0;
  printf("layers: gpu %s: %s; %s, %d of %d pixels read their layer\n", name, out, alike ? "each row the same" : "ROWS DIFFER", right, drawn);
}

static ID3D11VertexShader *vs, *vs_gs, *vs_buffers, *vs_plain; static ID3D11PixelShader *ps, *ps_two, *ps_early, *ps_plain; static ID3D11Buffer *cb;
typedef struct { UINT layer; float value, depth, step; UINT xs, ys; float wide, pixel; } Constants;
// the state of a draw, and its constants: the first layer and value; the depth, and the next instance's further on
static void begin(UINT n, ID3D11RenderTargetView **rtv, ID3D11DepthStencilView *dsv, UINT size) {
  const D3D11_VIEWPORT vp = {0, 0, (float)size, (float)size, 0, 1};
  ID3D11DeviceContext_ClearState(ctx); ID3D11DeviceContext_OMSetRenderTargets(ctx, n, rtv, dsv); ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
  ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  ID3D11DeviceContext_VSSetShader(ctx, vs, 0, 0); ID3D11DeviceContext_PSSetShader(ctx, ps, 0, 0); ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &cb);
}
static void constants(UINT layer, float value, float depth, float step, int strip, UINT size, float wide) {
  const Constants c = {layer, value, depth, step, strip ? 0xA : 0x1A, strip ? 0xC : 0x34, wide, 2.0f / (float)size};   // (the corners right and below, a bit a vertex)
  ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)cb, 0, 0, &c, 0, 0);
}

// Draws that add to two volumes of n slices, as a game adds its lights to a fog: a host may draw several slices in one
// pass, and once it has the pipelines for that. So they are drawn `rounds` times, and each time must give what the first
// did, to the bit
typedef struct { ID3D11Texture3D *t; ID3D11RenderTargetView *v; } Fog;
static Fog fog(UINT w, UINT h, UINT n) {
  Fog f; D3D11_TEXTURE3D_DESC d = {w, h, n, 1, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0};
  check(ID3D11Device_CreateTexture3D(dev, &d, 0, &f.t), "CreateTexture3D"); check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)f.t, 0, &f.v), "CreateRenderTargetView"); return f;
}
static ID3D11BlendState *adding(void) {
  D3D11_BLEND_DESC d; memset(&d, 0, sizeof d); ID3D11BlendState *b;
  d.RenderTarget[0] = (D3D11_RENDER_TARGET_BLEND_DESC){TRUE, D3D11_BLEND_ONE, D3D11_BLEND_ONE, D3D11_BLEND_OP_ADD, D3D11_BLEND_ONE, D3D11_BLEND_ONE, D3D11_BLEND_OP_ADD, D3D11_COLOR_WRITE_ENABLE_ALL};
  check(ID3D11Device_CreateBlendState(dev, &d, &b), "CreateBlendState"); return b;
}
static float half(unsigned short h) { const int e = h >> 10 & 31; float v = (float)(h & 1023) / 1024.0f + (e ? 1.0f : 0.0f); for (int k = e ? e : 1; k > 15; k--) v *= 2; for (int k = e ? e : 1; k < 15; k++) v /= 2; return h >> 15 ? -v : v; }
enum { SLICES = 10, ROUNDS = 80 };
static void added(const char *name, ID3D11GeometryShader *gs, int last_replaces) {   // (gs: adds 1 to the layer)
  static const float base[4] = {1, 2, 3, 4}; static unsigned short got[2][2][SLICES][W][4 * W];
  const Fog f[2] = {fog(W, W, SLICES), fog(W, W, SLICES)}; ID3D11RenderTargetView *v[2] = {f[0].v, f[1].v}; ID3D11BlendState *add = adding(); int other = 0;
  const D3D11_TEXTURE2D_DESC bd = {W, W * SLICES, 1, 1, DXGI_FORMAT_R16G16B16A16_FLOAT, {1, 0}, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0}; ID3D11Texture2D *all; check(ID3D11Device_CreateTexture2D(dev, &bd, 0, &all), "CreateTexture2D");   // (the slices one under the other)
  for (int r = 0; r < ROUNDS; r++) {
    ID3D11DeviceContext_ClearRenderTargetView(ctx, v[0], base); ID3D11DeviceContext_ClearRenderTargetView(ctx, v[1], base);
    begin(2, v, 0, W); ID3D11DeviceContext_PSSetShader(ctx, ps_two, 0, 0); ID3D11DeviceContext_OMSetBlendState(ctx, add, 0, 0xFFFFFFFF);
    constants(0, 1, 0.5f, 0, 0, W, 1); ID3D11DeviceContext_DrawInstanced(ctx, 6, SLICES, 0, 0);
    ID3D11DeviceContext_VSSetShader(ctx, vs_gs, 0, 0); ID3D11DeviceContext_GSSetShader(ctx, gs, 0, 0); constants(2, 2, 0.5f, 0, 0, W, 2); ID3D11DeviceContext_DrawInstanced(ctx, 6, 4, 0, 0);
    ID3D11DeviceContext_VSSetShader(ctx, vs, 0, 0); ID3D11DeviceContext_GSSetShader(ctx, 0, 0, 0);
    if (last_replaces) ID3D11DeviceContext_OMSetBlendState(ctx, 0, 0, 0xFFFFFFFF);
    constants(8, 1, 0.5f, 0, 0, W, 3); ID3D11DeviceContext_DrawInstanced(ctx, 6, 3, 0, 0);   // (its last is out of range: the first slice's)
    for (int k = 0; k < 2; k++) {
      D3D11_MAPPED_SUBRESOURCE m;
      for (UINT z = 0; z < SLICES; z++) { const D3D11_BOX box = {0, 0, z, W, W, z + 1}; ID3D11DeviceContext_CopySubresourceRegion(ctx, (ID3D11Resource *)all, 0, 0, z * W, 0, (ID3D11Resource *)f[k].t, 0, &box); }
      check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)all, 0, D3D11_MAP_READ, 0, &m), "Map");
      for (int z = 0; z < SLICES; z++) for (int y = 0; y < W; y++) memcpy(got[!!r][k][z][y], (const char *)m.pData + (size_t)(z * W + y) * m.RowPitch, sizeof got[0][0][0][0]);
      ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)all, 0);
    }
    if (r) other += memcmp(got[0], got[1], sizeof got[0]) != 0;
  }
  for (int k = 0; k < 2; k++) {
    printf("layers: gpu %s, the %s volume's sums:", name, k ? "second" : "first");
    for (int z = 0; z < SLICES; z++) { float sum = 0; for (int y = 0; y < W; y++) for (int x = 0; x < 4 * W; x++) sum += half(got[0][k][z][y][x]); printf(" %g", (double)sum); }
    printf("\n");
  }
  printf("layers: gpu %s, drawn %d times: %d otherwise than the first\n", name, ROUNDS, other);
}

static int by_size(const void *a, const void *b) { const double d = *(const double *)a - *(const double *)b; return (d > 0) - (d < 0); }
static void bench(UINT n, UINT w, UINT h, UINT draws, UINT each) {
  enum { FRAMES = 60 }; static double ms[FRAMES]; static const float zero[4]; const Fog f[2] = {fog(w, h, n), fog(w, h, n)}; ID3D11RenderTargetView *v[2] = {f[0].v, f[1].v}; ID3D11BlendState *add = adding();
  const D3D11_QUERY_DESC td = {D3D11_QUERY_TIMESTAMP, 0}, dd = {D3D11_QUERY_TIMESTAMP_DISJOINT, 0}; ID3D11Query *t0, *t1, *dis;
  check(ID3D11Device_CreateQuery(dev, &td, &t0), "CreateQuery"); check(ID3D11Device_CreateQuery(dev, &td, &t1), "CreateQuery"); check(ID3D11Device_CreateQuery(dev, &dd, &dis), "CreateQuery");
  ID3D11DeviceContext_ClearRenderTargetView(ctx, v[0], zero); ID3D11DeviceContext_ClearRenderTargetView(ctx, v[1], zero);
  for (int r = 0; r < 2 * FRAMES; r++) {   // (the first half: until the host has all its pipelines)
    const D3D11_VIEWPORT vp = {0, 0, (float)w, (float)h, 0, 1};
    ID3D11DeviceContext_Begin(ctx, (ID3D11Asynchronous *)dis); ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)t0);
    begin(2, v, 0, w); ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp); ID3D11DeviceContext_PSSetShader(ctx, ps_two, 0, 0); ID3D11DeviceContext_OMSetBlendState(ctx, add, 0, 0xFFFFFFFF);
    for (UINT k = 0; k < draws; k++) { constants(k * 13 % (n - each + 1), 1, 0.5f, 0, 0, w, (float)w / 4); ID3D11DeviceContext_DrawInstanced(ctx, 6, each, 0, 0); }
    ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)t1); ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)dis);
    UINT64 a = 0, b = 0; D3D11_QUERY_DATA_TIMESTAMP_DISJOINT j = {1, 0};
    while (ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)dis, &j, sizeof j, 0) == S_FALSE) Sleep(1);
    while (ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)t0, &a, sizeof a, 0) == S_FALSE) Sleep(1);
    while (ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)t1, &b, sizeof b, 0) == S_FALSE) Sleep(1);
    ms[r % FRAMES] = (double)(b - a) * 1000 / (double)j.Frequency;
  }
  qsort(ms, FRAMES, sizeof *ms, by_size);
  printf("layers: bench: %u draws of %u slices into two volumes of %ux%ux%u: %.2f ms a frame on the GPU (the median of %d; %.2f to %.2f)\n", draws, each, w, h, n, ms[FRAMES / 2], FRAMES, ms[0], ms[FRAMES - 1]);
}

#include "faces.c"

int main(int argc, char **argv) {
  static const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0}; D3D_FEATURE_LEVEL level;
  check(D3D11CreateDevice(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, levels, 1, D3D11_SDK_VERSION, &dev, &level, &ctx), "D3D11CreateDevice");
  D3D11_FEATURE_DATA_D3D11_OPTIONS3 o = {FALSE}; check(ID3D11Device_CheckFeatureSupport(dev, D3D11_FEATURE_D3D11_OPTIONS3, &o, sizeof o), "CheckFeatureSupport");
  printf("layers: a vertex shader may choose the layer: %s\n", o.VPAndRTArrayIndexFromAnyShaderFeedingRasterizer ? "yes" : "no");

  ID3D11GeometryShader *gs[4]; ID3D11InputLayout *layout;
  check(ID3D11Device_CreateVertexShader(dev, vs_code, sizeof vs_code, 0, &vs), "CreateVertexShader");
  check(ID3D11Device_CreateVertexShader(dev, vs_gs_code, sizeof vs_gs_code, 0, &vs_gs), "CreateVertexShader");
  check(ID3D11Device_CreateVertexShader(dev, vs_buffers_code, sizeof vs_buffers_code, 0, &vs_buffers), "CreateVertexShader");
  static const struct { const unsigned char *code; SIZE_T size; } made[4] = {{pass_code, sizeof pass_code}, {pass4_code, sizeof pass4_code}, {adds_code, sizeof adds_code}, {turns_code, sizeof turns_code}};
  for (int k = 0; k < 4; k++) check(ID3D11Device_CreateGeometryShader(dev, made[k].code, made[k].size, 0, &gs[k]), "CreateGeometryShader");
  check(ID3D11Device_CreatePixelShader(dev, ps_code, sizeof ps_code, 0, &ps), "CreatePixelShader");
  check(ID3D11Device_CreatePixelShader(dev, ps_two_code, sizeof ps_two_code, 0, &ps_two), "CreatePixelShader");
  check(ID3D11Device_CreatePixelShader(dev, ps_early_code, sizeof ps_early_code, 0, &ps_early), "CreatePixelShader");
  check(ID3D11Device_CreateVertexShader(dev, vs_plain_code, sizeof vs_plain_code, 0, &vs_plain), "CreateVertexShader");
  check(ID3D11Device_CreatePixelShader(dev, ps_plain_code, sizeof ps_plain_code, 0, &ps_plain), "CreatePixelShader");
  static const D3D11_INPUT_ELEMENT_DESC elements[] = {
    {"CORNER", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
    {"LAYER", 0, DXGI_FORMAT_R32_UINT, 2, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1}, {"VALUE", 0, DXGI_FORMAT_R32_FLOAT, 2, 4, D3D11_INPUT_PER_INSTANCE_DATA, 1}};
  check(ID3D11Device_CreateInputLayout(dev, elements, 3, vs_buffers_code, sizeof vs_buffers_code, &layout), "CreateInputLayout");
  static const Constants empty; cb = buffer(D3D11_BIND_CONSTANT_BUFFER, &empty, sizeof empty);
  D3D11_TEXTURE2D_DESC bd = {W, W, 1, 1, COLOUR, {1, 0}, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0};
  check(ID3D11Device_CreateTexture2D(dev, &bd, 0, &back), "CreateTexture2D");
  if (argc > 1 && !strcmp(argv[1], "bench")) {
    UINT a[5] = {200, 320, 180, 14, 20}; for (int k = 0; k < 5 && k + 2 < argc; k++) a[k] = (UINT)atoi(argv[k + 2]);
    bench(a[0], a[1], a[2], a[3], a[4]); fflush(stdout); return 0;
  }

  if (argc > 1 && !strcmp(argv[1], "faces")) return faces(argc, argv, gs[0]);

  // every slice of each target is cleared through the view made without a description
  Target volume = target(VOLUME, 4, 1), other = target(VOLUME, 4, 1), array = target(ARRAY, 5, 1), cube = target(CUBE, 6, 2);
  ID3D11RenderTargetView *v_volume = view(&volume, 0, 0, 0), *v_other = view(&other, 0, 0, 4), *v_array = view(&array, 0, 0, 0), *v_some = view(&array, 0, 1, 3), *v_cube = view(&cube, 1, 0, 6);
  told("a volume's view without a description", v_volume); told("a volume's of all 4", v_other); told("an array's without a description", v_array); told("an array's of three", v_some); told("a cube's of its second level", v_cube);
#define CLEAR(v) ID3D11DeviceContext_ClearRenderTargetView(ctx, v, nothing)

  CLEAR(v_volume); begin(1, &v_volume, 0, W); constants(0, 1, 0.5f, 0, 0, W, 1); ID3D11DeviceContext_DrawInstanced(ctx, 6, 4, 0, 0);
  show("a volume, an instance a slice", &volume, 0, 0, 0);

  // (one instance each: what the other slices have stays)
  constants(0, 9, 0.5f, 0, 0, W, 1); ID3D11DeviceContext_DrawInstanced(ctx, 6, 1, 0, 0); constants(2, 7, 0.5f, 0, 0, W, 2); ID3D11DeviceContext_DrawInstanced(ctx, 6, 1, 0, 0);
  show("two more draws, into its slices 0 and 2", &volume, 0, 0, 0);

  CLEAR(v_array); begin(1, &v_some, 0, W); constants(0, 1, 0.5f, 0, 0, W, 1); ID3D11DeviceContext_DrawInstanced(ctx, 6, 3, 0, 0);
  show("an array, a view of its slices 1 to 3", &array, 0, 1, 0);

  CLEAR(v_array); begin(1, &v_some, 0, W); constants(2, 1, 0.5f, 0, 0, W, 1); ID3D11DeviceContext_DrawInstanced(ctx, 6, 3, 0, 0);
  show("layers 2, 3 and 4 of the 3: the last two go to its first", &array, 0, 1, 1);
  CLEAR(v_array); begin(1, &v_some, 0, W); constants((UINT)-1, 1, 0.5f, 0, 0, W, 1); ID3D11DeviceContext_DrawInstanced(ctx, 6, 1, 0, 0);
  show("layer -1: to its first", &array, 0, 1, 1);

  static const unsigned short indices[] = {9, 0, 1, 2, 3, 4, 5}; ID3D11Buffer *ib = buffer(D3D11_BIND_INDEX_BUFFER, indices, sizeof indices);
  CLEAR(v_cube); begin(1, &v_cube, 0, W / 2); constants(2, 1, 0.5f, 0, 0, W / 2, 1); ID3D11DeviceContext_IASetIndexBuffer(ctx, ib, DXGI_FORMAT_R16_UINT, 0);
  ID3D11DeviceContext_DrawIndexedInstanced(ctx, 6, 4, 1, 0, 0);
  show("the second level of a cube, indexed, faces 2 to 5", &cube, 1, 0, 0);

  ID3D11RenderTargetView *two[2] = {v_volume, v_other};
  CLEAR(v_volume); CLEAR(v_other); begin(2, two, 0, W); ID3D11DeviceContext_PSSetShader(ctx, ps_two, 0, 0); constants(1, 1, 0.5f, 0, 0, W, 1); ID3D11DeviceContext_DrawInstanced(ctx, 6, 3, 0, 0);
  show("two volumes at once, slices 1 to 3: the first", &volume, 0, 0, 0); show("the second", &other, 0, 0, 0);

  // a depth array: rectangles over all of each slice, further away from slice to slice, then others at one depth between
  // them, counted by a query
  ID3D11DepthStencilView *dsv = depths(5); ID3D11Query *q; const D3D11_QUERY_DESC qd = {D3D11_QUERY_OCCLUSION, 0}; check(ID3D11Device_CreateQuery(dev, &qd, &q), "CreateQuery");
  CLEAR(v_array); ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv, D3D11_CLEAR_DEPTH, 1, 0); begin(1, &v_array, dsv, W);
  constants(0, 1, 0.1f, 0.2f, 0, W, W); ID3D11DeviceContext_DrawInstanced(ctx, 6, 5, 0, 0);
  constants(0, 5, 0.4f, 0, 0, W, 2); ID3D11DeviceContext_Begin(ctx, (ID3D11Asynchronous *)q); ID3D11DeviceContext_DrawInstanced(ctx, 6, 5, 0, 0); ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)q);
  UINT64 seen = 0; HRESULT hr; while ((hr = ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)q, &seen, sizeof seen, 0)) == S_FALSE) Sleep(1);
  check(hr, "GetData");
  show("an array and a depth array", &array, 0, 0, 0); printf("layers: gpu the second draw's samples that passed: %llu\n", (unsigned long long)seen);

  // the same depths, only read, by a pixel shader that is tested before it runs and counts its pixels. The depth array is
  // cleared and drawn through a view made without a description
  ID3D11Resource *depth; ID3D11DepthStencilView *whole; ID3D11DepthStencilView_GetResource(dsv, &depth); check(ID3D11Device_CreateDepthStencilView(dev, depth, 0, &whole), "CreateDepthStencilView");
  told_depth("a depth array's view", dsv); told_depth("a depth array's without a description", whole);
  D3D11_BUFFER_DESC cd = {16, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS, 0}, sd = {16, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0, 0};
  static const UINT zeros[4]; const D3D11_SUBRESOURCE_DATA zd = {zeros, 0, 0}; ID3D11Buffer *counter, *count; ID3D11UnorderedAccessView *uav; ID3D11DepthStencilState *reads; D3D11_MAPPED_SUBRESOURCE m;
  D3D11_UNORDERED_ACCESS_VIEW_DESC ud; memset(&ud, 0, sizeof ud); ud.Format = DXGI_FORMAT_R32_TYPELESS; ud.ViewDimension = D3D11_UAV_DIMENSION_BUFFER; ud.Buffer.NumElements = 4; ud.Buffer.Flags = D3D11_BUFFER_UAV_FLAG_RAW;
  check(ID3D11Device_CreateBuffer(dev, &cd, &zd, &counter), "CreateBuffer"); check(ID3D11Device_CreateBuffer(dev, &sd, 0, &count), "CreateBuffer"); check(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)counter, &ud, &uav), "CreateUnorderedAccessView");
  D3D11_DEPTH_STENCIL_DESC dd; memset(&dd, 0, sizeof dd); dd.DepthEnable = TRUE; dd.DepthFunc = D3D11_COMPARISON_LESS; check(ID3D11Device_CreateDepthStencilState(dev, &dd, &reads), "CreateDepthStencilState");
  ID3D11DeviceContext_ClearDepthStencilView(ctx, whole, D3D11_CLEAR_DEPTH, 1, 0); begin(1, &v_array, whole, W);
  constants(0, 1, 0.1f, 0.2f, 0, W, W); ID3D11DeviceContext_DrawInstanced(ctx, 6, 5, 0, 0);
  CLEAR(v_array); begin(1, &v_array, 0, W); ID3D11DeviceContext_OMSetRenderTargetsAndUnorderedAccessViews(ctx, 1, &v_array, whole, 1, 1, &uav, 0);
  ID3D11DeviceContext_PSSetShader(ctx, ps_early, 0, 0); ID3D11DeviceContext_OMSetDepthStencilState(ctx, reads, 0); constants(0, 5, 0.4f, 0, 0, W, 2); ID3D11DeviceContext_DrawInstanced(ctx, 6, 5, 0, 0);
  ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)count, (ID3D11Resource *)counter); check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)count, 0, D3D11_MAP_READ, 0, &m), "Map");
  const UINT ran = *(const UINT *)m.pData; ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)count, 0);
  show("the depth array tested before the pixel shader", &array, 0, 0, 0); printf("layers: gpu the pixels it ran for: %u\n", ran);

  // the layer from a buffer of instances, from the second instance on; slot 1 of the layout is empty, and something is bound
  static const float corners[6][2] = {{-1, 1}, {0, 1}, {-1, -1}, {0, 1}, {0, -1}, {-1, -1}}; static const struct { UINT layer; float value; } each[4] = {{0, 9}, {3, 1}, {0, 2}, {2, 3}};
  ID3D11Buffer *vb[3] = {buffer(D3D11_BIND_VERTEX_BUFFER, corners, sizeof corners), ib, buffer(D3D11_BIND_VERTEX_BUFFER, each, sizeof each)}; const UINT strides[3] = {8, 4, 8}, offsets[3] = {0, 0, 0};
  CLEAR(v_volume); begin(1, &v_volume, 0, W); ID3D11DeviceContext_VSSetShader(ctx, vs_buffers, 0, 0); ID3D11DeviceContext_IASetInputLayout(ctx, layout); ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 3, vb, strides, offsets);
  ID3D11DeviceContext_DrawInstanced(ctx, 6, 3, 0, 1);
  show("the layer from a vertex buffer, instances 1 to 3", &volume, 0, 0, 0);

  // a view of one slice: its layers are out of range but the first, and all go there
  ID3D11RenderTargetView *v_one = view(&volume, 0, 2, 1);
  CLEAR(v_volume); begin(1, &v_one, 0, W); constants(0, 1, 0.5f, 0, 0, W, 1); ID3D11DeviceContext_DrawInstanced(ctx, 6, 3, 0, 0);
  show("a view of slice 2 alone, layers 0 to 2", &volume, 0, 2, 1);

  // one after another with nothing between them but state: instances into every slice, others over three of them, one of a
  // shader that names no layer (the first slice's), a clear of slice 2, and two instances more
  CLEAR(v_volume); begin(1, &v_volume, 0, W); constants(0, 1, 0.5f, 0, 0, W, 1); ID3D11DeviceContext_IASetInputLayout(ctx, layout); ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 3, vb, strides, offsets);
  ID3D11DeviceContext_DrawInstanced(ctx, 6, 4, 0, 0);
  ID3D11DeviceContext_VSSetShader(ctx, vs_buffers, 0, 0); ID3D11DeviceContext_DrawInstanced(ctx, 6, 3, 0, 1);
  show("draws in a row, over each other", &volume, 0, 0, 0);
  CLEAR(v_volume); ID3D11DeviceContext_VSSetShader(ctx, vs, 0, 0); ID3D11DeviceContext_DrawInstanced(ctx, 6, 4, 0, 0);
  ID3D11DeviceContext_VSSetShader(ctx, vs_buffers, 0, 0); ID3D11DeviceContext_DrawInstanced(ctx, 6, 3, 0, 1);
  ID3D11DeviceContext_VSSetShader(ctx, vs_plain, 0, 0); ID3D11DeviceContext_PSSetShader(ctx, ps_plain, 0, 0); ID3D11DeviceContext_DrawInstanced(ctx, 6, 1, 0, 0);
  CLEAR(v_one); ID3D11DeviceContext_VSSetShader(ctx, vs, 0, 0); ID3D11DeviceContext_PSSetShader(ctx, ps, 0, 0); ID3D11DeviceContext_DrawInstanced(ctx, 6, 2, 0, 0);
  show("with one that names no layer, and a clear of slice 2", &volume, 0, 0, 0);

  // the numbers of vertices and instances from a buffer, and in the same passes a draw into the viewport's right half
  static const UINT args[4] = {6, 4, 0, 0}; const D3D11_BUFFER_DESC ad = {sizeof args, D3D11_USAGE_DEFAULT, 0, 0, D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS, 0}; const D3D11_SUBRESOURCE_DATA as = {args, 0, 0}; ID3D11Buffer *ab;
  check(ID3D11Device_CreateBuffer(dev, &ad, &as, &ab), "CreateBuffer"); const D3D11_VIEWPORT half = {W / 2, 0, W / 2, W, 0, 1};
  CLEAR(v_volume); begin(1, &v_volume, 0, W); constants(0, 1, 0.5f, 0, 0, W, 1); ID3D11DeviceContext_DrawInstancedIndirect(ctx, ab, 0);
  ID3D11DeviceContext_RSSetViewports(ctx, 1, &half); constants(0, 5, 0.5f, 0, 0, W / 2, 1); ID3D11DeviceContext_DrawInstanced(ctx, 6, 4, 0, 0);
  show("an indirect draw, and one into the right half", &volume, 0, 0, 0);

  // a vertex shader that names no layer: it reads as 0
  CLEAR(v_volume); begin(1, &v_volume, 0, W); ID3D11DeviceContext_VSSetShader(ctx, vs_plain, 0, 0); constants(0, 1, 0.5f, 0, 0, W, 1); ID3D11DeviceContext_DrawInstanced(ctx, 6, 1, 0, 0);
  show("no layer named, and read", &volume, 0, 0, 0);

  // geometry shaders that pass a triangle on: a list, and a strip; and two that make another of it
  CLEAR(v_volume); begin(1, &v_volume, 0, W); ID3D11DeviceContext_VSSetShader(ctx, vs_gs, 0, 0); ID3D11DeviceContext_GSSetShader(ctx, gs[0], 0, 0);
  constants(0, 1, 0.5f, 0, 0, W, 1); ID3D11DeviceContext_DrawInstanced(ctx, 6, 4, 0, 0);
  show("a geometry shader that passes the layer on", &volume, 0, 0, 0);
  CLEAR(v_volume); ID3D11DeviceContext_GSSetShader(ctx, gs[1], 0, 0); ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
  constants(1, 1, 0.5f, 0, 1, W, 1); ID3D11DeviceContext_DrawInstanced(ctx, 4, 3, 0, 0);
  show("another, of a strip, slices 1 to 3", &volume, 0, 0, 0);
  CLEAR(v_volume); ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST); constants(0, 1, 0.5f, 0, 0, W, 1);
  ID3D11DeviceContext_GSSetShader(ctx, gs[2], 0, 0); ID3D11DeviceContext_DrawInstanced(ctx, 6, 4, 0, 0);
  show("one that adds 1 to the layer: the last goes to the first", &volume, 0, 0, 1);
  static const D3D11_RASTERIZER_DESC round = {D3D11_FILL_SOLID, D3D11_CULL_FRONT, FALSE, 0, 0, 0, TRUE, FALSE, FALSE, FALSE}; ID3D11RasterizerState *faces; check(ID3D11Device_CreateRasterizerState(dev, &round, &faces), "CreateRasterizerState");
  CLEAR(v_volume); ID3D11DeviceContext_GSSetShader(ctx, gs[3], 0, 0); ID3D11DeviceContext_RSSetState(ctx, faces); ID3D11DeviceContext_DrawInstanced(ctx, 6, 4, 0, 0);
  show("one that turns the triangle round, front faces culled", &volume, 0, 0, 0);

  added("draws that add to two volumes", gs[2], 0);
  added("the same, the last one replacing", gs[2], 1);

  printf("layers: done\n"); fflush(stdout);
  return 0;
}
