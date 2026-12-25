// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-numbers/numbers.c: the numbers of a vertex and of an instance (SV_VertexID, SV_InstanceID) in Direct3D
// 11's draws. A Windows program of our own; its shaders are numbers.asm's (no shader compiler, no game file).
// The Direct3D 11.3 functional specification, 8.16 and 8.18: the vertex's number is an indexed draw's index, or counts
// from 0; the instance's counts from 0. BaseVertexLocation, StartVertexLocation and StartInstanceLocation say where in
// the vertex buffers the data is, and are not in the numbers. WebGPU's vertex_index and instance_index count them
// (docs/spec/shaders.md, "The number of a vertex and of an instance").
//
// Each draw is of points into a target of 16 x 4 pixels: a vertex's place and tag (100 + its place in the buffer) are
// in slot 0, 8 bytes each, another tag (200 + the place) in slot 1, 4 bytes each, an instance's row and tag (300 +)
// in slot 2. The pixel keeps both numbers and the three tags; the program reads them back and prints the numbers of
// each vertex drawn, in order, and how many had the tags Direct3D's rules give them (the lines with " gpu ": Node's
// null back end draws nothing).
//
// Then two input layouts that WebGPU has no pipeline for as they are, each drawn with once:
//   - elements of 32-bit numbers of another kind than the shader's inputs, which has their bits
//   - a layout that names an input twice. PISCO takes the first. What Direct3D 11 does is not known to us (its debug
//     layer has a message for it, CREATEINPUTLAYOUT_DUPLICATESEMANTIC): the line says what PISCO does
// Then two draws whose targets have another kind of number than the pixel shader's outputs: floats into R32G32B32A32_UINT
// and R32_SINT, integers into R32G32B32A32_FLOAT and R32_FLOAT. PISCO gives the targets their bits. What Direct3D 11
// gives them we have not measured (its debug layer has a message for it, DEVICE_DRAW_PS_OUTPUT_TYPE_MISMATCH)
// Then three draws whose pixel shader reads inputs that the vertex shader does not give: its only one, with the position
// in its signature and without, and two of four. Direct3D 11 leaves their values open; PISCO gives zeros
// Then a triangle whose pixel shader reads four of its vertex shader's 31 outputs, each interpolated in another way
// (noperspective, centroid, constant, both of the first two): the values are Direct3D's rules'
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "numbers.h"

