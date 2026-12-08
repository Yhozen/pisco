// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11/triangle: D3D11CreateDeviceAndSwapChain, one immutable vertex buffer of three vertices (a position
// and a colour each), an input layout, a vertex and a pixel shader, a viewport; the back buffer cleared and the
// triangle drawn every frame.
#include "common.h"

int main(int argc, char **argv) {
  int frames = frames_arg(argc, argv, 10), save = save_arg(argc, argv);
  HWND hwnd = make_window("triangle");
  DXGI_SWAP_CHAIN_DESC sd = swap_desc(hwnd);
  ID3D11Device *dev; ID3D11DeviceContext *ctx; IDXGISwapChain *sc; D3D_FEATURE_LEVEL got;
  const D3D_FEATURE_LEVEL want = D3D_FEATURE_LEVEL_11_0;
  check(D3D11CreateDeviceAndSwapChain(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, &want, 1, D3D11_SDK_VERSION, &sd, &sc, &dev, &got, &ctx), "D3D11CreateDeviceAndSwapChain");
  printf("triangle: feature level %x\n", (unsigned)got);
  ID3D11Texture2D *back; check(IDXGISwapChain_GetBuffer(sc, 0, &IID_ID3D11Texture2D, (void **)&back), "GetBuffer");
  ID3D11RenderTargetView *rtv; check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)back, 0, &rtv), "CreateRenderTargetView");

  ID3D11VertexShader *vs; ID3D11PixelShader *ps; ID3D11InputLayout *il;
  check(ID3D11Device_CreateVertexShader(dev, triangle_vs, sizeof triangle_vs, 0, &vs), "CreateVertexShader");
  check(ID3D11Device_CreatePixelShader(dev, triangle_ps, sizeof triangle_ps, 0, &ps), "CreatePixelShader");
  // a geometry shader is made, bound, read back and taken off again (an engine makes them with its other shaders
  // even when no draw of the frame uses one)
  ID3D11GeometryShader *gs = 0, *bound = 0;
  check(ID3D11Device_CreateGeometryShader(dev, triangle_gs, sizeof triangle_gs, 0, &gs), "CreateGeometryShader");
  ID3D11DeviceContext_GSSetShader(ctx, gs, 0, 0); ID3D11DeviceContext_GSGetShader(ctx, &bound, 0, 0);
  printf("triangle: geometry shader made, bound and read back: %s\n", gs && bound == gs ? "yes" : "no");
  if (bound) ID3D11GeometryShader_Release(bound);
  ID3D11DeviceContext_GSSetShader(ctx, 0, 0, 0); ID3D11DeviceContext_GSGetShader(ctx, &bound, 0, 0);
  printf("triangle: geometry shader taken off: %s\n", bound ? "no" : "yes");
  ID3D11GeometryShader_Release(gs);
  const D3D11_INPUT_ELEMENT_DESC el[] = {{"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
    {"COLOR", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0}};
  check(ID3D11Device_CreateInputLayout(dev, el, 2, triangle_vs, sizeof triangle_vs, &il), "CreateInputLayout");
  const float verts[] = {0.0f, 0.75f, 1, 0, 0,   0.7f, -0.6f, 0, 1, 0,   -0.7f, -0.6f, 0, 0, 1};
  D3D11_BUFFER_DESC bd = {sizeof verts, D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0};
  D3D11_SUBRESOURCE_DATA init = {verts, 0, 0};
  ID3D11Buffer *vb; check(ID3D11Device_CreateBuffer(dev, &bd, &init, &vb), "CreateBuffer");

  for (int f = 0; f < frames; f++) {
    pump();
    const float clear[4] = {0.1f, 0.2f, 0.3f, 1};
    ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, clear);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, 0);
    D3D11_VIEWPORT vp = {0, 0, W, H, 0, 1}; ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
    UINT stride = 20, offset = 0;
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &offset);
    ID3D11DeviceContext_IASetInputLayout(ctx, il);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, vs, 0, 0);
    ID3D11DeviceContext_PSSetShader(ctx, ps, 0, 0);
    ID3D11DeviceContext_Draw(ctx, 3, 0);
    if (save && f == frames - 1) read_back(dev, ctx, back, "triangle", 1);
    check(IDXGISwapChain_Present(sc, 1, 0), "Present");
  }
  printf("triangle: %d frames\n", frames);
  fflush(stdout);
  ExitProcess(0);
}
