// SPDX-License-Identifier: GPL-2.0-or-later
// csrun <cs_ops.dxbc>: runs fixtures/dxbc/cs_ops.hlsl's compute shader on Direct3D 11 (under Wine: wined3d on the
// machine's OpenGL) with the inputs its header names, and prints its Out buffer, one word a line in hex. The
// oracle of tests/dxbc.sh (tools/dxbc-wgsl/record.sh). Built with llvm-mingw.
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <d3d11.h>
#include <stdio.h>
#include <stdlib.h>

#define OUT_WORDS 256
static float fl(unsigned u) { float f; memcpy(&f, &u, 4); return f; }
static unsigned un(float f) { unsigned u; memcpy(&u, &f, 4); return u; }

int main(int argc, char **argv) {
  if (argc != 2) { fprintf(stderr, "usage: csrun <cs.dxbc>\n"); return 2; }
  FILE *f = fopen(argv[1], "rb"); if (!f) { perror(argv[1]); return 1; }
  static char code[1 << 16]; size_t n = fread(code, 1, sizeof code, f); fclose(f);
  ID3D11Device *dev; ID3D11DeviceContext *ctx; D3D_FEATURE_LEVEL fl11 = D3D_FEATURE_LEVEL_11_0;
  HRESULT hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &fl11, 1, D3D11_SDK_VERSION, &dev, NULL, &ctx);
  if (FAILED(hr)) { fprintf(stderr, "csrun: D3D11CreateDevice 0x%08lx\n", (unsigned long)hr); return 1; }
  ID3D11ComputeShader *cs;
  if (FAILED(hr = ID3D11Device_CreateComputeShader(dev, code, n, NULL, &cs))) { fprintf(stderr, "csrun: CreateComputeShader 0x%08lx\n", (unsigned long)hr); return 1; }
  // In (t0): the header's 16 words
  unsigned in[16] = { un(1.5f), 7, un(-7.0f), 0x80000000u, 0x12345678u, 3, un(3.14159265f), 0x7f800000u,
                      un(-2.5f), 0xffffffffu, 33, 0x00f0, un(0.3f), 0x3c00, un(2.0f), 0x7fc00000u };
  D3D11_BUFFER_DESC bd = { sizeof in, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 16 };
  D3D11_SUBRESOURCE_DATA sd = { in, 0, 0 };
  ID3D11Buffer *inBuf; ID3D11Device_CreateBuffer(dev, &bd, &sd, &inBuf);
  ID3D11ShaderResourceView *inView; ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)inBuf, NULL, &inView);
  // T (t1): 4x4, 2 layers, texel (x, y, layer, 1)
  static float texels[2][4][4][4];
  for (int l = 0; l < 2; l++) for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) { float *t = texels[l][y][x]; t[0] = x; t[1] = y; t[2] = l; t[3] = 1; }
  D3D11_TEXTURE2D_DESC td = { 4, 4, 1, 2, DXGI_FORMAT_R32G32B32A32_FLOAT, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, 0 };
  D3D11_SUBRESOURCE_DATA ts[2] = { { texels[0], 64, 0 }, { texels[1], 64, 0 } };
  ID3D11Texture2D *tex; if (FAILED(hr = ID3D11Device_CreateTexture2D(dev, &td, ts, &tex))) { fprintf(stderr, "csrun: CreateTexture2D 0x%08lx\n", (unsigned long)hr); return 1; }
  ID3D11ShaderResourceView *texView; ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)tex, NULL, &texView);
  D3D11_SAMPLER_DESC smp = { D3D11_FILTER_MIN_MAG_MIP_POINT, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP, 0, 1, D3D11_COMPARISON_NEVER, { 0, 0, 0, 0 }, 0, 1000 };
  ID3D11SamplerState *sampler; ID3D11Device_CreateSamplerState(dev, &smp, &sampler);
  // K (b0)
  unsigned k[8] = { 0, 1, 2, 3, un(0.25f), un(0.5f), un(0.75f), un(1.0f) };
  D3D11_BUFFER_DESC cbd = { sizeof k, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
  D3D11_SUBRESOURCE_DATA cs_ = { k, 0, 0 };
  ID3D11Buffer *cb; ID3D11Device_CreateBuffer(dev, &cbd, &cs_, &cb);
  // Out (u0, structured) and Raw (u1, raw), zeroed
  static unsigned zero[OUT_WORDS];
  D3D11_BUFFER_DESC od = { sizeof zero, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4 };
  D3D11_SUBRESOURCE_DATA zd = { zero, 0, 0 };
  ID3D11Buffer *outBuf; ID3D11Device_CreateBuffer(dev, &od, &zd, &outBuf);
  ID3D11UnorderedAccessView *uav[2]; ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)outBuf, NULL, &uav[0]);
  D3D11_BUFFER_DESC rd = { 256, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS, 0 };
  ID3D11Buffer *rawBuf; ID3D11Device_CreateBuffer(dev, &rd, &zd, &rawBuf);
  D3D11_UNORDERED_ACCESS_VIEW_DESC rv = { DXGI_FORMAT_R32_TYPELESS, D3D11_UAV_DIMENSION_BUFFER };
  rv.Buffer.FirstElement = 0; rv.Buffer.NumElements = 64; rv.Buffer.Flags = D3D11_BUFFER_UAV_FLAG_RAW;
  ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)rawBuf, &rv, &uav[1]);
  ID3D11ShaderResourceView *srvs[2] = { inView, texView };
  ID3D11DeviceContext_CSSetShader(ctx, cs, NULL, 0);
  ID3D11DeviceContext_CSSetShaderResources(ctx, 0, 2, srvs);
  ID3D11DeviceContext_CSSetSamplers(ctx, 0, 1, &sampler);
  ID3D11DeviceContext_CSSetConstantBuffers(ctx, 0, 1, &cb);
  ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 2, uav, NULL);
  ID3D11DeviceContext_Dispatch(ctx, 1, 1, 1);
  D3D11_BUFFER_DESC stg = { sizeof zero, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0, 0 };
  ID3D11Buffer *staging; ID3D11Device_CreateBuffer(dev, &stg, NULL, &staging);
  ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)staging, (ID3D11Resource *)outBuf);
  D3D11_MAPPED_SUBRESOURCE m;
  if (FAILED(hr = ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, 0, &m))) { fprintf(stderr, "csrun: Map 0x%08lx\n", (unsigned long)hr); return 1; }
  const unsigned *w = m.pData;
  for (int i = 0; i < OUT_WORDS; i++) printf("%08x\n", w[i]);
  (void)fl;
  return 0;
}