static void check(HRESULT hr, const char *what) {
  if (FAILED(hr)) { printf("numbers: %s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
}
static ID3D11Device *dev; static ID3D11DeviceContext *ctx;
enum { W = 16, H = 4, VERTICES = 64, INSTANCES = 8 };

static ID3D11Buffer *buffer(UINT bind, UINT misc, const void *data, UINT size) {
  D3D11_BUFFER_DESC d = {size, D3D11_USAGE_DEFAULT, bind, 0, misc, 0}; D3D11_SUBRESOURCE_DATA s = {data, 0, 0}; ID3D11Buffer *b;
  check(ID3D11Device_CreateBuffer(dev, &d, &s, &b), "CreateBuffer"); return b;
}
static ID3D11Texture2D *texture(DXGI_FORMAT format, int staging) {
  D3D11_TEXTURE2D_DESC d = {W, H, 1, 1, format, {1, 0}, staging ? D3D11_USAGE_STAGING : D3D11_USAGE_DEFAULT, staging ? 0 : D3D11_BIND_RENDER_TARGET, staging ? D3D11_CPU_ACCESS_READ : 0, 0};
  ID3D11Texture2D *t; check(ID3D11Device_CreateTexture2D(dev, &d, 0, &t), "CreateTexture2D"); return t;
}

enum { PLAIN, INDEXED, INSTANCED, INDEXED_INSTANCED, INDEXED_INDIRECT };
enum { BOTH, NEITHER, ONLY };   // (the vertex shader: reads both numbers and the buffers, the buffers only, the numbers only)
typedef struct {
  const char *name; int how, shader;
  UINT count; int first;                 // vertices or indices; the first vertex, or the base vertex
  UINT instances, first_instance;
  UINT from, from1, stride1;             // where slots 0 and 1 are bound, in vertices; slot 1's stride
} Case;
static const Case cases[] = {
  {"Draw", PLAIN, BOTH, 3, 0, 1, 0, 0, 0, 4},
  {"Draw from vertex 4", PLAIN, BOTH, 3, 4, 1, 0, 0, 0, 4},
  {"DrawIndexed", INDEXED, BOTH, 3, 0, 1, 0, 0, 0, 4},
  {"DrawIndexed, base vertex 5", INDEXED, BOTH, 3, 5, 1, 0, 0, 0, 4},
  {"DrawIndexed, base vertex 0 after it", INDEXED, BOTH, 3, 0, 1, 0, 0, 0, 4},
  {"DrawIndexed, base vertex -2, the buffers bound from vertex 6", INDEXED, BOTH, 3, -2, 1, 0, 6, 6, 4},
  {"DrawInstanced from vertex 4 and instance 2", INSTANCED, BOTH, 3, 4, 2, 2, 0, 0, 4},
  {"DrawIndexedInstanced, base vertex 5, from instance 2", INDEXED_INSTANCED, BOTH, 3, 5, 2, 2, 0, 0, 4},
  {"DrawIndexedInstanced, base vertex 5, from instance 0 after it", INDEXED_INSTANCED, BOTH, 3, 5, 2, 0, 0, 0, 4},
  {"a stride of 0 in slot 1, base vertex 5", INDEXED, BOTH, 3, 5, 1, 0, 0, 0, 0},
  {"a shader that reads neither, base vertex 5, from instance 1", INDEXED_INSTANCED, NEITHER, 3, 5, 1, 1, 0, 0, 4},
  {"a shader that reads both after it", INDEXED_INSTANCED, BOTH, 3, 5, 1, 1, 0, 0, 4},
  {"slot 1 ends before the base vertex", INDEXED, BOTH, 3, 5, 1, 0, 0, VERTICES - 4, 4},
  {"no vertex buffer, Draw from vertex 4", PLAIN, ONLY, 3, 4, 1, 0, 0, 0, 4},
  {"no vertex buffer, DrawIndexed, base vertex 5", INDEXED, ONLY, 3, 5, 1, 0, 0, 0, 4},
  {"no vertex buffer, DrawInstanced from vertex 4 and instance 1", INSTANCED, ONLY, 3, 4, 2, 1, 0, 0, 4},
  // the two that PISCO does not do as Direct3D: the numbers count the base vertex (Direct3D's are 3 5 4)
  {"not as Direct3D: base vertex -2, the buffers bound from their start", INDEXED, BOTH, 3, -2, 1, 0, 0, 0, 4},
  {"not as Direct3D: DrawIndexedInstancedIndirect, base vertex 5", INDEXED_INDIRECT, BOTH, 3, 5, 1, 0, 0, 0, 4},
};
// slot 3 of the layouts below
typedef struct { float four[4]; float two[2]; int one; } Kinds;
static const unsigned short indices[3] = {3, 5, 4};

static ID3D11RenderTargetView *rtv[2]; static ID3D11Texture2D *t[2], *back[2]; static D3D11_MAPPED_SUBRESOURCE m[2];
static void start(void) {
  static const D3D11_VIEWPORT vp = {0, 0, W, H, 0, 1}; static const float clear[4] = {-1, -1, -1, -1};
  ID3D11DeviceContext_OMSetRenderTargets(ctx, 2, rtv, 0); ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
  for (int j = 0; j < 2; j++) ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv[j], clear);
}
static void map(void) {
  for (int j = 0; j < 2; j++) {
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)back[j], (ID3D11Resource *)t[j]);
    check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)back[j], 0, D3D11_MAP_READ, 0, &m[j]), "Map");
  }
}
static void unmap(void) { for (int j = 0; j < 2; j++) ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)back[j], 0); }

