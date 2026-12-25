// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-geometry/geometry.c: draws whose geometry shaders make triangles of triangles and of lines
// (docs/spec/shaders.md, "A geometry shader that makes triangles"). A Windows program of our own; its shaders are
// geometry.asm's (no shader compiler, no game file).
//
// Each draw is into an array of 4 slices of 16 x 8 pixels, from two vertex buffers, one of them of instances. The program
// reads the slices back and prints each that has anything, a digit a pixel (.: nothing drawn, /: the next row): of the
// triangle's first vertex the value, or its number, or the primitive's, or the instance's. Lines with " gpu " are of the
// pixels: Node's null back end draws nothing.
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <stdio.h>
#include <string.h>
#include "geometry.h"

static void check(HRESULT hr, const char *what) {
  if (FAILED(hr)) { printf("geometry: %s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
}
static ID3D11Device *dev; static ID3D11DeviceContext *ctx;
enum { W = 16, H = 8, SLICES = 4 };
#define COLOUR DXGI_FORMAT_R32G32B32A32_FLOAT

static ID3D11Buffer *buffer(UINT bind, UINT misc, UINT stride, const void *data, UINT size) {
  D3D11_BUFFER_DESC d = {size, D3D11_USAGE_DEFAULT, bind, 0, misc, stride}; D3D11_SUBRESOURCE_DATA s = {data, 0, 0}; ID3D11Buffer *b;
  check(ID3D11Device_CreateBuffer(dev, &d, &s, &b), "CreateBuffer"); return b;
}

// The vertices: a place in pixels, a value. LIST: three triangles beside each other, their first vertices of the values
// 1, 4 and 7. STRIP: 8, two above each other every 4 pixels, of the values 1 to 8. LINE: 4 on the third row
typedef struct { float x, y; unsigned char value[4]; } Vertex;
enum { LIST = 0, STRIP = 9, LINE = 17, VERTICES = 21, BEFORE = 20 };   // (BEFORE: bytes of the buffer in front of the first)
static struct { char before[BEFORE]; Vertex v[VERTICES]; } vertices;
static const struct { short x, y; unsigned short unread, mark; } instances[4] = {{0, 0, 9, 0}, {0, 4, 9, 2}, {4, 0, 9, 4}, {4, 4, 9, 6}};
static const unsigned short shorts[] = {60000, 60000, 60000, 60000, 0, 1, 2, 6, 7, 8,   // (LIST's first and last)
  0, 1, 2, 3, 0xFFFF, 3, 0xFFFF, 4, 5, 6, 7};                                           // (STRIP's: a square, one alone, a square)
static const UINT words[] = {LINE, LINE + 1, 0xFFFFFFFF, LINE + 1, LINE + 2, LINE + 3, 3, 4, 5};
// (LIST's values and the instances again, packed: a byte a value; 5 bytes a vertex, the value the last but one, as blue is
// first; 6 bytes an instance)
static unsigned char bytes[9], fives[9 * 5];
static const short sixes[] = {0, 0, 0, 0, 4, 2, 4, 0, 4, 4, 4, 6};
enum { FROM_LIST = 1, FROM_STRIP = 7, OF_LINES = 0, OF_TRIANGLE = 6 };                    // (first indices; the short ones' buffer begins 6 bytes on)
// (an indirect draw's: 4 words that are none, then one's without indices and one's with)
static const UINT arguments[] = {77, 77, 77, 77, 6, 2, LIST + 3, 1, 6, 2, FROM_LIST, 0, 1};

static ID3D11Texture2D *target, *back; static ID3D11RenderTargetView *view;
static ID3D11Buffer *vb, *vb_instances, *ib_shorts, *ib_words, *args, *cb_vs, *cb_gs, *cb_ps;
static ID3D11InputLayout *layout, *layout_two, *layout_bytes, *layout_between, *layout_plain; static ID3D11VertexShader *vs; static ID3D11PixelShader *ps, *ps_own, *ps_shared; static ID3D11ShaderResourceView *on;
static ID3D11RasterizerState *faces[2];

enum { VALUE, NUMBER, PRIMITIVE, INSTANCE };
// what every draw begins with: the state, the slices empty, what is shown
static void begin(ID3D11GeometryShader *gs, int shown, D3D11_PRIMITIVE_TOPOLOGY topology) {
  static const float nothing[4] = {-1, -1, -1, -1}; const D3D11_VIEWPORT vp = {0, 0, W, H, 0, 1}; const float shows[4] = {shown == VALUE, shown == NUMBER, shown == PRIMITIVE, shown == INSTANCE};
  ID3D11Buffer *const buffers[2] = {vb, vb_instances}; static const UINT strides[2] = {sizeof(Vertex), sizeof instances[0]}, offsets[2] = {BEFORE, 0};
  ID3D11DeviceContext_ClearState(ctx); ID3D11DeviceContext_ClearRenderTargetView(ctx, view, nothing);
  ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &view, 0); ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp); ID3D11DeviceContext_RSSetState(ctx, faces[0]);
  ID3D11DeviceContext_IASetInputLayout(ctx, layout); ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 2, buffers, strides, offsets); ID3D11DeviceContext_IASetPrimitiveTopology(ctx, topology);
  ID3D11DeviceContext_VSSetShader(ctx, vs, 0, 0); ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &cb_vs);
  ID3D11DeviceContext_GSSetShader(ctx, gs, 0, 0); ID3D11DeviceContext_GSSetConstantBuffers(ctx, 0, 1, &cb_gs); ID3D11DeviceContext_GSSetShaderResources(ctx, 0, 1, &on);
  ID3D11DeviceContext_PSSetShader(ctx, ps, 0, 0); ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &cb_ps);
  ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)cb_ps, 0, 0, shows, 0, 0);
}
static void show(const char *name) {
  char line[SLICES * ((W + 1) * H + 16)] = " nothing"; int to = 0;
  for (UINT k = 0; k < SLICES; k++) {
    D3D11_MAPPED_SUBRESOURCE m; char out[(W + 1) * H]; int at = 0, drawn = 0;
    ID3D11DeviceContext_CopySubresourceRegion(ctx, (ID3D11Resource *)back, 0, 0, 0, 0, (ID3D11Resource *)target, k, 0);
    check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)back, 0, D3D11_MAP_READ, 0, &m), "Map");
    for (UINT y = 0; y < H; y++) {
      if (y) out[at++] = '/';
      for (UINT x = 0; x < W; x++) { const float v = ((const float *)((const char *)m.pData + (size_t)y * m.RowPitch))[4 * x]; drawn += v != -1; out[at++] = v == -1 ? '.' : v >= 0 && v < 10 ? (char)('0' + (int)v) : v >= 10 && v < 36 ? (char)('a' + (int)v - 10) : '?'; }
    }
    out[at] = 0; ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)back, 0);
    if (drawn) to += sprintf(line + to, "%s slice %u %s", to ? "," : "", k, out);
  }
  printf("geometry: gpu %s:%s\n", name, line);
}

