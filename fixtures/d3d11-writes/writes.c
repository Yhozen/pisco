// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-writes/writes.c: buffers a draw's pixel shader writes and the next draw into the same targets reads, in
// Direct3D 11. A Windows program of our own; its shaders are writes.asm's (no shader compiler, no game file).
// Direct3D runs the draws in order, whatever each writes. WebGPU takes a render pass as one use of each buffer, and
// refuses all of a list's commands when one of its passes has a buffer both written and read (docs/spec/shaders.md,
// "A buffer a draw's shader writes").
//   - a buffer written, read, written again with other numbers and read again, four draws with nothing between them: read
//     through a shader resource view, as a vertex buffer, as an index buffer, as an indirect draw's arguments, and with
//     a depth buffer, by a writer that is tested before it runs
//   - the same buffer bound to be written and read in one draw: Direct3D takes the read view away, and it reads zeros
//   - nothing bound to be written, or neither to be written nor read: the store goes nowhere, and the read gives zeros
// The targets and the buffers are read back; a line a case (" gpu ": Node's null back end draws nothing).
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <stdio.h>
#include <string.h>
#include "writes.h"

enum { W = 16, H = 4, N = W * H, BYTES = 16 * N };
static void check(HRESULT hr, const char *what) {
  if (FAILED(hr)) { printf("writes: %s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
}
static ID3D11Device *dev; static ID3D11DeviceContext *ctx;
static ID3D11Buffer *constants;
static ID3D11Texture2D *target; static ID3D11RenderTargetView *rtv; static ID3D11DepthStencilView *dsv;

static ID3D11Buffer *buffer(UINT size, UINT bind, UINT misc, UINT stride) {
  D3D11_BUFFER_DESC d = {size, D3D11_USAGE_DEFAULT, bind, 0, misc, stride}; ID3D11Buffer *b;
  check(ID3D11Device_CreateBuffer(dev, &d, 0, &b), "CreateBuffer"); return b;
}
static ID3D11Texture2D *texture(DXGI_FORMAT f, D3D11_USAGE usage, UINT bind) {
  D3D11_TEXTURE2D_DESC d = {W, H, 1, 1, f, {1, 0}, usage, bind, usage == D3D11_USAGE_STAGING ? D3D11_CPU_ACCESS_READ : 0, 0}; ID3D11Texture2D *t;
  check(ID3D11Device_CreateTexture2D(dev, &d, 0, &t), "CreateTexture2D"); return t;
}
static ID3D11UnorderedAccessView *writable(ID3D11Buffer *b, int raw) {
  D3D11_UNORDERED_ACCESS_VIEW_DESC d; ID3D11UnorderedAccessView *v;
  memset(&d, 0, sizeof d); d.Format = raw ? DXGI_FORMAT_R32_TYPELESS : DXGI_FORMAT_UNKNOWN; d.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
  d.Buffer.NumElements = raw ? BYTES / 4 : N; d.Buffer.Flags = raw ? D3D11_BUFFER_UAV_FLAG_RAW : 0;
  check(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)b, &d, &v), "CreateUnorderedAccessView"); return v;
}
// what a draw writes: cb0[0].x, the first index or a draw's vertices; what it draws: cb0[0].y
static void numbers(float base, float add, UINT first) {
  struct { float base, add, none[2]; UINT args[4]; } c = {base, add, {0, 0}, {first, 1, 0, 0}};
  ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)constants, 0, 0, &c, 0, 0);
}
static void rows(UINT first, UINT count) { const D3D11_VIEWPORT vp = {0, (float)first, W, (float)count, 0, 1}; ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp); }
// u1 for the draws that follow; the targets stay
static void write_to(ID3D11UnorderedAccessView *v) { ID3D11DeviceContext_OMSetRenderTargetsAndUnorderedAccessViews(ctx, D3D11_KEEP_RENDER_TARGETS_AND_DEPTH_STENCIL, 0, 0, 1, 1, &v, 0); }
static void read_from(ID3D11ShaderResourceView *v) { ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &v); }
static void start(int depth) {
  static const float clear[4] = {-1, -1, -1, -1};
  ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, clear); ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv, D3D11_CLEAR_DEPTH, 1, 0);
  ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, depth ? dsv : 0); rows(0, H);
}
static void seen(float to[N]) {
  static ID3D11Texture2D *back; D3D11_MAPPED_SUBRESOURCE m;
  if (!back) back = texture(DXGI_FORMAT_R32_FLOAT, D3D11_USAGE_STAGING, 0);
  ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)back, (ID3D11Resource *)target);
  check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)back, 0, D3D11_MAP_READ, 0, &m), "Map");
  for (int y = 0; y < H; y++) memcpy(to + y * W, (char *)m.pData + (size_t)y * m.RowPitch, W * 4);
  ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)back, 0);
}
// how many elements of a structured buffer have the tag n + base
static int written(ID3D11Buffer *b, float base) {
  static ID3D11Buffer *back; D3D11_MAPPED_SUBRESOURCE m; int right = 0;
  if (!back) { D3D11_BUFFER_DESC d = {BYTES, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0, 0}; check(ID3D11Device_CreateBuffer(dev, &d, 0, &back), "CreateBuffer"); }
  ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)back, (ID3D11Resource *)b);
  check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)back, 0, D3D11_MAP_READ, 0, &m), "Map");
  for (int n = 0; n < N; n++) right += ((float *)m.pData)[4 * n + 2] == (float)n + base;
  ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)back, 0); return right;
}

