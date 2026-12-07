// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11/cube: D3D11CreateDevice, then CreateDXGIFactory1's CreateSwapChain (as ezEngine does). A textured
// cube with a depth buffer: 24 vertices, 36 16-bit indices, a 64 x 64 texture written by UpdateSubresource, a linear
// sampler; the vertex shader's constant buffer (the matrix) is dynamic and mapped with DISCARD every frame, the pixel
// shader's (a tint) is a default one written once. The depth-stencil and rasterizer states are the defaults
// (nothing set): depth on, less, written; back faces culled, clockwise in front.
#include <math.h>
#include "common.h"

typedef struct { float m[4][4]; } Mat; // rows
static Mat mul(Mat a, Mat b) { Mat r = {0}; for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) for (int k = 0; k < 4; k++) r.m[i][j] += a.m[i][k] * b.m[k][j]; return r; }
static Mat ident(void) { Mat r = {0}; for (int i = 0; i < 4; i++) r.m[i][i] = 1; return r; }

int main(int argc, char **argv) {
  int frames = frames_arg(argc, argv, 10), save = save_arg(argc, argv);
  HWND hwnd = make_window("cube");
  ID3D11Device *dev; ID3D11DeviceContext *ctx; D3D_FEATURE_LEVEL got;
  check(D3D11CreateDevice(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, 0, 0, D3D11_SDK_VERSION, &dev, &got, &ctx), "D3D11CreateDevice");
  printf("cube: feature level %x\n", (unsigned)got);
  IDXGIFactory1 *factory; check(CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&factory), "CreateDXGIFactory1");
  DXGI_SWAP_CHAIN_DESC sd = swap_desc(hwnd);
  IDXGISwapChain *sc; check(IDXGIFactory1_CreateSwapChain(factory, (IUnknown *)dev, &sd, &sc), "CreateSwapChain");
  ID3D11Texture2D *back; check(IDXGISwapChain_GetBuffer(sc, 0, &IID_ID3D11Texture2D, (void **)&back), "GetBuffer");
  ID3D11RenderTargetView *rtv; check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)back, 0, &rtv), "CreateRenderTargetView");
  D3D11_TEXTURE2D_DESC dd = {W, H, 1, 1, DXGI_FORMAT_D24_UNORM_S8_UINT, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_DEPTH_STENCIL, 0, 0};
  ID3D11Texture2D *depth; check(ID3D11Device_CreateTexture2D(dev, &dd, 0, &depth), "CreateTexture2D (depth)");
  ID3D11DepthStencilView *dsv; check(ID3D11Device_CreateDepthStencilView(dev, (ID3D11Resource *)depth, 0, &dsv), "CreateDepthStencilView");

  ID3D11VertexShader *vs; ID3D11PixelShader *ps; ID3D11InputLayout *il;
  check(ID3D11Device_CreateVertexShader(dev, cube_vs, sizeof cube_vs, 0, &vs), "CreateVertexShader");
  check(ID3D11Device_CreatePixelShader(dev, cube_ps, sizeof cube_ps, 0, &ps), "CreatePixelShader");
  const D3D11_INPUT_ELEMENT_DESC el[] = {{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
    {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
    {"TEXCOORD", 1, DXGI_FORMAT_R32_FLOAT, 0, 20, D3D11_INPUT_PER_VERTEX_DATA, 0}};
  check(ID3D11Device_CreateInputLayout(dev, el, 3, cube_vs, sizeof cube_vs, &il), "CreateInputLayout");

  // the faces: normal n, right u and up v as seen from outside (u x v = -n), corners clockwise on the screen
  static const float face[6][3][3] = {{{0, 0, -1}, {1, 0, 0}, {0, 1, 0}}, {{0, 0, 1}, {-1, 0, 0}, {0, 1, 0}}, {{1, 0, 0}, {0, 0, 1}, {0, 1, 0}},
    {{-1, 0, 0}, {0, 0, -1}, {0, 1, 0}}, {{0, 1, 0}, {1, 0, 0}, {0, 0, 1}}, {{0, -1, 0}, {1, 0, 0}, {0, 0, -1}}};
  static const float corner[4][2] = {{-1, -1}, {-1, 1}, {1, 1}, {1, -1}}, uv[4][2] = {{0, 1}, {0, 0}, {1, 0}, {1, 1}};
  float verts[24 * 6]; unsigned short idx[36];
  for (int f = 0; f < 6; f++) {
    for (int k = 0; k < 4; k++) {
      float *v = verts + 6 * (4 * f + k);
      for (int a = 0; a < 3; a++) v[a] = face[f][0][a] + corner[k][0] * face[f][1][a] + corner[k][1] * face[f][2][a];
      v[3] = uv[k][0]; v[4] = uv[k][1]; v[5] = 0.5f + 0.1f * f;
    }
    const unsigned short t[6] = {0, 1, 2, 0, 2, 3};
    for (int k = 0; k < 6; k++) idx[6 * f + k] = (unsigned short)(4 * f + t[k]);
  }
  D3D11_BUFFER_DESC bd = {sizeof verts, D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0};
  D3D11_SUBRESOURCE_DATA init = {verts, 0, 0};
  ID3D11Buffer *vb, *ib, *cb_vs, *cb_ps;
  check(ID3D11Device_CreateBuffer(dev, &bd, &init, &vb), "CreateBuffer (vertices)");
  bd.ByteWidth = sizeof idx; bd.BindFlags = D3D11_BIND_INDEX_BUFFER; init.pSysMem = idx;
  check(ID3D11Device_CreateBuffer(dev, &bd, &init, &ib), "CreateBuffer (indices)");
  D3D11_BUFFER_DESC cbd = {64, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
  check(ID3D11Device_CreateBuffer(dev, &cbd, 0, &cb_vs), "CreateBuffer (vertex constants)");
  D3D11_BUFFER_DESC pbd = {32, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0};
  check(ID3D11Device_CreateBuffer(dev, &pbd, 0, &cb_ps), "CreateBuffer (pixel constants)");
  const float tint[8] = {1, 0.9f, 0.8f, 1, 0.02f, 0.02f, 0.02f, 0};
  ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)cb_ps, 0, 0, tint, 0, 0);

  // the texture: 8 x 8 cells of two colours, its rows 256 bytes apart
  D3D11_TEXTURE2D_DESC td = {64, 64, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, 0};
  ID3D11Texture2D *tex; check(ID3D11Device_CreateTexture2D(dev, &td, 0, &tex), "CreateTexture2D");
  static unsigned char texels[64 * 256];
  for (int y = 0; y < 64; y++) for (int x = 0; x < 64; x++) {
    unsigned char *p = texels + y * 256 + 4 * x; int on = ((x >> 3) ^ (y >> 3)) & 1;
    p[0] = on ? 230 : 40; p[1] = on ? 180 : 90; p[2] = on ? 60 : 200; p[3] = 255;
  }
  ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)tex, 0, 0, texels, 256, 0);
  ID3D11ShaderResourceView *srv; check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)tex, 0, &srv), "CreateShaderResourceView");
  D3D11_SAMPLER_DESC smd = {D3D11_FILTER_MIN_MAG_MIP_LINEAR, D3D11_TEXTURE_ADDRESS_WRAP, D3D11_TEXTURE_ADDRESS_WRAP, D3D11_TEXTURE_ADDRESS_WRAP, 0, 1, D3D11_COMPARISON_NEVER, {0, 0, 0, 0}, 0, D3D11_FLOAT32_MAX};
  ID3D11SamplerState *smp; check(ID3D11Device_CreateSamplerState(dev, &smd, &smp), "CreateSamplerState");

  // the matrix: projection (left-handed, 60 degrees) x translation x rotations; columns into the buffer (HLSL's packing)
  const float fov = 1.0471976f, zn = 0.5f, zf = 20, fy = 1 / tanf(fov / 2), aspect = (float)W / H;
  Mat p = {{{fy / aspect, 0, 0, 0}, {0, fy, 0, 0}, {0, 0, zf / (zf - zn), -zn * zf / (zf - zn)}, {0, 0, 1, 0}}};
  Mat t = ident(); t.m[2][3] = 4.5f;
  const float a = 0.6f, b = 0.45f;
  Mat ry = ident(); ry.m[0][0] = cosf(a); ry.m[0][2] = sinf(a); ry.m[2][0] = -sinf(a); ry.m[2][2] = cosf(a);
  Mat rx = ident(); rx.m[1][1] = cosf(b); rx.m[1][2] = -sinf(b); rx.m[2][1] = sinf(b); rx.m[2][2] = cosf(b);
  Mat mvp = mul(p, mul(t, mul(rx, ry)));
  float cols[16]; for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) cols[4 * c + r] = mvp.m[r][c];

  for (int f = 0; f < frames; f++) {
    pump();
    D3D11_MAPPED_SUBRESOURCE m; check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)cb_vs, 0, D3D11_MAP_WRITE_DISCARD, 0, &m), "Map");
    memcpy(m.pData, cols, sizeof cols); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)cb_vs, 0);
    const float clear[4] = {0.25f, 0.25f, 0.28f, 1};
    ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, clear);
    ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, dsv);
    D3D11_VIEWPORT vp = {0, 0, W, H, 0, 1}; ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
    UINT stride = 24, offset = 0;
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &offset);
    ID3D11DeviceContext_IASetIndexBuffer(ctx, ib, DXGI_FORMAT_R16_UINT, 0);
    ID3D11DeviceContext_IASetInputLayout(ctx, il);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, vs, 0, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &cb_vs);
    ID3D11DeviceContext_PSSetShader(ctx, ps, 0, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &cb_ps);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &srv);
    ID3D11DeviceContext_PSSetSamplers(ctx, 0, 1, &smp);
    ID3D11DeviceContext_DrawIndexed(ctx, 36, 0, 0);
    if (save && f == frames - 1) read_back(dev, ctx, back, "cube", 1);
    check(IDXGISwapChain_Present(sc, 1, 0), "Present");
  }
  printf("cube: %d frames\n", frames);
  fflush(stdout);
  ExitProcess(0);
}