int main(void) {
  static const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0}; D3D_FEATURE_LEVEL level;
  check(D3D11CreateDevice(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, levels, 1, D3D11_SDK_VERSION, &dev, &level, &ctx), "D3D11CreateDevice");
  for (int k = 0; k < 3; k++) for (int j = 0; j < 3; j++) vertices.v[LIST + 3 * k + j] = (Vertex){4 * k + (j == 1 ? 3.5f : 0), j == 2 ? 3.5f : 0, {(unsigned char)(1 + 3 * k + j), 99, 99, 99}};
  for (int k = 0; k < 8; k++) vertices.v[STRIP + k] = (Vertex){(float)(k / 2 * 4), k & 1 ? 0.0f : 4.0f, {(unsigned char)(1 + k), 99, 99, 99}};
  for (int k = 0; k < 4; k++) vertices.v[LINE + k] = (Vertex){(float)(4 * k), 2, {(unsigned char)(1 + k), 99, 99, 99}};

  enum { COPIES, SLICE, MIXED, LINES, TWICE, PASSED, COUNTED, POINTS, SHADERS }; ID3D11GeometryShader *gs[SHADERS];
  static const struct { const unsigned char *code; SIZE_T size; } made[SHADERS] = {{copies_code, sizeof copies_code}, {slices_code, sizeof slices_code}, {mixed_code, sizeof mixed_code}, {lines_code, sizeof lines_code}, {twice_code, sizeof twice_code}, {passed_code, sizeof passed_code}, {counted_code, sizeof counted_code}, {points_code, sizeof points_code}};
  for (int k = 0; k < SHADERS; k++) check(ID3D11Device_CreateGeometryShader(dev, made[k].code, made[k].size, 0, &gs[k]), "CreateGeometryShader");
  check(ID3D11Device_CreateVertexShader(dev, vs_code, sizeof vs_code, 0, &vs), "CreateVertexShader"); check(ID3D11Device_CreatePixelShader(dev, ps_code, sizeof ps_code, 0, &ps), "CreatePixelShader");
  check(ID3D11Device_CreatePixelShader(dev, ps_own_code, sizeof ps_own_code, 0, &ps_own), "CreatePixelShader"); check(ID3D11Device_CreatePixelShader(dev, ps_shared_code, sizeof ps_shared_code, 0, &ps_shared), "CreatePixelShader");
  D3D11_INPUT_ELEMENT_DESC elements[] = {
    {"PLACE", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0}, {"VALUE", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0},
    {"UNREAD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
    {"SHIFT", 0, DXGI_FORMAT_R16G16_SINT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1}, {"MARK", 0, DXGI_FORMAT_R16_UINT, 1, 6, D3D11_INPUT_PER_INSTANCE_DATA, 1}};
  check(ID3D11Device_CreateInputLayout(dev, elements, 5, vs_code, sizeof vs_code, &layout), "CreateInputLayout");
  elements[3].InstanceDataStepRate = elements[4].InstanceDataStepRate = 2;   // (an element for two instances)
  check(ID3D11Device_CreateInputLayout(dev, elements, 5, vs_code, sizeof vs_code, &layout_two), "CreateInputLayout");
  elements[3].InstanceDataStepRate = elements[4].InstanceDataStepRate = 1;
  elements[4].Format = DXGI_FORMAT_R16G16_UINT; elements[4].AlignedByteOffset = 4;   // (for draws whose vertices WebGPU reads: it has a mark of two numbers)
  check(ID3D11Device_CreateInputLayout(dev, elements, 5, vs_code, sizeof vs_code, &layout_plain), "CreateInputLayout");
  elements[4].Format = DXGI_FORMAT_R16_UINT; elements[4].AlignedByteOffset = 6; elements[1].InputSlot = 2; elements[1].AlignedByteOffset = 0; elements[1].Format = DXGI_FORMAT_R8_UNORM;
  check(ID3D11Device_CreateInputLayout(dev, elements, 5, vs_code, sizeof vs_code, &layout_bytes), "CreateInputLayout");
  elements[1].AlignedByteOffset = 1; elements[1].Format = DXGI_FORMAT_B8G8R8A8_UNORM; elements[3].InputSlot = elements[4].InputSlot = 3; elements[4].AlignedByteOffset = 4;
  check(ID3D11Device_CreateInputLayout(dev, elements, 5, vs_code, sizeof vs_code, &layout_between), "CreateInputLayout");
  for (int k = 0; k < 9; k++) { memset(fives + 5 * k, 99, 5); bytes[k] = fives[5 * k + 3] = (unsigned char)(1 + k); }
  vb = buffer(D3D11_BIND_VERTEX_BUFFER, 0, 0, &vertices, sizeof vertices); vb_instances = buffer(D3D11_BIND_VERTEX_BUFFER, 0, 0, instances, sizeof instances);
  ib_shorts = buffer(D3D11_BIND_INDEX_BUFFER, 0, 0, shorts, sizeof shorts); ib_words = buffer(D3D11_BIND_INDEX_BUFFER, 0, 0, words, sizeof words); args = buffer(0, D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS, 0, arguments, sizeof arguments);
  static const float pixels[4] = {2.0f / W, -2.0f / H, 0, 0}; static const struct { int first, last; float x, y; } turns = {0, 3, 2.0f / W, -2.0f / H};
  static const struct { UINT on; float right, more; UINT none; } says[SLICES] = {{1, 0, 0, 0}, {0, 0, 0, 0}, {1, 4, 1, 0}, {1, 1, 2, 0}};   // (what SLICE does with each slice)
  cb_vs = buffer(D3D11_BIND_CONSTANT_BUFFER, 0, 0, pixels, sizeof pixels); cb_gs = buffer(D3D11_BIND_CONSTANT_BUFFER, 0, 0, &turns, sizeof turns); cb_ps = buffer(D3D11_BIND_CONSTANT_BUFFER, 0, 0, pixels, sizeof pixels);
  ID3D11Buffer *sb = buffer(D3D11_BIND_SHADER_RESOURCE, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 16, says, sizeof says); check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)sb, 0, &on), "CreateShaderResourceView");
  D3D11_TEXTURE2D_DESC td = {W, H, 1, SLICES, COLOUR, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0}; check(ID3D11Device_CreateTexture2D(dev, &td, 0, &target), "CreateTexture2D");
  td.ArraySize = 1; td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ; check(ID3D11Device_CreateTexture2D(dev, &td, 0, &back), "CreateTexture2D");
  check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)target, 0, &view), "CreateRenderTargetView");
  for (int k = 0; k < 2; k++) { D3D11_RASTERIZER_DESC rd = {D3D11_FILL_SOLID, k ? D3D11_CULL_FRONT : D3D11_CULL_BACK, FALSE, 0, 0, 0, TRUE, FALSE, FALSE, FALSE}; check(ID3D11Device_CreateRasterizerState(dev, &rd, &faces[k]), "CreateRasterizerState"); }
