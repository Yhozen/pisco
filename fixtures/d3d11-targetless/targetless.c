// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-targetless/targetless.c: draws with neither a render target nor a depth buffer, whose pixel shaders write
// buffers and textures; and draws that read a texture which is their own target, or which a draw or dispatch writes, in
// Direct3D 11. A Windows program of our own; its shaders are targetless.asm's (no shader compiler, no game file).
//   - such a draw runs over its viewport and its shader's writes are the result (docs/spec/shaders.md, "A draw without a
//     target"): structured, raw and typed buffers, textures of several formats, a volume, a texture with atomics; from
//     which slot on; a viewport off the corner, and a large one with scissors; asked for 4 samples; counted by a query
//   - what it writes is there for the next draw, dispatch and copy, and what a dispatch wrote is there for it
//   - draws over each other that load what the one before stored come in order; a depth written with no depth buffer
//   - a read view of a level that the draw has as its target reads zeros, one of another level or layer reads what is there
//     (docs/spec/shaders.md, "A texture that is read and written")
// All is read back; a line a case (" gpu ": Node's null back end draws nothing).
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11_1.h>
#include <stdio.h>
#include <string.h>
#include "targetless.h"

enum { W = 16, H = 4, N = W * H, SLICES = 4, BYTES = 32 * N };
static void check(HRESULT hr, const char *what) {
  if (FAILED(hr)) { printf("targetless: %s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
}
static ID3D11Device *dev; static ID3D11DeviceContext *ctx;
static ID3D11Buffer *constants; static ID3D11Texture2D *target; static ID3D11RenderTargetView *rtv;
static ID3D11VertexShader *cover, *layered;
#define RES(x) ((ID3D11Resource *)(x))

static ID3D11Buffer *buffer(UINT size, UINT bind, UINT misc, UINT stride) {
  D3D11_BUFFER_DESC d = {size, D3D11_USAGE_DEFAULT, bind, 0, misc, stride}; ID3D11Buffer *b;
  check(ID3D11Device_CreateBuffer(dev, &d, 0, &b), "CreateBuffer"); return b;
}
static ID3D11Texture2D *texture(DXGI_FORMAT f, UINT layers, UINT mips, UINT bind) {
  D3D11_TEXTURE2D_DESC d = {W, H, mips, layers, f, {1, 0}, D3D11_USAGE_DEFAULT, bind, 0, 0}; ID3D11Texture2D *t;
  check(ID3D11Device_CreateTexture2D(dev, &d, 0, &t), "CreateTexture2D"); return t;
}
static ID3D11Texture3D *volume(DXGI_FORMAT f, UINT mips, UINT bind) {
  D3D11_TEXTURE3D_DESC d = {W, H, SLICES, mips, f, D3D11_USAGE_DEFAULT, bind, 0, 0}; ID3D11Texture3D *t;
  check(ID3D11Device_CreateTexture3D(dev, &d, 0, &t), "CreateTexture3D"); return t;
}
enum { STRUCTURED, RAW, TYPED };
static ID3D11UnorderedAccessView *writable(ID3D11Buffer *b, int kind) {
  D3D11_UNORDERED_ACCESS_VIEW_DESC d; ID3D11UnorderedAccessView *v; memset(&d, 0, sizeof d);
  d.Format = kind == RAW ? DXGI_FORMAT_R32_TYPELESS : kind == TYPED ? DXGI_FORMAT_R32_UINT : DXGI_FORMAT_UNKNOWN; d.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
  d.Buffer.NumElements = kind == STRUCTURED ? 2 * N : BYTES / 4; d.Buffer.Flags = kind == RAW ? D3D11_BUFFER_UAV_FLAG_RAW : 0;
  check(ID3D11Device_CreateUnorderedAccessView(dev, RES(b), &d, &v), "CreateUnorderedAccessView"); return v;
}
static ID3D11UnorderedAccessView *stored(void *t, DXGI_FORMAT f) {
  D3D11_UNORDERED_ACCESS_VIEW_DESC d; ID3D11UnorderedAccessView *v; memset(&d, 0, sizeof d);
  d.Format = f; d.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;
  check(ID3D11Device_CreateUnorderedAccessView(dev, RES(t), f ? &d : 0, &v), "CreateUnorderedAccessView"); return v;
}
static ID3D11ShaderResourceView *seen_as(void *t, const D3D11_SHADER_RESOURCE_VIEW_DESC *d) {
  ID3D11ShaderResourceView *v; check(ID3D11Device_CreateShaderResourceView(dev, RES(t), d, &v), "CreateShaderResourceView"); return v;
}
// levels of all of a volume; levels and layers of an array
static ID3D11ShaderResourceView *volume_levels(void *t, UINT mip, UINT mips) {
  D3D11_SHADER_RESOURCE_VIEW_DESC d; memset(&d, 0, sizeof d); d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; d.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE3D;
  d.Texture3D.MostDetailedMip = mip; d.Texture3D.MipLevels = mips; return seen_as(t, &d);
}
static ID3D11ShaderResourceView *layers(void *t, UINT mip, UINT mips, UINT first, UINT n) {
  D3D11_SHADER_RESOURCE_VIEW_DESC d; memset(&d, 0, sizeof d); d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; d.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
  d.Texture2DArray.MostDetailedMip = mip; d.Texture2DArray.MipLevels = mips; d.Texture2DArray.FirstArraySlice = first; d.Texture2DArray.ArraySize = n; return seen_as(t, &d);
}
static ID3D11RenderTargetView *slice_of(void *t, int is_volume, UINT mip, UINT first, UINT n) {
  D3D11_RENDER_TARGET_VIEW_DESC d; ID3D11RenderTargetView *v; memset(&d, 0, sizeof d); d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
  if (is_volume) { d.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE3D; d.Texture3D.MipSlice = mip; d.Texture3D.FirstWSlice = first; d.Texture3D.WSize = n; }
  else { d.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY; d.Texture2DArray.MipSlice = mip; d.Texture2DArray.FirstArraySlice = first; d.Texture2DArray.ArraySize = n; }
  check(ID3D11Device_CreateRenderTargetView(dev, RES(t), &d, &v), "CreateRenderTargetView"); return v;
}

static void numbers(float base, float add, float scale, UINT number, UINT slice, UINT level) {
  struct { float base, add, scale, none; UINT number, slice, level, zero; } c = {base, add, scale, 0, number, slice, level, 0};
  ID3D11DeviceContext_UpdateSubresource(ctx, RES(constants), 0, 0, &c, 0, 0);
}
static void viewport(float x, float y, float w, float h) { const D3D11_VIEWPORT vp = {x, y, w, h, 0, 1}; ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp); }
// no target, and these views from slot 1 on
static void write_alone(ID3D11UnorderedAccessView *a, ID3D11UnorderedAccessView *b) {
  ID3D11UnorderedAccessView *v[2] = {a, b}; ID3D11DeviceContext_OMSetRenderTargetsAndUnorderedAccessViews(ctx, 0, 0, 0, 1, b ? 2 : 1, v, 0);
}
static void write_beside(ID3D11UnorderedAccessView *v) { ID3D11DeviceContext_OMSetRenderTargetsAndUnorderedAccessViews(ctx, D3D11_KEEP_RENDER_TARGETS_AND_DEPTH_STENCIL, 0, 0, 1, 1, &v, 0); }
static void draw_into(ID3D11RenderTargetView *v) { ID3D11DeviceContext_OMSetRenderTargets(ctx, v ? 1 : 0, v ? &v : 0, 0); }
static void read_from(ID3D11ShaderResourceView *v) { ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &v); }
static void draw(ID3D11PixelShader *ps) { ID3D11DeviceContext_PSSetShader(ctx, ps, 0, 0); ID3D11DeviceContext_Draw(ctx, 3, 0); }
static void compute(ID3D11ComputeShader *cs, ID3D11ShaderResourceView *from, ID3D11UnorderedAccessView *to) {
  ID3D11ShaderResourceView *no = 0; ID3D11UnorderedAccessView *none = 0;
  ID3D11DeviceContext_CSSetShader(ctx, cs, 0, 0); ID3D11DeviceContext_CSSetShaderResources(ctx, 0, 1, &from); ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 1, &to, 0);
  ID3D11DeviceContext_Dispatch(ctx, 1, 1, 1);
  ID3D11DeviceContext_CSSetShaderResources(ctx, 0, 1, &no); ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 1, &none, 0);
}