int main(void) {
  static const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0}; D3D_FEATURE_LEVEL level; float got[N]; int right;
  check(D3D11CreateDevice(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, levels, 1, D3D11_SDK_VERSION, &dev, &level, &ctx), "D3D11CreateDevice");
  ID3D11VertexShader *cover, *points, *numbered; ID3D11InputLayout *layout;
  ID3D11PixelShader *write, *write_early, *vertices, *indices, *args, *read, *both, *tag;
  const D3D11_INPUT_ELEMENT_DESC element = {"POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0};
  check(ID3D11Device_CreateInputLayout(dev, &element, 1, vs_points_code, sizeof vs_points_code, &layout), "CreateInputLayout");
#define VS(name, v) check(ID3D11Device_CreateVertexShader(dev, vs_##name##_code, sizeof vs_##name##_code, 0, &v), "CreateVertexShader")
#define PS(name) check(ID3D11Device_CreatePixelShader(dev, ps_##name##_code, sizeof ps_##name##_code, 0, &name), "CreatePixelShader")
  VS(cover, cover); VS(points, points); VS(numbers, numbered);
  PS(write); PS(write_early); PS(vertices); PS(indices); PS(args); PS(read); PS(both); PS(tag);

  constants = buffer(32, D3D11_BIND_CONSTANT_BUFFER, 0, 0);
  ID3D11Buffer *items = buffer(BYTES, D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 16);
  ID3D11Buffer *vb = buffer(BYTES, D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_VERTEX_BUFFER, D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS, 0);
  ID3D11Buffer *ib = buffer(BYTES, D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_INDEX_BUFFER, D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS, 0);
  ID3D11Buffer *drawn = buffer(BYTES, D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS | D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS, 0);
  ID3D11UnorderedAccessView *to_items = writable(items, 0), *to_vb = writable(vb, 1), *to_ib = writable(ib, 1), *to_drawn = writable(drawn, 1);
  ID3D11ShaderResourceView *from_items; check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)items, 0, &from_items), "CreateShaderResourceView");
  target = texture(DXGI_FORMAT_R32_FLOAT, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET);
  ID3D11Texture2D *depth = texture(DXGI_FORMAT_D32_FLOAT, D3D11_USAGE_DEFAULT, D3D11_BIND_DEPTH_STENCIL);
  check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)target, 0, &rtv), "CreateRenderTargetView");
  check(ID3D11Device_CreateDepthStencilView(dev, (ID3D11Resource *)depth, 0, &dsv), "CreateDepthStencilView");
  D3D11_DEPTH_STENCIL_DESC dd; ID3D11DepthStencilState *tested;   // (tested, not written)
  memset(&dd, 0, sizeof dd); dd.DepthEnable = TRUE; dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO; dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
  check(ID3D11Device_CreateDepthStencilState(dev, &dd, &tested), "CreateDepthStencilState");
  D3D11_RASTERIZER_DESC rd = {0}; ID3D11RasterizerState *rs; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE;
  check(ID3D11Device_CreateRasterizerState(dev, &rd, &rs), "CreateRasterizerState");
  const UINT stride = 16, zero = 0;
  ID3D11DeviceContext_RSSetState(ctx, rs); ID3D11DeviceContext_IASetInputLayout(ctx, layout); ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &constants);