#define LISTS D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST
#define STRIPS D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP
#define SHORTS() ID3D11DeviceContext_IASetIndexBuffer(ctx, ib_shorts, DXGI_FORMAT_R16_UINT, 6)
#define WORDS() ID3D11DeviceContext_IASetIndexBuffer(ctx, ib_words, DXGI_FORMAT_R32_UINT, 0)

  // a strip for each slice, by literals
  begin(gs[COPIES], VALUE, LISTS); ID3D11DeviceContext_Draw(ctx, 9, LIST); show("three triangles, each into three slices");
  begin(gs[COPIES], NUMBER, LISTS); ID3D11DeviceContext_DrawInstanced(ctx, 6, 2, LIST + 3, 1); show("two of them, instances 1 and 2, the vertices' numbers");
  begin(gs[COPIES], INSTANCE, LISTS); ID3D11DeviceContext_DrawInstanced(ctx, 6, 2, LIST + 3, 1); show("the same, the instances' numbers and marks");
  begin(gs[COPIES], INSTANCE, LISTS); ID3D11DeviceContext_IASetInputLayout(ctx, layout_two); ID3D11DeviceContext_DrawInstanced(ctx, 3, 4, LIST, 0); show("four instances, an element for two");
  begin(gs[COPIES], NUMBER, LISTS); SHORTS(); ID3D11DeviceContext_DrawIndexed(ctx, 6, FROM_LIST, LIST); show("by 16-bit indices, the vertices' numbers");
  begin(gs[COPIES], VALUE, LISTS); WORDS(); ID3D11DeviceContext_DrawIndexedInstanced(ctx, 3, 2, OF_TRIANGLE, -3, 1); show("by 32-bit indices, base vertex -3, instances 1 and 2");
  begin(gs[COPIES], VALUE, STRIPS); ID3D11DeviceContext_Draw(ctx, 8, STRIP); show("a strip, back faces culled");
  begin(gs[COPIES], VALUE, LISTS); ID3D11DeviceContext_IASetVertexBuffers(ctx, 1, 1, &(ID3D11Buffer *){0}, &(UINT){0}, &(UINT){0}); ID3D11DeviceContext_Draw(ctx, 9, LIST); show("no buffer of instances: zeros");


  // elements of a byte, and ones that begin between two words
  ID3D11Buffer *const packed[3] = {buffer(D3D11_BIND_VERTEX_BUFFER, 0, 0, bytes, sizeof bytes), buffer(D3D11_BIND_VERTEX_BUFFER, 0, 0, fives, sizeof fives), buffer(D3D11_BIND_VERTEX_BUFFER, 0, 0, sixes, sizeof sixes)};
  begin(gs[COPIES], VALUE, LISTS); ID3D11DeviceContext_IASetInputLayout(ctx, layout_bytes); ID3D11DeviceContext_IASetVertexBuffers(ctx, 2, 1, &packed[0], &(UINT){1}, &(UINT){0}); ID3D11DeviceContext_Draw(ctx, 9, LIST); show("a byte a vertex");
  for (int shown = VALUE; shown <= INSTANCE; shown += INSTANCE - VALUE) {
    begin(gs[COPIES], shown, LISTS); ID3D11DeviceContext_IASetInputLayout(ctx, layout_between); ID3D11DeviceContext_IASetVertexBuffers(ctx, 2, 2, &packed[1], ((const UINT[]){5, 6}), ((const UINT[]){0, 0}));
    ID3D11DeviceContext_DrawInstanced(ctx, 6, 2, LIST + 3, 1); show(shown == VALUE ? "5 bytes a vertex, 6 an instance, instances 1 and 2" : "the same, the instances' numbers and marks");
  }

  // draws after one another with nothing changed but where a buffer begins
  const UINT stride = sizeof(Vertex), next = BEFORE + 3 * sizeof(Vertex);
  begin(gs[COPIES], VALUE, LISTS); ID3D11DeviceContext_Draw(ctx, 3, LIST); ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &next); ID3D11DeviceContext_Draw(ctx, 3, LIST + 3); show("the vertex buffer moved between two draws");
  begin(gs[COPIES], VALUE, LISTS); SHORTS(); ID3D11DeviceContext_DrawIndexed(ctx, 3, FROM_LIST, LIST); ID3D11DeviceContext_IASetIndexBuffer(ctx, ib_shorts, DXGI_FORMAT_R16_UINT, 12); ID3D11DeviceContext_DrawIndexed(ctx, 3, FROM_LIST, LIST); show("the index buffer moved between two draws");

  // a loop, a condition, sums, a buffer, the primitive's number
  begin(gs[SLICE], VALUE, LISTS); ID3D11DeviceContext_Draw(ctx, 6, LIST); show("a loop over the slices a buffer names, moved");
  begin(gs[SLICE], PRIMITIVE, LISTS); ID3D11DeviceContext_DrawInstanced(ctx, 6, 2, LIST, 0); show("the same, the primitives' numbers");
  begin(gs[SLICE], PRIMITIVE, STRIPS); SHORTS(); ID3D11DeviceContext_DrawIndexed(ctx, 11, FROM_STRIP, STRIP); show("an indexed strip cut twice, back faces culled, the primitives' numbers");
  begin(gs[SLICE], NUMBER, STRIPS); SHORTS(); ID3D11DeviceContext_DrawIndexed(ctx, 11, FROM_STRIP, STRIP); show("the same, the vertices' numbers");

  // strips of different lengths
  begin(gs[MIXED], VALUE, LISTS); ID3D11DeviceContext_Draw(ctx, 9, LIST); show("a strip of four, and one of three for odd values, back faces culled");
  begin(gs[MIXED], VALUE, LISTS); ID3D11DeviceContext_RSSetState(ctx, faces[1]); ID3D11DeviceContext_Draw(ctx, 9, LIST); show("the same, front faces culled");
  // lines
  begin(gs[LINES], VALUE, D3D11_PRIMITIVE_TOPOLOGY_LINELIST); ID3D11DeviceContext_Draw(ctx, 4, LINE); show("two lines");
  begin(gs[LINES], PRIMITIVE, D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP); ID3D11DeviceContext_Draw(ctx, 4, LINE); show("a strip of lines, their numbers");
  begin(gs[LINES], PRIMITIVE, D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP); WORDS(); ID3D11DeviceContext_DrawIndexed(ctx, 6, OF_LINES, 0); show("an indexed one, cut once, their numbers");
  // instances of the geometry shader
  begin(gs[TWICE], VALUE, LISTS); ID3D11DeviceContext_Draw(ctx, 9, LIST); show("two instances of the geometry shader");

  // the primitive's number as the geometry shader gives it to the pixel shader, with the value
  begin(gs[PASSED], VALUE, LISTS); ID3D11DeviceContext_IASetInputLayout(ctx, layout_plain); ID3D11DeviceContext_PSSetShader(ctx, ps_own, 0, 0); ID3D11DeviceContext_Draw(ctx, 9, LIST); show("a triangle passed on, 5 as its number, and the value");
  begin(gs[COUNTED], VALUE, LISTS); ID3D11DeviceContext_PSSetShader(ctx, ps_shared, 0, 0); ID3D11DeviceContext_Draw(ctx, 9, LIST); show("numbers worked out, 1, 3 and 5, and the value");
  begin(gs[COUNTED], VALUE, LISTS); ID3D11DeviceContext_Draw(ctx, 9, LIST); show("the same shader, its number not read");
  begin(0, VALUE, LISTS); ID3D11DeviceContext_IASetInputLayout(ctx, layout_plain); ID3D11DeviceContext_PSSetShader(ctx, ps_own, 0, 0); ID3D11DeviceContext_Draw(ctx, 9, LIST); show("no geometry shader, the value: the number is 0, where Direct3D counts");

  // the GPU's arguments, and a query over two draws
  begin(gs[COPIES], NUMBER, LISTS); ID3D11DeviceContext_DrawInstancedIndirect(ctx, args, 16); show("an indirect draw, the vertices' numbers");
  begin(gs[COPIES], VALUE, LISTS); SHORTS(); ID3D11DeviceContext_Draw(ctx, 9, LIST); ID3D11DeviceContext_DrawIndexedInstancedIndirect(ctx, args, 32); show("an indexed one, over another draw");
  ID3D11Query *q; const D3D11_QUERY_DESC qd = {D3D11_QUERY_OCCLUSION, 0}; UINT64 seen = 0; HRESULT hr; check(ID3D11Device_CreateQuery(dev, &qd, &q), "CreateQuery");
  begin(gs[COPIES], VALUE, LISTS); ID3D11DeviceContext_Begin(ctx, (ID3D11Asynchronous *)q); ID3D11DeviceContext_Draw(ctx, 9, LIST); ID3D11DeviceContext_GSSetShader(ctx, gs[SLICE], 0, 0); ID3D11DeviceContext_Draw(ctx, 3, LIST); ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)q);
  while ((hr = ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)q, &seen, sizeof seen, 0)) == S_FALSE) Sleep(1);
  check(hr, "GetData"); printf("geometry: gpu two draws' samples that passed: %llu\n", (unsigned long long)seen);

  // left out: a geometry shader that makes points, a strip too long to look for its cuts, an indirect draw of an indexed strip
  begin(gs[POINTS], VALUE, LISTS); ID3D11DeviceContext_Draw(ctx, 9, LIST);
  ID3D11DeviceContext_GSSetShader(ctx, gs[COPIES], 0, 0); ID3D11DeviceContext_IASetPrimitiveTopology(ctx, STRIPS); SHORTS(); ID3D11DeviceContext_DrawIndexed(ctx, 1025, FROM_STRIP, STRIP); ID3D11DeviceContext_DrawIndexedInstancedIndirect(ctx, args, 32);
  show("left out");

  printf("geometry: done\n"); fflush(stdout);
  return 0;
}