static void words(ID3D11Buffer *b, UINT to[BYTES / 4]) {
  static ID3D11Buffer *back; D3D11_MAPPED_SUBRESOURCE m;
  if (!back) { D3D11_BUFFER_DESC d = {BYTES, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0, 0}; check(ID3D11Device_CreateBuffer(dev, &d, 0, &back), "CreateBuffer"); }
  ID3D11DeviceContext_CopyResource(ctx, RES(back), RES(b));
  check(ID3D11DeviceContext_Map(ctx, RES(back), 0, D3D11_MAP_READ, 0, &m), "Map"); memcpy(to, m.pData, BYTES); ID3D11DeviceContext_Unmap(ctx, RES(back), 0);
}
// the first level's texels, 4 bytes each, of a texture (or of a volume, its first slice)
static void texels(void *t, DXGI_FORMAT f, UINT to[N]) {
  D3D11_TEXTURE2D_DESC d = {W, H, 1, 1, f, {1, 0}, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0}; ID3D11Texture2D *back; D3D11_MAPPED_SUBRESOURCE m;
  check(ID3D11Device_CreateTexture2D(dev, &d, 0, &back), "CreateTexture2D");
  ID3D11DeviceContext_CopySubresourceRegion(ctx, RES(back), 0, 0, 0, 0, RES(t), 0, 0);
  check(ID3D11DeviceContext_Map(ctx, RES(back), 0, D3D11_MAP_READ, 0, &m), "Map");
  for (int y = 0; y < H; y++) memcpy(to + y * W, (char *)m.pData + (size_t)y * m.RowPitch, W * 4);
  ID3D11DeviceContext_Unmap(ctx, RES(back), 0); ID3D11Texture2D_Release(back);
}
static float seen[N];
static void look(void) { texels(target, DXGI_FORMAT_R32_FLOAT, (UINT *)seen); }

