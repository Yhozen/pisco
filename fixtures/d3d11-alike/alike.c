// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-alike/alike.c: a picture drawn where the depth is equal to that of another vertex shader
// (docs/spec/shaders.md, "The same position in two shaders"). A Windows program of our own; its shaders are alike.asm's
// (no shader compiler, no game file).
//
// A sheet of 24 x 24 squares covers the target; each corner is moved by two bones of eight, and seen by a camera. Three
// vertex shaders work the same position out in the same order and say it otherwise: with mad, or with mul and add. Each
// lays the depth down once, and each then draws white where the depth is equal. The program counts the white pixels:
// all of them, as on Direct3D (the lines with " gpu ": Node's null back end draws nothing).
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <stdio.h>
#include "alike.h"

static void check(HRESULT hr, const char *what) {
  if (FAILED(hr)) { printf("alike: %s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
}
static ID3D11Device *dev; static ID3D11DeviceContext *ctx;
enum { PIXELS = 256, SIDE = 24, VERTICES = SIDE * SIDE * 6, BONES = 8 };

typedef struct { float place[3]; unsigned char bone[4]; float weight[2]; } Vertex;
static unsigned seed = 12345;
static float some(float most) { seed = seed * 1103515245 + 12345; return most * ((float)((seed >> 8) & 0xffff) / 32768.0f - 1); }   // -most to most

static ID3D11Buffer *buffer(UINT bind, const void *data, UINT size) {
  D3D11_BUFFER_DESC d = {size, D3D11_USAGE_DEFAULT, bind, 0, 0, 0}; D3D11_SUBRESOURCE_DATA s = {data, 0, 0}; ID3D11Buffer *b;
  check(ID3D11Device_CreateBuffer(dev, &d, &s, &b), "CreateBuffer"); return b;
}
static ID3D11Texture2D *texture(DXGI_FORMAT format, D3D11_USAGE usage, UINT bind, UINT cpu) {
  D3D11_TEXTURE2D_DESC d = {PIXELS, PIXELS, 1, 1, format, {1, 0}, usage, bind, cpu, 0};
  ID3D11Texture2D *t; check(ID3D11Device_CreateTexture2D(dev, &d, 0, &t), "CreateTexture2D"); return t;
}

int main(void) {
  static const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0}; D3D_FEATURE_LEVEL level;
  static Vertex corners[SIDE + 1][SIDE + 1], sheet[VERTICES]; static float bones[BONES * 3][4];
  check(D3D11CreateDevice(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, levels, 1, D3D11_SDK_VERSION, &dev, &level, &ctx), "D3D11CreateDevice");
  for (int y = 0; y <= SIDE; y++) for (int x = 0; x <= SIDE; x++) {
    Vertex *v = &corners[y][x]; const float w = 0.5f + some(0.5f);
    v->place[0] = -1.5f + 3.0f * (float)x / SIDE; v->place[1] = -1.5f + 3.0f * (float)y / SIDE; v->place[2] = some(0.05f);
    v->bone[0] = (unsigned char)((x + y) % BONES); v->bone[1] = (unsigned char)((x * 3 + y * 5 + 1) % BONES); v->weight[0] = w; v->weight[1] = 1 - w;
  }
  int n = 0;
  for (int y = 0; y < SIDE; y++) for (int x = 0; x < SIDE; x++) {
    static const int corner[6][2] = {{0, 0}, {1, 0}, {0, 1}, {0, 1}, {1, 0}, {1, 1}};
    for (int k = 0; k < 6; k++) sheet[n++] = corners[y + corner[k][1]][x + corner[k][0]];
  }
  for (int b = 0; b < BONES * 3; b++) for (int c = 0; c < 4; c++) bones[b][c] = (b % 3 == c ? 1.0f : 0.0f) + some(0.01f);
  // (rows: x, y and z of the moved vertex, and what is added; a camera 2 away that sees 90 degrees, near 0.1, far 10)
  static const float camera[4][4] = {{1.7f, 0.013f, 0.0171f, 0.0169f}, {-0.011f, 1.7f, 0.0231f, 0.0229f}, {0.0137f, 0.0093f, 1.0101f, 1.0f}, {0.003f, -0.007f, 1.9192f, 2.0f}};

  static const D3D11_INPUT_ELEMENT_DESC elements[] = {
    {"PLACE", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0}, {"BONE", 0, DXGI_FORMAT_R8G8B8A8_UINT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
    {"WEIGHT", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0}};
  static const struct { const char *name; const unsigned char *code; SIZE_T size; } made[3] = {
    {"mad", mad_code, sizeof mad_code}, {"a column by mul and add", column_code, sizeof column_code}, {"the camera by mul and add", camera_code, sizeof camera_code}};
  ID3D11InputLayout *layout; ID3D11VertexShader *vs[3]; ID3D11PixelShader *ps;
  check(ID3D11Device_CreateInputLayout(dev, elements, 3, mad_code, sizeof mad_code, &layout), "CreateInputLayout");
  for (int k = 0; k < 3; k++) check(ID3D11Device_CreateVertexShader(dev, made[k].code, made[k].size, 0, &vs[k]), "CreateVertexShader");
  check(ID3D11Device_CreatePixelShader(dev, ps_code, sizeof ps_code, 0, &ps), "CreatePixelShader");
  ID3D11Buffer *vb = buffer(D3D11_BIND_VERTEX_BUFFER, sheet, sizeof sheet), *cb[2] = {buffer(D3D11_BIND_CONSTANT_BUFFER, camera, sizeof camera), buffer(D3D11_BIND_CONSTANT_BUFFER, bones, sizeof bones)};
  ID3D11Texture2D *colour = texture(DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0), *back = texture(DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ);
  ID3D11Texture2D *depth = texture(DXGI_FORMAT_D32_FLOAT, D3D11_USAGE_DEFAULT, D3D11_BIND_DEPTH_STENCIL, 0); ID3D11RenderTargetView *rtv; ID3D11DepthStencilView *dsv;
  check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)colour, 0, &rtv), "CreateRenderTargetView");
  check(ID3D11Device_CreateDepthStencilView(dev, (ID3D11Resource *)depth, 0, &dsv), "CreateDepthStencilView");
  ID3D11DepthStencilState *lay, *equal; ID3D11RasterizerState *both;
  D3D11_DEPTH_STENCIL_DESC sd = {TRUE, D3D11_DEPTH_WRITE_MASK_ALL, D3D11_COMPARISON_LESS, FALSE, 0, 0, {0}, {0}};
  check(ID3D11Device_CreateDepthStencilState(dev, &sd, &lay), "CreateDepthStencilState");
  sd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO; sd.DepthFunc = D3D11_COMPARISON_EQUAL;
  check(ID3D11Device_CreateDepthStencilState(dev, &sd, &equal), "CreateDepthStencilState");
  D3D11_RASTERIZER_DESC rd = {D3D11_FILL_SOLID, D3D11_CULL_NONE, FALSE, 0, 0, 0, TRUE, FALSE, FALSE, FALSE};
  check(ID3D11Device_CreateRasterizerState(dev, &rd, &both), "CreateRasterizerState");

  const D3D11_VIEWPORT vp = {0, 0, PIXELS, PIXELS, 0, 1}; const float black[4] = {0, 0, 0, 0}; const UINT stride = sizeof(Vertex), offset = 0;
  ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp); ID3D11DeviceContext_RSSetState(ctx, both);
  ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST); ID3D11DeviceContext_IASetInputLayout(ctx, layout);
  ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &offset); ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 2, cb);
  printf("alike: 3 vertex shaders, 9 pairs\n");
  for (int a = 0; a < 3; a++) for (int b = 0; b < 3; b++) {
    ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, black); ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv, D3D11_CLEAR_DEPTH, 1, 0);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 0, 0, dsv); ID3D11DeviceContext_OMSetDepthStencilState(ctx, lay, 0);
    ID3D11DeviceContext_VSSetShader(ctx, vs[a], 0, 0); ID3D11DeviceContext_PSSetShader(ctx, 0, 0, 0); ID3D11DeviceContext_Draw(ctx, VERTICES, 0);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, dsv); ID3D11DeviceContext_OMSetDepthStencilState(ctx, equal, 0);
    ID3D11DeviceContext_VSSetShader(ctx, vs[b], 0, 0); ID3D11DeviceContext_PSSetShader(ctx, ps, 0, 0); ID3D11DeviceContext_Draw(ctx, VERTICES, 0);
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)back, (ID3D11Resource *)colour);
    D3D11_MAPPED_SUBRESOURCE m; int white = 0;
    check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)back, 0, D3D11_MAP_READ, 0, &m), "Map");
    for (int y = 0; y < PIXELS; y++) for (int x = 0; x < PIXELS; x++) white += ((const unsigned char *)m.pData)[(size_t)y * m.RowPitch + 4 * (size_t)x] == 255;
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)back, 0);
    printf("alike: gpu depth of %s, drawn with %s: %d of %d pixels\n", made[a].name, made[b].name, white, PIXELS * PIXELS);
  }
  printf("alike: done\n"); fflush(stdout);
  return 0;
}