#define COVER(ps) (ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST), ID3D11DeviceContext_VSSetShader(ctx, cover, 0, 0), ID3D11DeviceContext_PSSetShader(ctx, ps, 0, 0), ID3D11DeviceContext_Draw(ctx, 3, 0))
#define POINTS(vs) (ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_POINTLIST), ID3D11DeviceContext_VSSetShader(ctx, vs, 0, 0), ID3D11DeviceContext_PSSetShader(ctx, tag, 0, 0))

  // written, read, written, read: the first read draws the upper two rows, the second the lower two. Twice: the second
  // time the buffer is known as one that is written
  for (int early = 0; early < 2; early++) {
    right = 0;
    for (int again = 0; again < 2; again++) {
      start(early); ID3D11DeviceContext_OMSetDepthStencilState(ctx, early ? tested : 0, 0);
      for (int k = 0; k < 2; k++) {
        const float base = 100 * (float)(1 + k + 2 * again);
        numbers(base, 0, 0); read_from(0); write_to(to_items); rows(0, H); COVER(early ? write_early : write);
        write_to(0); read_from(from_items); rows(2 * (UINT)k, 2); COVER(read);
      }
      read_from(0); seen(got);
      for (int n = 0; n < N; n++) right += got[n] == (float)n + 100 * (float)(1 + (n >= N / 2) + 2 * again);
    }
    printf("writes: gpu read through a view%s: %d of 128 pixels right, %d of 64 elements\n", early ? ", written after a depth test" : "", right, written(items, 400));
  }
  ID3D11DeviceContext_OMSetDepthStencilState(ctx, 0, 0);

  start(0);
  for (int k = 0; k < 2; k++) {
    const float base = 100 * (float)(1 + k); ID3D11Buffer *none = 0;
    numbers(base, 0, 0); ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &none, &zero, &zero); write_to(to_vb); COVER(vertices);
    write_to(0); ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &zero); POINTS(points); ID3D11DeviceContext_Draw(ctx, N / 2, (UINT)k * N / 2);
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &none, &zero, &zero);
  }
  seen(got); right = 0;
  for (int n = 0; n < N; n++) right += got[n] == (float)n + (n < N / 2 ? 100 : 200);
  printf("writes: gpu read as a vertex buffer: %d of 64 pixels right\n", right);

  start(0);   // (pixels 5 to 20, then 40 to 55)
  for (int k = 0; k < 2; k++) {
    numbers(0, 100 * (float)(1 + k), k ? 40 : 5); ID3D11DeviceContext_IASetIndexBuffer(ctx, 0, DXGI_FORMAT_R32_UINT, 0); write_to(to_ib); COVER(indices);
    write_to(0); ID3D11DeviceContext_IASetIndexBuffer(ctx, ib, DXGI_FORMAT_R32_UINT, 0); POINTS(numbered); ID3D11DeviceContext_DrawIndexed(ctx, W, 0, 0);
  }
  ID3D11DeviceContext_IASetIndexBuffer(ctx, 0, DXGI_FORMAT_R32_UINT, 0);
  seen(got); right = 0;
  for (int n = 0; n < N; n++) right += got[n] == (n >= 5 && n < 21 ? (float)n + 100 : n >= 40 && n < 56 ? (float)n + 200 : -1);
  printf("writes: gpu read as an index buffer: %d of 64 pixels right\n", right);

  start(0);   // (50 points, then 20 over them)
  for (int k = 0; k < 2; k++) {
    numbers(0, 100 * (float)(1 + k), k ? 20 : 50); write_to(to_drawn); COVER(args);
    write_to(0); POINTS(numbered); ID3D11DeviceContext_DrawInstancedIndirect(ctx, drawn, 0);
  }
  seen(got); right = 0;
  for (int n = 0; n < N; n++) right += got[n] == (n < 20 ? (float)n + 200 : n < 50 ? (float)n + 100 : -1);
  printf("writes: gpu read as an indirect draw's arguments: %d of 64 pixels right\n", right);

  // written and read in one draw: it reads zeros, and what it writes is there for the next
  start(0); numbers(700, 5, 0); read_from(from_items); write_to(to_items); COVER(both); seen(got); right = 0;
  for (int n = 0; n < N; n++) right += got[n] == 5;
  printf("writes: gpu bound to be written and read at once: %d of 64 pixels read zeros, %d of 64 elements written\n", right, written(items, 700));

  // nothing bound to be written; then nothing to be read either
  start(0); numbers(800, 6, 0); read_from(from_items); write_to(0); COVER(both); seen(got); right = 0;
  for (int n = 0; n < N; n++) right += got[n] == (float)n + 706;
  printf("writes: gpu nothing bound to be written: %d of 64 pixels right", right);
  read_from(0); COVER(both); COVER(read); seen(got); right = 0;
  for (int n = 0; n < N; n++) right += got[n] == 6;
  printf(", %d of 64 read zeros where nothing is bound, %d of 64 elements kept\n", right, written(items, 700));
  printf("writes: done\n"); fflush(stdout);
  return 0;
}