int main(void) {
  static const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0}; D3D_FEATURE_LEVEL level; UINT got[BYTES / 4], a, b, right; const float *f = (const float *)got;
  check(D3D11CreateDevice(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, levels, 1, D3D11_SDK_VERSION, &dev, &level, &ctx), "D3D11CreateDevice");
  ID3D11PixelShader *items, *two, *carry, *count, *typed, *plus, *image, *whole, *voxels, *most, *fill, *show, *show_whole, *show_volume, *show_array, *both, *compared, *thrice, *thrice_most, *deep, *deep_fill, *more, *pair;
  ID3D11ComputeShader *twice, *copied, *more_cs;
#define PS(name) check(ID3D11Device_CreatePixelShader(dev, ps_##name##_code, sizeof ps_##name##_code, 0, &name), "CreatePixelShader")
#define CS(name) check(ID3D11Device_CreateComputeShader(dev, cs_##name##_code, sizeof cs_##name##_code, 0, &name), "CreateComputeShader")
  check(ID3D11Device_CreateVertexShader(dev, vs_cover_code, sizeof vs_cover_code, 0, &cover), "CreateVertexShader");
  PS(items); PS(two); PS(carry); PS(count); PS(typed); PS(plus); PS(image); PS(whole); PS(voxels); PS(most); PS(fill); PS(show); PS(show_whole); PS(show_volume); PS(show_array); PS(both); PS(compared);
  PS(thrice); PS(thrice_most); PS(deep); PS(deep_fill); PS(more); PS(pair); CS(twice); CS(copied);
  check(ID3D11Device_CreateComputeShader(dev, cs_more_code, sizeof cs_more_code, 0, &more_cs), "CreateComputeShader");
  check(ID3D11Device_CreateVertexShader(dev, vs_layered_code, sizeof vs_layered_code, 0, &layered), "CreateVertexShader");

  constants = buffer(32, D3D11_BIND_CONSTANT_BUFFER, 0, 0);
  target = texture(DXGI_FORMAT_R32_FLOAT, 1, 1, D3D11_BIND_RENDER_TARGET); check(ID3D11Device_CreateRenderTargetView(dev, RES(target), 0, &rtv), "CreateRenderTargetView");
  ID3D11RasterizerState *plain, *cut; ID3D11RasterizerState1 *samples; ID3D11Device1 *dev1;
  D3D11_RASTERIZER_DESC rd = {0}; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE; check(ID3D11Device_CreateRasterizerState(dev, &rd, &plain), "CreateRasterizerState");
  rd.ScissorEnable = TRUE; check(ID3D11Device_CreateRasterizerState(dev, &rd, &cut), "CreateRasterizerState");
  D3D11_RASTERIZER_DESC1 rd1 = {0}; rd1.FillMode = D3D11_FILL_SOLID; rd1.CullMode = D3D11_CULL_NONE; rd1.DepthClipEnable = TRUE; rd1.ForcedSampleCount = 4;
  check(ID3D11Device_QueryInterface(dev, &IID_ID3D11Device1, (void **)&dev1), "ID3D11Device1"); check(ID3D11Device1_CreateRasterizerState1(dev1, &rd1, &samples), "CreateRasterizerState1");
  ID3D11DeviceContext_RSSetState(ctx, plain); ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST); ID3D11DeviceContext_VSSetShader(ctx, cover, 0, 0);
  ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &constants); ID3D11DeviceContext_CSSetConstantBuffers(ctx, 0, 1, &constants);

  const UINT rw = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE, rt = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE; static const UINT none[4];
  ID3D11Buffer *tags = buffer(BYTES, rw, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 16), *raw = buffer(BYTES, rw, D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS, 0), *numbers_of = buffer(BYTES, rw, 0, 0);
  ID3D11UnorderedAccessView *to_tags = writable(tags, STRUCTURED), *to_raw = writable(raw, RAW), *to_numbers = writable(numbers_of, TYPED);

  // buffers
  viewport(0, 0, W, H); numbers(100, 0, 0, 7, 0, 0); write_alone(to_tags, to_raw); draw(two);
  words(tags, got); a = 0; for (int n = 0; n < N; n++) a += f[4 * n + 2] == (float)n + 100;
  words(raw, got); b = 0; for (int n = 0; n < N; n++) b += got[n] == (UINT)n + 7;
  printf("targetless: gpu two buffers, from slot 1 on: %u and %u of 64 elements right\n", a, b);

  write_alone(to_numbers, 0); draw(typed); words(numbers_of, got); a = 0; for (int n = 0; n < N; n++) a += got[n] == (UINT)n + 7;
  printf("targetless: gpu a typed buffer: %u of 64 elements right\n", a);

  ID3D11DeviceContext_ClearUnorderedAccessViewUint(ctx, to_tags, none); viewport(4, 1, 8, 2); numbers(100, 0, 0, 0, 0, 0); write_alone(to_tags, 0); draw(items);
  words(tags, got); a = b = 0; for (int n = 0; n < N; n++) { const int in = n % W >= 4 && n % W < 12 && n / W >= 1 && n / W < 3; a += in && f[4 * n + 2] == (float)n + 100; b += !in && f[4 * n + 2] == 0; }
  printf("targetless: gpu a viewport of 8x2 at (4, 1): %u of 16 elements right, %u of 48 not written\n", a, b);

  // what the draw before wrote is read by the next, and by a dispatch; what that wrote by a draw
  viewport(0, 0, W, H); numbers(100, 0, 0, 0, 0, 0); write_alone(to_tags, 0); draw(items); numbers(1000, 0, 0, 0, 0, 0); draw(carry);
  words(tags, got); a = 0; for (int n = 0; n < N; n++) a += f[4 * (N + n) + 2] == (float)(63 - n) + 1100;
  ID3D11DeviceContext_ClearUnorderedAccessViewUint(ctx, to_raw, none); numbers(0, 0, 0, 5, 0, 0);
  write_alone(to_raw, 0); draw(plus); draw(plus); write_alone(0, 0); compute(twice, 0, to_raw); write_alone(to_raw, 0); draw(plus); write_alone(0, 0); compute(twice, 0, to_raw);
  words(raw, got); b = 0; for (int n = 0; n < N; n++) b += got[n] == ((5 + 5) * 2 + 1 + 5) * 2 + 1;
  printf("targetless: gpu in order: %u of 64 elements from the draw before, %u of 64 through draws and dispatches\n", a, b);

  // many at once; with an output nothing takes and alpha to coverage; asked for 4 samples; a large viewport with scissors
  D3D11_BLEND_DESC bd; ID3D11BlendState *coverage; memset(&bd, 0, sizeof bd); bd.AlphaToCoverageEnable = TRUE; bd.RenderTarget[0].RenderTargetWriteMask = 15; check(ID3D11Device_CreateBlendState(dev, &bd, &coverage), "CreateBlendState");
  UINT counted[4]; const D3D11_RECT corner = {5990, 4990, 6000, 5000};
  for (int k = 0; k < 4; k++) {
    ID3D11DeviceContext_ClearUnorderedAccessViewUint(ctx, to_raw, none); write_alone(to_raw, 0);
    ID3D11DeviceContext_OMSetBlendState(ctx, k == 1 ? coverage : 0, 0, 0xFFFFFFFF); ID3D11DeviceContext_RSSetState(ctx, k == 2 ? (ID3D11RasterizerState *)samples : k == 3 ? cut : plain);
    if (k == 3) { viewport(0, 0, 6000, 5000); ID3D11DeviceContext_RSSetScissorRects(ctx, 1, &corner); }
    for (int j = 0; j < (k ? 1 : 10); j++) { if (!k) viewport((float)j, 0, 2, 1); draw(count); }
    if (!k) viewport(0, 0, W, H);
    words(raw, got); counted[k] = got[0];
  }
  printf("targetless: gpu pixels run: %u by ten draws of 2, %u with alpha to coverage, %u with 4 samples forced, %u in the corner of 6000x5000\n", counted[0], counted[1], counted[2], counted[3]);
  // (the triangle's left edge is at 0.7: the middle of the first column's pixels is not covered, one of 4 samples is)
  viewport(0.7f, 0, 8, H); numbers(0, 0, 0, 9, 0, 0);
  for (int k = 0; k < 2; k++) {
    ID3D11DeviceContext_ClearUnorderedAccessViewUint(ctx, to_numbers, none); ID3D11DeviceContext_RSSetState(ctx, k ? (ID3D11RasterizerState *)samples : plain); write_alone(to_numbers, 0); draw(typed);
    words(numbers_of, got); counted[k] = 0; for (int n = 0; n < N; n++) counted[k] += n % W < 2 && got[n] == (UINT)n + 9;
  }
  printf("targetless: gpu pixels covered in part: %u of 8 run, %u with 4 samples forced\n", counted[0], counted[1]);
  ID3D11DeviceContext_RSSetState(ctx, plain); viewport(0, 0, W, H);

  // a query counts its samples, with no pixel shader either
  D3D11_QUERY_DESC qd = {D3D11_QUERY_OCCLUSION, 0}; ID3D11Query *query; UINT64 passed = 0; check(ID3D11Device_CreateQuery(dev, &qd, &query), "CreateQuery");
  write_alone(0, 0); ID3D11DeviceContext_Begin(ctx, (ID3D11Asynchronous *)query); draw(0); ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)query);
  while (ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)query, &passed, sizeof passed, 0) == S_FALSE) Sleep(0);
  printf("targetless: gpu a query counts samples: %s\n", passed ? "yes" : "no");   // (how many, WebGPU does not say)

  // textures: read back by a copy, or drawn by the next draw
  struct { DXGI_FORMAT made, view; const char *name; ID3D11PixelShader *ps; } kinds[] = {{DXGI_FORMAT_R8G8B8A8_UNORM, 0, "R8G8B8A8_UNORM", image}, {DXGI_FORMAT_R32_FLOAT, 0, "R32_FLOAT", image}, {DXGI_FORMAT_R32_UINT, 0, "R32_UINT", whole},
    {DXGI_FORMAT_R8G8B8A8_TYPELESS, DXGI_FORMAT_R32_UINT, "R8G8B8A8_TYPELESS as R32_UINT", whole}, {DXGI_FORMAT_R32_UINT, 0, "R32_UINT, with atomics", most}, {DXGI_FORMAT_R16G16B16A16_FLOAT, 0, "R16G16B16A16_FLOAT", image}};
  for (int k = 0; k < 6; k++) {
    ID3D11Texture2D *t = texture(kinds[k].made, 1, 1, rw); ID3D11UnorderedAccessView *to = stored(t, kinds[k].view); right = 0;
    numbers(k ? 1 : 0, 3, k ? 1 : 4.0f / 255, 9, 0, 0); write_alone(to, 0); draw(kinds[k].ps);
    if (k == 4) { numbers(0, 0, 0, 0, 0, 0); draw(most); viewport(0, 0, W, H / 2); numbers(0, 0, 0, 500, 0, 0); draw(most); viewport(0, 0, W, H); }   // (the first leaves all as it is)
    if (k == 5) { draw_into(rtv); read_from(seen_as(t, 0)); draw(show); read_from(0); look(); for (int n = 0; n < N; n++) right += seen[n] == (float)n + 1 + 3; }
    else { texels(t, kinds[k].made, got); for (UINT n = 0; n < N; n++) right += k == 0 ? got[n] == 4 * n * 0x01010101u : k == 1 ? f[n] == (float)n + 1 : got[n] == n + (k == 4 && n < N / 2 ? 500 : 9); }
    printf("targetless: gpu a texture of %s: %u of 64 texels right\n", kinds[k].name, right);
  }
  ID3D11Texture3D *grid = volume(DXGI_FORMAT_R32_UINT, 1, rw); ID3D11UnorderedAccessView *to_grid = stored(grid, 0);
  write_alone(to_grid, 0); for (UINT z = 0; z < SLICES; z++) { numbers(0, 0, 0, 100 * z, z, 0); draw(voxels); }
  right = 0;
  for (UINT z = 0; z < SLICES; z++) {
    D3D11_TEXTURE2D_DESC d = {W, H, 1, 1, DXGI_FORMAT_R32_UINT, {1, 0}, D3D11_USAGE_DEFAULT, 0, 0, 0}; ID3D11Texture2D *one; const D3D11_BOX box = {0, 0, z, W, H, z + 1};
    check(ID3D11Device_CreateTexture2D(dev, &d, 0, &one), "CreateTexture2D"); ID3D11DeviceContext_CopySubresourceRegion(ctx, RES(one), 0, 0, 0, 0, RES(grid), 0, &box);
    texels(one, DXGI_FORMAT_R32_UINT, got); for (UINT n = 0; n < N; n++) right += got[n] == n + 100 * z;
  }
  printf("targetless: gpu a volume: %u of 256 texels right\n", right);

  // written by a draw into a target, read by the next into the same one, twice: as a texture's texel, and as words
  ID3D11Texture2D *sheet = texture(DXGI_FORMAT_R32_FLOAT, 1, 1, rw), *flags = texture(DXGI_FORMAT_R32_UINT, 1, 1, rw);
  ID3D11UnorderedAccessView *to_sheet = stored(sheet, 0), *to_flags = stored(flags, 0); ID3D11ShaderResourceView *from_sheet = seen_as(sheet, 0), *from_flags = seen_as(flags, 0);
  for (int k = 0; k < 2; k++) {
    ID3D11DeviceContext_ClearUnorderedAccessViewUint(ctx, to_flags, none); draw_into(rtv); viewport(0, 0, W, H);
    for (int j = 0; j < 2; j++) {
      const float base = 100 * (float)(1 + j);
      numbers(base, 1, 1, (UINT)base, 0, 0); read_from(0); write_beside(k ? to_flags : to_sheet); viewport(0, 0, W, H); draw(k ? most : image);
      write_beside(0); read_from(k ? from_flags : from_sheet); viewport(0, 2 * (float)j, W, 2); draw(k ? show_whole : show);
    }
    read_from(0); viewport(0, 0, W, H); look(); right = 0; for (int n = 0; n < N; n++) right += seen[n] == (float)n + (n < N / 2 ? 101 : 201);
    printf("targetless: gpu a texture written beside a target%s, read by the next draw: %u of 64 pixels right\n", k ? " with atomics" : "", right);
  }

  // written and read in one draw, and in one dispatch; then OMSetRenderTargets takes the written view away
  draw_into(rtv); numbers(9, 5, 0, 0, 0, 0); read_from(from_sheet); write_beside(to_sheet); draw(both); look(); a = 0; for (int n = 0; n < N; n++) a += seen[n] == 5;
  texels(sheet, DXGI_FORMAT_R32_FLOAT, got); b = 0; for (int n = 0; n < N; n++) b += f[n] == 9;
  printf("targetless: gpu a texture read and written at once: %u of 64 pixels read zeros, %u of 64 texels written", a, b);
  read_from(0); draw_into(0); compute(copied, from_sheet, to_sheet); texels(sheet, DXGI_FORMAT_R32_FLOAT, got); b = 0; for (int n = 0; n < N; n++) b += f[n] == 5; printf("; %u of 64 by a dispatch\n", b);
  draw_into(rtv); write_beside(to_sheet); draw_into(rtv); numbers(77, 0, 0, 0, 0, 0); draw(both); texels(sheet, DXGI_FORMAT_R32_FLOAT, got); b = 0; for (int n = 0; n < N; n++) b += f[n] == 5;
  printf("targetless: gpu the view to write goes with OMSetRenderTargets: %u of 64 texels kept\n", b);

  // a volume's slices, each filled with 1 + z, level 1 with 11 + z; then a slice drawn with the whole level bound to be
  // read (zeros), and with only the other level
  ID3D11Texture3D *fog = volume(DXGI_FORMAT_R16G16B16A16_FLOAT, 2, rt); ID3D11Texture2D *cards = texture(DXGI_FORMAT_R16G16B16A16_FLOAT, SLICES, 2, rt);
  for (int is_volume = 1; is_volume >= 0; is_volume--) {
    void *t = is_volume ? (void *)fog : (void *)cards; ID3D11PixelShader *reader = is_volume ? show_volume : show_array; UINT at[4] = {0};
    for (UINT m = 0; m < 2; m++) for (UINT z = 0; z < (is_volume ? SLICES >> m : SLICES); z++) { viewport(0, 0, (float)(W >> m), (float)(H >> m)); draw_into(slice_of(t, is_volume, m, z, 1)); numbers((float)(1 + z + 10 * m), 0, 0, 0, 0, 0); draw(fill); }
    ID3D11ShaderResourceView *whole_of = is_volume ? volume_levels(t, 0, 2) : layers(t, 0, 2, 0, SLICES), *first = is_volume ? volume_levels(t, 0, 1) : layers(t, 0, 1, 0, SLICES), *second = is_volume ? volume_levels(t, 1, 1) : layers(t, 1, 1, 0, SLICES);
    viewport(0, 0, W, H); draw_into(slice_of(t, is_volume, 0, 2, 1)); read_from(whole_of); numbers(0, 20, 0, 0, 1, 0); draw(reader);   // slice 2: 20
    draw_into(slice_of(t, is_volume, 0, 3, 1)); read_from(first); numbers(0, 30, 0, 0, 1, 0); draw(reader);                            // slice 3: 30
    viewport(0, 0, W, H); draw_into(slice_of(t, is_volume, 0, 1, 1)); read_from(second); viewport(0, 0, W / 2, H / 2); numbers(0, 40, 0, 0, 1, 0); draw(reader);   // slice 1's upper left quarter: 12 + 40
    viewport(0, 0, W / 2, H / 2); draw_into(slice_of(t, is_volume, 1, 0, 1)); read_from(first); numbers(0, 50, 0, 0, 0, 0); draw(reader);   // level 1's slice 0: 1 + 50
    if (!is_volume) { draw_into(slice_of(t, 0, 1, 1, 1)); read_from(layers(t, 0, 2, 2, 2)); numbers(0, 60, 0, 0, 0, 0); draw(reader); }     // level 1's slice 1, from slices 2 and 3: 20 + 60
    read_from(whole_of); draw_into(rtv);
    // (each slice looked at in a row of the target: levels 0 and 1, the left halves)
    for (UINT z = 0; z < SLICES; z++) { viewport(0, (float)z, W, 1); numbers(0, 0, 0, 0, z, 0); draw(reader); }
    look(); for (int n = 0; n < N; n++) at[0] += seen[n] == (n < W ? 1 : n < 2 * W ? (n % W < W / 2 ? 52 : 2) : n < 3 * W ? 20 : 30);
    viewport(0, 0, W, H); numbers(0, 0, 0, 0, 1, 0); draw(reader); look(); for (int n = 0; n < N; n++) at[1] += seen[n] == (n % W < W / 2 && n / W < H / 2 ? 52 : 2);
    viewport(0, 0, W / 2, H / 2); numbers(0, 0, 0, 0, 0, 1); draw(reader); look(); for (int n = 0; n < N / 2; n++) at[2] += n % W < W / 2 && seen[n] == 51;
    numbers(0, 0, 0, 0, 1, 1); draw(reader); look(); for (int n = 0; n < N / 2; n++) at[3] += n % W < W / 2 && seen[n] == (is_volume ? 12 : 80);
    printf("targetless: gpu %s that is read and drawn into: %u of 64 pixels right in its slices, %u of 64 from the level below, %u and %u of 16 from the one above\n", is_volume ? "a volume" : "an array", at[0], at[1], at[2], at[3]);
    read_from(0); draw_into(0);
  }

  // a depth buffer that is tested against and not written, compared with in the same draw
  ID3D11Texture2D *depth = texture(DXGI_FORMAT_R32_TYPELESS, 1, 1, D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE); ID3D11DepthStencilView *dsv, *dsv_read;
  D3D11_DEPTH_STENCIL_VIEW_DESC vd; memset(&vd, 0, sizeof vd); vd.Format = DXGI_FORMAT_D32_FLOAT; vd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D; check(ID3D11Device_CreateDepthStencilView(dev, RES(depth), &vd, &dsv), "CreateDepthStencilView");
  vd.Flags = D3D11_DSV_READ_ONLY_DEPTH; check(ID3D11Device_CreateDepthStencilView(dev, RES(depth), &vd, &dsv_read), "CreateDepthStencilView");
  D3D11_SHADER_RESOURCE_VIEW_DESC sd; memset(&sd, 0, sizeof sd); sd.Format = DXGI_FORMAT_R32_FLOAT; sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; sd.Texture2D.MipLevels = 1; ID3D11ShaderResourceView *from_depth = seen_as(depth, &sd);
  D3D11_DEPTH_STENCIL_DESC dd; ID3D11DepthStencilState *tested; memset(&dd, 0, sizeof dd); dd.DepthEnable = TRUE; dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO; dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL; check(ID3D11Device_CreateDepthStencilState(dev, &dd, &tested), "CreateDepthStencilState");
  D3D11_SAMPLER_DESC cd; ID3D11SamplerState *less; memset(&cd, 0, sizeof cd); cd.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_MIP_POINT; cd.AddressU = cd.AddressV = cd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; cd.MaxAnisotropy = 1; cd.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL; cd.MaxLOD = D3D11_FLOAT32_MAX;
  check(ID3D11Device_CreateSamplerState(dev, &cd, &less), "CreateSamplerState"); ID3D11DeviceContext_PSSetSamplers(ctx, 0, 1, &less);
  ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv, D3D11_CLEAR_DEPTH, 0.5f, 0); ID3D11DeviceContext_OMSetDepthStencilState(ctx, tested, 0); ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, dsv_read); read_from(from_depth);
  viewport(0, 0, W, 2); numbers(0.25f, 7, 0, 0, 0, 0); draw(compared); viewport(0, 2, W, 2); numbers(0.75f, 7, 0, 0, 0, 0); draw(compared); read_from(0); draw_into(0);
  look(); right = 0; for (int n = 0; n < N; n++) right += seen[n] == (n < N / 2 ? 8 : 7);
  printf("targetless: gpu a depth buffer tested against and compared with: %u of 64 pixels right\n", right);

  // many draws over each other that each load what the one before stored: a texture in its own format, one through a view
  // of another format, one with atomics
  enum { SIDE = 256, OVER = 24 }; static UINT square[SIDE * SIDE]; UINT end = 0; for (UINT k = 0; k < OVER; k++) end = end * 3 + k + 1;
  static const struct { DXGI_FORMAT made; const char *name; int atomics; } blends[] = {{DXGI_FORMAT_R32_UINT, "of R32_UINT", 0}, {DXGI_FORMAT_R8G8B8A8_TYPELESS, "of R8G8B8A8_TYPELESS as R32_UINT", 0}, {DXGI_FORMAT_R32_UINT, "with atomics", 1}};
  viewport(0, 0, SIDE, SIDE);
  for (int k = 0; k < 3; k++) {
    D3D11_TEXTURE2D_DESC d = {SIDE, SIDE, 1, 1, blends[k].made, {1, 0}, D3D11_USAGE_DEFAULT, rw, 0, 0}; ID3D11Texture2D *t, *back; D3D11_MAPPED_SUBRESOURCE m; ID3D11UnorderedAccessView *to;
    check(ID3D11Device_CreateTexture2D(dev, &d, 0, &t), "CreateTexture2D"); d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ; check(ID3D11Device_CreateTexture2D(dev, &d, 0, &back), "CreateTexture2D");
    to = stored(t, DXGI_FORMAT_R32_UINT); ID3D11DeviceContext_ClearUnorderedAccessViewUint(ctx, to, none); write_alone(to, 0);
    for (UINT j = 0; j < OVER; j++) { numbers(0, 0, 0, j + 1, 0, 0); draw(blends[k].atomics ? thrice_most : thrice); }
    write_alone(0, 0); ID3D11DeviceContext_CopyResource(ctx, RES(back), RES(t)); check(ID3D11DeviceContext_Map(ctx, RES(back), 0, D3D11_MAP_READ, 0, &m), "Map");
    for (int y = 0; y < SIDE; y++) memcpy(square + y * SIDE, (char *)m.pData + (size_t)y * m.RowPitch, SIDE * 4);
    ID3D11DeviceContext_Unmap(ctx, RES(back), 0); right = 0; for (int n = 0; n < SIDE * SIDE; n++) right += square[n] == end;
    printf("targetless: gpu a texture %s, loaded and stored by 24 draws: %u of 65536 texels right\n", blends[k].name, right);
  }
  viewport(0, 0, W, H);

  // a pixel shader with a depth of its own and no depth buffer: without a target, and with one
  ID3D11DeviceContext_ClearUnorderedAccessViewUint(ctx, to_raw, none); write_alone(to_raw, 0); draw(deep); words(raw, got); a = got[0];
  draw_into(rtv); numbers(6, 0, 0, 0, 0, 0); draw(deep_fill); look(); b = 0; for (int n = 0; n < N; n++) b += seen[n] == 6;
  printf("targetless: gpu a depth written with no depth buffer: %u of 64 pixels run, %u of 64 drawn into a target\n", a, b);

  // a viewport larger than WebGPU has: that draw is left out, and what the list drew before is there
  numbers(3, 0, 0, 0, 0, 0); draw(fill); write_alone(to_raw, 0); ID3D11DeviceContext_RSSetState(ctx, cut); { const D3D11_RECT ten = {0, 0, 10, 10}; ID3D11DeviceContext_RSSetScissorRects(ctx, 1, &ten); }
  viewport(0, 0, 32000, 32000); draw(count); viewport(0, 0, W, H); ID3D11DeviceContext_RSSetState(ctx, plain); look(); right = 0; for (int n = 0; n < N; n++) right += seen[n] == 3;
  printf("targetless: gpu before a draw over 32000x32000: %u of 64 pixels right\n", right);

  // a texture read, and written at once through a view of another format: by a draw, and by a dispatch
  ID3D11Texture2D *cells = texture(DXGI_FORMAT_R8G8B8A8_TYPELESS, 1, 1, rw); ID3D11UnorderedAccessView *to_cells = stored(cells, DXGI_FORMAT_R32_UINT); memset(&sd, 0, sizeof sd);
  sd.Format = DXGI_FORMAT_R32_UINT; sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; sd.Texture2D.MipLevels = 1; ID3D11ShaderResourceView *from_cells = seen_as(cells, &sd); static const UINT sevens[4] = {7, 7, 7, 7};
  numbers(0, 0, 0, 5, 0, 0); ID3D11DeviceContext_ClearUnorderedAccessViewUint(ctx, to_cells, sevens); write_alone(to_cells, 0); read_from(from_cells); draw(more); read_from(0); write_alone(0, 0);
  texels(cells, DXGI_FORMAT_R8G8B8A8_TYPELESS, got); a = 0; for (int n = 0; n < N; n++) a += got[n] == 5;
  ID3D11DeviceContext_ClearUnorderedAccessViewUint(ctx, to_cells, sevens); compute(more_cs, from_cells, to_cells); texels(cells, DXGI_FORMAT_R8G8B8A8_TYPELESS, got); b = 0; for (int n = 0; n < N; n++) b += got[n] == 5;
  printf("targetless: gpu a texture read and written at once in another format: %u of 64 texels read zeros, %u of 64 by a dispatch\n", a, b);

  // two textures written in another format by a draw into an array's layers, then one of them by a draw that chooses the layer
  ID3D11Texture2D *other = texture(DXGI_FORMAT_R8G8B8A8_TYPELESS, 1, 1, rw); ID3D11UnorderedAccessView *to_other = stored(other, DXGI_FORMAT_R32_UINT), *two_of[2] = {to_cells, to_other}; ID3D11RenderTargetView *deck = slice_of(cards, 0, 0, 0, 2);
  numbers(0, 0, 0, 21, 0, 0); ID3D11DeviceContext_OMSetRenderTargetsAndUnorderedAccessViews(ctx, 1, &deck, 0, 1, 2, two_of, 0); draw(pair);
  numbers(0, 0, 0, 22, 0, 0); ID3D11DeviceContext_VSSetShader(ctx, layered, 0, 0); ID3D11DeviceContext_PSSetShader(ctx, whole, 0, 0); ID3D11DeviceContext_DrawInstanced(ctx, 3, 2, 0, 0); ID3D11DeviceContext_VSSetShader(ctx, cover, 0, 0); draw_into(0);
  texels(cells, DXGI_FORMAT_R8G8B8A8_TYPELESS, got); a = 0; for (UINT n = 0; n < N; n++) a += got[n] == n + 22; texels(other, DXGI_FORMAT_R8G8B8A8_TYPELESS, got); b = 0; for (int n = 0; n < N; n++) b += got[n] == 21;
  printf("targetless: gpu two textures written, then one of them by a draw into two layers: %u and %u of 64 texels right\n", a, b);
  printf("targetless: done\n"); fflush(stdout);
  return 0;
}