int main(void) {
  static const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0}; D3D_FEATURE_LEVEL level;
  static float slot0[VERTICES][2], slot1[VERTICES], slot2[INSTANCES][2];
  check(D3D11CreateDevice(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, levels, 1, D3D11_SDK_VERSION, &dev, &level, &ctx), "D3D11CreateDevice");
  for (int k = 0; k < VERTICES; k++) { slot0[k][0] = ((float)(k % W) + 0.5f) * 2 / W - 1; slot0[k][1] = 100 + (float)k; slot1[k] = 200 + (float)k; }
  for (int k = 0; k < INSTANCES; k++) { slot2[k][0] = 1 - ((float)(k % H) + 0.5f) * 2 / H; slot2[k][1] = 300 + (float)k; }

  static const D3D11_INPUT_ELEMENT_DESC elements[] = {
    {"PLACE", 0, DXGI_FORMAT_R32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0}, {"TAG", 0, DXGI_FORMAT_R32_FLOAT, 0, 4, D3D11_INPUT_PER_VERTEX_DATA, 0},
    {"TAG", 1, DXGI_FORMAT_R32_FLOAT, 1, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
    {"ROW", 0, DXGI_FORMAT_R32_FLOAT, 2, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1}, {"TAG", 2, DXGI_FORMAT_R32_FLOAT, 2, 4, D3D11_INPUT_PER_INSTANCE_DATA, 1}};
  ID3D11InputLayout *layout; ID3D11VertexShader *vs[3]; ID3D11PixelShader *ps;
  check(ID3D11Device_CreateInputLayout(dev, elements, 5, vs_code, sizeof vs_code, &layout), "CreateInputLayout");
  check(ID3D11Device_CreateVertexShader(dev, vs_code, sizeof vs_code, 0, &vs[BOTH]), "CreateVertexShader");
  check(ID3D11Device_CreateVertexShader(dev, vs_none_code, sizeof vs_none_code, 0, &vs[NEITHER]), "CreateVertexShader");
  check(ID3D11Device_CreateVertexShader(dev, vs_only_code, sizeof vs_only_code, 0, &vs[ONLY]), "CreateVertexShader");
  check(ID3D11Device_CreatePixelShader(dev, ps_code, sizeof ps_code, 0, &ps), "CreatePixelShader");

  ID3D11Buffer *vb[3] = {buffer(D3D11_BIND_VERTEX_BUFFER, 0, slot0, sizeof slot0), buffer(D3D11_BIND_VERTEX_BUFFER, 0, slot1, sizeof slot1), buffer(D3D11_BIND_VERTEX_BUFFER, 0, slot2, sizeof slot2)};
  ID3D11Buffer *none[3] = {0}, *ib = buffer(D3D11_BIND_INDEX_BUFFER, 0, indices, sizeof indices);
  for (int k = 0; k < 2; k++) for (int staging = 0; staging < 2; staging++) (staging ? back : t)[k] = texture(k ? DXGI_FORMAT_R32_FLOAT : DXGI_FORMAT_R32G32B32A32_FLOAT, staging);
  for (int k = 0; k < 2; k++) check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)t[k], 0, &rtv[k]), "CreateRenderTargetView");
  const int n = sizeof cases / sizeof cases[0];
  printf("numbers: %d draws\n", n);

  for (int i = 0; i < n; i++) {
    const Case *k = &cases[i]; const int indexed = k->how == INDEXED || k->how == INDEXED_INSTANCED || k->how == INDEXED_INDIRECT;
    UINT strides[3] = {8, k->stride1, 8}, offsets[3] = {8 * k->from, 4 * k->from1, 0};
    start();
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_POINTLIST);
    ID3D11DeviceContext_IASetInputLayout(ctx, k->shader == ONLY ? 0 : layout);
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 3, k->shader == ONLY ? none : vb, strides, offsets);
    ID3D11DeviceContext_IASetIndexBuffer(ctx, ib, DXGI_FORMAT_R16_UINT, 0);
    ID3D11DeviceContext_VSSetShader(ctx, vs[k->shader], 0, 0); ID3D11DeviceContext_PSSetShader(ctx, ps, 0, 0);
    switch (k->how) {
      case PLAIN: ID3D11DeviceContext_Draw(ctx, k->count, (UINT)k->first); break;
      case INDEXED: ID3D11DeviceContext_DrawIndexed(ctx, k->count, 0, k->first); break;
      case INSTANCED: ID3D11DeviceContext_DrawInstanced(ctx, k->count, k->instances, (UINT)k->first, k->first_instance); break;
      case INDEXED_INSTANCED: ID3D11DeviceContext_DrawIndexedInstanced(ctx, k->count, k->instances, 0, k->first, k->first_instance); break;
      default: {
        const UINT args[5] = {k->count, k->instances, 0, (UINT)k->first, k->first_instance}; ID3D11Buffer *b = buffer(0, D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS, args, sizeof args);
        ID3D11DeviceContext_DrawIndexedInstancedIndirect(ctx, b, 0); ID3D11Buffer_Release(b);
      }
    }
    map();
    printf("numbers: gpu %s: vertex/instance", k->name);
    int right = 0;
    for (UINT s = 0; s < k->instances; s++) for (UINT j = 0; j < k->count; j++) {
      const int number = indexed ? indices[j] : (int)j, at = number + k->first + (int)k->from, at1 = number + k->first + (int)k->from1, inst = (int)(s + k->first_instance);
      const int x = k->shader == ONLY ? number : at % W, y = k->shader == ONLY ? (int)s : inst % H;
      const float *p = (const float *)((const char *)m[0].pData + (size_t)y * m[0].RowPitch) + 4 * x, *q = (const float *)((const char *)m[1].pData + (size_t)y * m[1].RowPitch) + x;
      const float tag1 = !k->stride1 ? 200 + (float)k->from1 : at1 < VERTICES ? 200 + (float)at1 : 0;
      printf("%s %g/%g", j || !s ? "" : ",", (double)p[0], (double)p[1]);
      right += k->shader == ONLY ? p[2] == 0 : p[2] == 100 + (float)at && p[3] == tag1 && *q == 300 + (float)inst;
    }
    printf("; %d of %u with their data\n", right, k->instances * k->count);
    unmap();
  }

  // the two layouts: three points from vertex 1, in row 0
  static const D3D11_INPUT_ELEMENT_DESC kinds[] = {
    {"PLACE", 0, DXGI_FORMAT_R32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0}, {"TAG", 0, DXGI_FORMAT_R32_FLOAT, 0, 4, D3D11_INPUT_PER_VERTEX_DATA, 0},
    {"ROW", 0, DXGI_FORMAT_R32_FLOAT, 2, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1},
    {"BITS", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 3, 0, D3D11_INPUT_PER_VERTEX_DATA, 0}, {"BITS", 1, DXGI_FORMAT_R32G32_UINT, 3, 16, D3D11_INPUT_PER_VERTEX_DATA, 0}, {"BITS", 2, DXGI_FORMAT_R32_SINT, 3, 24, D3D11_INPUT_PER_VERTEX_DATA, 0}};
  static const D3D11_INPUT_ELEMENT_DESC twice[] = {
    {"PLACE", 0, DXGI_FORMAT_R32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0}, {"TAG", 0, DXGI_FORMAT_R32_FLOAT, 0, 4, D3D11_INPUT_PER_VERTEX_DATA, 0}, {"TAG", 0, DXGI_FORMAT_R32_FLOAT, 1, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
    {"TAG", 1, DXGI_FORMAT_R32_FLOAT, 1, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
    {"ROW", 0, DXGI_FORMAT_R32_FLOAT, 2, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1}, {"TAG", 2, DXGI_FORMAT_R32_FLOAT, 2, 4, D3D11_INPUT_PER_INSTANCE_DATA, 1}};
  static Kinds slot3[VERTICES]; ID3D11InputLayout *other[2]; ID3D11VertexShader *vs_kinds;
  for (int k = 0; k < VERTICES; k++) slot3[k] = (Kinds){{400 + (float)k, 0, 0, -1.5f * (float)k}, {0, 500 + (float)k}, -(k + 1) * 0x1000000};
  check(ID3D11Device_CreateVertexShader(dev, vs_kinds_code, sizeof vs_kinds_code, 0, &vs_kinds), "CreateVertexShader");
  check(ID3D11Device_CreateInputLayout(dev, kinds, sizeof kinds / sizeof kinds[0], vs_kinds_code, sizeof vs_kinds_code, &other[0]), "CreateInputLayout");
  check(ID3D11Device_CreateInputLayout(dev, twice, sizeof twice / sizeof twice[0], vs_code, sizeof vs_code, &other[1]), "CreateInputLayout");
  ID3D11Buffer *four[4] = {vb[0], vb[1], vb[2], buffer(D3D11_BIND_VERTEX_BUFFER, 0, slot3, sizeof slot3)};
  for (int i = 0; i < 2; i++) {
    static const UINT strides[4] = {8, 4, 8, sizeof(Kinds)}, offsets[4] = {0}; int right = 0;
    start(); ID3D11DeviceContext_IASetInputLayout(ctx, other[i]); ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 4, four, strides, offsets);
    ID3D11DeviceContext_VSSetShader(ctx, i ? vs[BOTH] : vs_kinds, 0, 0); ID3D11DeviceContext_Draw(ctx, 3, 1); map();
    for (int k = 1; k < 4; k++) {
      const float *p = (const float *)m[0].pData + 4 * k, *q = (const float *)m[1].pData + k, at = (float)k;
      right += i ? p[2] == 100 + at && p[3] == 200 + at && q[0] == 300 : p[0] == 400 + at && p[1] == -1.5f * at && p[2] == 100 + at && p[3] == 500 + at && q[0] == 255 - at;
    }
    printf(i ? "numbers: gpu a layout that names an input twice: %d of 3 with the first element's data\n" : "numbers: gpu elements of another kind of number than the shader's inputs: %d of 3 with their bits\n", right);
    unmap();
  }
  // the targets of another kind: the first case's draw. Read back, both ways, they are the floats
  ID3D11Texture2D *whole[2]; ID3D11RenderTargetView *whole_rtv[2]; ID3D11PixelShader *ps_bits;
  static const UINT strides[3] = {8, 4, 8}, offsets[3] = {0};
  check(ID3D11Device_CreatePixelShader(dev, ps_bits_code, sizeof ps_bits_code, 0, &ps_bits), "CreatePixelShader");
  for (int k = 0; k < 2; k++) { whole[k] = texture(k ? DXGI_FORMAT_R32_SINT : DXGI_FORMAT_R32G32B32A32_UINT, 0); check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)whole[k], 0, &whole_rtv[k]), "CreateRenderTargetView"); }
  ID3D11DeviceContext_IASetInputLayout(ctx, layout); ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 3, vb, strides, offsets); ID3D11DeviceContext_VSSetShader(ctx, vs[BOTH], 0, 0);
  for (int i = 0; i < 2; i++) {
    static const float clear[4] = {0}; int right = 0; ID3D11Texture2D *wb[2];
    start(); if (!i) { ID3D11DeviceContext_OMSetRenderTargets(ctx, 2, whole_rtv, 0); for (int j = 0; j < 2; j++) ID3D11DeviceContext_ClearRenderTargetView(ctx, whole_rtv[j], clear); }
    ID3D11DeviceContext_PSSetShader(ctx, i ? ps_bits : ps, 0, 0); ID3D11DeviceContext_Draw(ctx, 3, 1);
    if (i) map(); else for (int j = 0; j < 2; j++) {
      wb[j] = texture(j ? DXGI_FORMAT_R32_SINT : DXGI_FORMAT_R32G32B32A32_UINT, 1); ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)wb[j], (ID3D11Resource *)whole[j]);
      check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)wb[j], 0, D3D11_MAP_READ, 0, &m[j]), "Map");
    }
    for (int k = 1; k < 4; k++) { const float *p = (const float *)m[0].pData + 4 * k, *q = (const float *)m[1].pData + k; right += p[0] == (float)(k - 1) && p[1] == 0 && p[2] == 100 + (float)k && p[3] == 200 + (float)k && *q == 300; }
    printf("numbers: gpu %s: %d of 3 with their bits\n", i ? "integers into targets of floats" : "floats into targets of integers", right);
    if (i) unmap(); else for (int j = 0; j < 2; j++) ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)wb[j], 0);
  }
  // the inputs not given: the first case's draw. Each colour has a constant added to what is not given
  static const struct { const char *name; const unsigned char *code; SIZE_T size; int vs; } less[] = {
    {"an input not given, and a constant added", ps_one_code, sizeof ps_one_code, 1},
    {"the same without a position in the signature", ps_alone_code, sizeof ps_alone_code, 1},
    {"two of four inputs not given, and constants added", ps_four_code, sizeof ps_four_code, 0}};
  ID3D11VertexShader *vs_place;
  check(ID3D11Device_CreateVertexShader(dev, vs_place_code, sizeof vs_place_code, 0, &vs_place), "CreateVertexShader");
  for (int i = 0; i < 3; i++) {
    ID3D11PixelShader *p3; int right = 0;
    check(ID3D11Device_CreatePixelShader(dev, less[i].code, less[i].size, 0, &p3), "CreatePixelShader");
    start(); ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, rtv, 0);
    ID3D11DeviceContext_VSSetShader(ctx, less[i].vs ? vs_place : vs[BOTH], 0, 0); ID3D11DeviceContext_PSSetShader(ctx, p3, 0, 0); ID3D11DeviceContext_Draw(ctx, 3, 1); map();
    for (int k = 1; k < 4; k++) {
      const float *p = (const float *)m[0].pData + 4 * k;
      right += p[0] == (less[i].vs ? 1 : 100 + (float)k) && p[1] == (less[i].vs ? 2 : 300) && p[2] == 3 && p[3] == 4;
    }
    printf("numbers: gpu %s: %d of 3 with zeros\n", less[i].name, right);
    unmap();
  }
  // each input interpolated in its own way, which Direct3D has from the pixel shader alone; and more outputs than are read
  {
    ID3D11VertexShader *many; ID3D11PixelShader *ways; int right = 0;
    check(ID3D11Device_CreateVertexShader(dev, vs_many_code, sizeof vs_many_code, 0, &many), "CreateVertexShader");
    check(ID3D11Device_CreatePixelShader(dev, ps_ways_code, sizeof ps_ways_code, 0, &ways), "CreatePixelShader");
    start(); ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, rtv, 0); ID3D11DeviceContext_IASetInputLayout(ctx, 0);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, many, 0, 0); ID3D11DeviceContext_PSSetShader(ctx, ways, 0, 0); ID3D11DeviceContext_Draw(ctx, 3, 0); map();
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
      // (the pixel's shares of the corners; in perspective each is divided by its corner's w)
      const float *p = (const float *)((const char *)m[0].pData + (size_t)y * m[0].RowPitch) + 4 * x;
      const double c = ((double)x + 0.5) / W / 2, b = (1 - ((double)y + 0.5) / H) / 2, a = 1 - b - c, persp = b / 2 / (a + b / 2 + c / 3);
      right += fabs(p[0] - b) < 1e-4 && fabs(p[1] - persp) < 1e-4 && p[2] == 5 && fabs(p[3] - b) < 1e-4;
    }
    printf("numbers: gpu four inputs, each interpolated in its own way, of 31 outputs: %d of %d by Direct3D's rules\n", right, W * H);
    unmap();
  }
  printf("numbers: done\n"); fflush(stdout);
  return 0;
}
