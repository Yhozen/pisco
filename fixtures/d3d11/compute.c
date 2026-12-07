// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11/compute: a compute shader (16 threads a group, 4 groups) reads a structured buffer of 64 numbers
// (a shader resource view) and a constant buffer, and writes 64 items into another (an unordered access view);
// the items are copied into a staging buffer, mapped and printed. Then a few frames are presented, the back buffer
// cleared to a colour the items give.
#include "common.h"

typedef struct { unsigned index, value; float half; int sign; } Item;

int main(int argc, char **argv) {
  int frames = frames_arg(argc, argv, 10), save = save_arg(argc, argv);
  HWND hwnd = make_window("compute");
  DXGI_SWAP_CHAIN_DESC sd = swap_desc(hwnd);
  ID3D11Device *dev; ID3D11DeviceContext *ctx; IDXGISwapChain *sc; D3D_FEATURE_LEVEL got;
  check(D3D11CreateDeviceAndSwapChain(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, 0, 0, D3D11_SDK_VERSION, &sd, &sc, &dev, &got, &ctx), "D3D11CreateDeviceAndSwapChain");
  printf("compute: feature level %x\n", (unsigned)got);

  unsigned input[64]; for (unsigned i = 0; i < 64; i++) input[i] = 3 * i + 1;
  D3D11_BUFFER_DESC bd = {sizeof input, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4};
  D3D11_SUBRESOURCE_DATA init = {input, 0, 0};
  ID3D11Buffer *in, *out, *staging, *params;
  check(ID3D11Device_CreateBuffer(dev, &bd, &init, &in), "CreateBuffer (input)");
  bd = (D3D11_BUFFER_DESC){64 * sizeof(Item), D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, sizeof(Item)};
  check(ID3D11Device_CreateBuffer(dev, &bd, 0, &out), "CreateBuffer (items)");
  bd = (D3D11_BUFFER_DESC){64 * sizeof(Item), D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0, 0};
  check(ID3D11Device_CreateBuffer(dev, &bd, 0, &staging), "CreateBuffer (staging)");
  const unsigned p[4] = {7, 100, 0, 0};
  bd = (D3D11_BUFFER_DESC){16, D3D11_USAGE_IMMUTABLE, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0}; init.pSysMem = p;
  check(ID3D11Device_CreateBuffer(dev, &bd, &init, &params), "CreateBuffer (constants)");
  D3D11_SHADER_RESOURCE_VIEW_DESC svd = {DXGI_FORMAT_UNKNOWN, D3D11_SRV_DIMENSION_BUFFER}; svd.Buffer.FirstElement = 0; svd.Buffer.NumElements = 64;
  ID3D11ShaderResourceView *srv; check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)in, &svd, &srv), "CreateShaderResourceView");
  D3D11_UNORDERED_ACCESS_VIEW_DESC uvd = {DXGI_FORMAT_UNKNOWN, D3D11_UAV_DIMENSION_BUFFER}; uvd.Buffer.FirstElement = 0; uvd.Buffer.NumElements = 64;
  ID3D11UnorderedAccessView *uav; check(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)out, &uvd, &uav), "CreateUnorderedAccessView");
  ID3D11ComputeShader *cs; check(ID3D11Device_CreateComputeShader(dev, compute_cs, sizeof compute_cs, 0, &cs), "CreateComputeShader");

  ID3D11DeviceContext_CSSetShader(ctx, cs, 0, 0);
  ID3D11DeviceContext_CSSetShaderResources(ctx, 0, 1, &srv);
  ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 1, &uav, 0);
  ID3D11DeviceContext_CSSetConstantBuffers(ctx, 0, 1, &params);
  ID3D11DeviceContext_Dispatch(ctx, 4, 1, 1);
  ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)staging, (ID3D11Resource *)out);
  D3D11_MAPPED_SUBRESOURCE m; check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, 0, &m), "Map (staging)");
  const Item *it = m.pData; unsigned sum = 0;
  for (int i = 0; i < 64; i++) {
    printf("%s%u:%u/%g/%d", i % 8 ? " " : "compute: ", it[i].index, it[i].value, it[i].half, it[i].sign);
    if (i % 8 == 7) printf("\n");
    sum += it[i].value;
  }
  ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)staging, 0);
  printf("compute: sum %u\n", sum);

  ID3D11Texture2D *back; check(IDXGISwapChain_GetBuffer(sc, 0, &IID_ID3D11Texture2D, (void **)&back), "GetBuffer");
  ID3D11RenderTargetView *rtv; check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)back, 0, &rtv), "CreateRenderTargetView");
  for (int f = 0; f < frames; f++) {
    pump();
    const float clear[4] = {(sum % 256) / 255.0f, 0.5f, 0.25f, 1};
    ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, clear);
    if (save && f == frames - 1) read_back(dev, ctx, back, "compute", 1);
    check(IDXGISwapChain_Present(sc, 1, 0), "Present");
  }
  printf("compute: %d frames\n", frames);
  fflush(stdout);
  ExitProcess(0);
}
