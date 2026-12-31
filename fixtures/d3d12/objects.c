// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d12/objects: what Direct3D 12's objects say, without a list or a draw: where a texture's parts lie in a buffer
// (GetCopyableFootprints), the room a resource takes, data an app keeps with an object under a GUID (SetPrivateData and
// SetPrivateDataInterface: an interface kept so has a reference), root signatures of version 1.0 and 1.1, and an adapter
// that says who it is. expected-objects.txt is what it prints on Windows 11 (build 26200, an NVIDIA card).
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#define WIDL_EXPLICIT_AGGREGATE_RETURNS   // (GetDesc gives its structure through a pointer, as Windows has it)
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <stdio.h>
#include <string.h>

static void check(HRESULT hr, const char *what) {
  if (FAILED(hr)) { printf("objects: %s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
}
static void parts(ID3D12Device *dev, const char *name, DXGI_FORMAT f, int dim, unsigned w, unsigned h, unsigned d, unsigned mips, unsigned first, unsigned n, UINT64 base) {
  D3D12_RESOURCE_DESC r = {dim, 0, w, h, (UINT16)d, (UINT16)mips, f, {1, 0}, dim == D3D12_RESOURCE_DIMENSION_BUFFER ? D3D12_TEXTURE_LAYOUT_ROW_MAJOR : D3D12_TEXTURE_LAYOUT_UNKNOWN, D3D12_RESOURCE_FLAG_NONE};
  D3D12_PLACED_SUBRESOURCE_FOOTPRINT l[32]; UINT rows[32]; UINT64 row[32], total = 0;
  ID3D12Device_GetCopyableFootprints(dev, &r, first, n, base, l, rows, row, &total);
  printf("objects: %s %ux%ux%u, %u mips, from %u, base %u: %u bytes\n", name, w, h, d, mips, first, (unsigned)base, (unsigned)total);
  for (unsigned i = 0; i < n; i++)
    printf("objects:   %u: at %u, format %u, %ux%ux%u, pitch %u, %u rows of %u\n", first + i, (unsigned)l[i].Offset, l[i].Footprint.Format, l[i].Footprint.Width, l[i].Footprint.Height, l[i].Footprint.Depth, l[i].Footprint.RowPitch, rows[i], (unsigned)row[i]);
}
// what a texture says it is: asked for with 0 levels it has them all, and with alignment 0 it says which it got
static void made(ID3D12Device *dev, const char *name, int dim, unsigned w, unsigned h, unsigned d, unsigned mips, unsigned samples, DXGI_FORMAT f, D3D12_RESOURCE_FLAGS flags) {
  D3D12_HEAP_PROPERTIES hp = {D3D12_HEAP_TYPE_DEFAULT, D3D12_CPU_PAGE_PROPERTY_UNKNOWN, D3D12_MEMORY_POOL_UNKNOWN, 1, 1};
  D3D12_RESOURCE_DESC r = {dim, 0, w, h, (UINT16)d, (UINT16)mips, f, {samples, 0}, dim == D3D12_RESOURCE_DIMENSION_BUFFER ? D3D12_TEXTURE_LAYOUT_ROW_MAJOR : D3D12_TEXTURE_LAYOUT_UNKNOWN, flags}, g;
  ID3D12Resource *t; HRESULT hr = ID3D12Device_CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, &r, D3D12_RESOURCE_STATE_COMMON, 0, &IID_ID3D12Resource, (void **)&t);
  printf("objects: %s %ux%ux%u, %u levels asked: 0x%08lx", name, w, h, d, mips, (unsigned long)hr); if (FAILED(hr)) { printf("\n"); return; }
  t->lpVtbl->GetDesc(t, &g);
  printf(", it has %u, %ux%ux%u, format %u, %u samples, alignment %u, layout %u, flags %u\n", g.MipLevels, (unsigned)g.Width, g.Height, g.DepthOrArraySize, g.Format, g.SampleDesc.Count, (unsigned)g.Alignment, g.Layout, g.Flags); ID3D12Resource_Release(t);
}
// an object of the program's own, counted
typedef struct { const IUnknownVtbl *lpVtbl; LONG refs; } Own;
static HRESULT STDMETHODCALLTYPE own_qi(IUnknown *t, REFIID i, void **o) { (void)i; ((Own *)t)->refs++; *o = t; return S_OK; }
static ULONG STDMETHODCALLTYPE own_add(IUnknown *t) { return (ULONG)++((Own *)t)->refs; }
static ULONG STDMETHODCALLTYPE own_release(IUnknown *t) { return (ULONG)--((Own *)t)->refs; }
static const IUnknownVtbl own_vtbl = {own_qi, own_add, own_release};
static const GUID A = {0x11111111, 1, 2, {1, 2, 3, 4, 5, 6, 7, 8}}, B = {0x22222222, 1, 2, {1, 2, 3, 4, 5, 6, 7, 8}};
static ID3D12Resource *buffer(ID3D12Device *dev, UINT64 bytes) {
  D3D12_HEAP_PROPERTIES hp = {D3D12_HEAP_TYPE_UPLOAD, D3D12_CPU_PAGE_PROPERTY_UNKNOWN, D3D12_MEMORY_POOL_UNKNOWN, 1, 1};
  D3D12_RESOURCE_DESC d = {D3D12_RESOURCE_DIMENSION_BUFFER, 0, bytes, 1, 1, 1, DXGI_FORMAT_UNKNOWN, {1, 0}, D3D12_TEXTURE_LAYOUT_ROW_MAJOR, D3D12_RESOURCE_FLAG_NONE};
  ID3D12Resource *r; check(ID3D12Device_CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_GENERIC_READ, 0, &IID_ID3D12Resource, (void **)&r), "CreateCommittedResource");
  return r;
}
static ULONG count(IUnknown *u) { IUnknown_AddRef(u); return IUnknown_Release(u); }

int main(void) {
  ID3D12Device *dev; check(D3D12CreateDevice(0, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&dev), "D3D12CreateDevice");
  const int T2 = D3D12_RESOURCE_DIMENSION_TEXTURE2D, T3 = D3D12_RESOURCE_DIMENSION_TEXTURE3D;
  parts(dev, "RGBA8", DXGI_FORMAT_R8G8B8A8_UNORM, T2, 100, 60, 1, 7, 0, 7, 0);
  parts(dev, "BC1", DXGI_FORMAT_BC1_UNORM, T2, 64, 32, 1, 7, 0, 7, 0);
  parts(dev, "BC6H", DXGI_FORMAT_BC6H_UF16, T2, 512, 512, 2, 10, 6, 6, 0);
  parts(dev, "BC7", DXGI_FORMAT_BC7_UNORM, T2, 36, 20, 1, 6, 0, 6, 1000);
  parts(dev, "R8", DXGI_FORMAT_R8_UNORM, T2, 300, 3, 3, 1, 1, 2, 0);
  parts(dev, "RGBA16F", DXGI_FORMAT_R16G16B16A16_FLOAT, T3, 20, 6, 5, 3, 0, 3, 0);
  parts(dev, "BC4", DXGI_FORMAT_BC4_UNORM, T3, 16, 16, 4, 5, 0, 5, 512);
  parts(dev, "R11G11B10", DXGI_FORMAT_R11G11B10_FLOAT, T2, 1, 1, 1, 1, 0, 1, 0);
  parts(dev, "a buffer", DXGI_FORMAT_UNKNOWN, D3D12_RESOURCE_DIMENSION_BUFFER, 1000, 1, 1, 1, 0, 1, 0);
  parts(dev, "RGBA8, all levels", DXGI_FORMAT_R8G8B8A8_UNORM, T2, 16, 8, 2, 0, 3, 4, 0);
  made(dev, "a target", T2, 4096, 4096, 1, 0, 1, DXGI_FORMAT_R8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
  made(dev, "a texture", T2, 100, 7, 3, 0, 1, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_NONE);
  made(dev, "a texture", T2, 256, 256, 1, 3, 1, DXGI_FORMAT_BC1_UNORM, D3D12_RESOURCE_FLAG_NONE);
  made(dev, "a 3D texture", T3, 4, 8, 64, 0, 1, DXGI_FORMAT_R16_FLOAT, D3D12_RESOURCE_FLAG_NONE);
  made(dev, "a 1D texture", D3D12_RESOURCE_DIMENSION_TEXTURE1D, 300, 1, 1, 0, 1, DXGI_FORMAT_R8_UNORM, D3D12_RESOURCE_FLAG_NONE);
  made(dev, "four samples", T2, 64, 64, 1, 0, 4, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
  made(dev, "a buffer", D3D12_RESOURCE_DIMENSION_BUFFER, 1000, 1, 1, 1, 1, DXGI_FORMAT_UNKNOWN, D3D12_RESOURCE_FLAG_NONE);

  ID3D12Resource *r = buffer(dev, 65536), *s = buffer(dev, 256); char got[16] = {0}; UINT n = sizeof got;
  printf("objects: private data not set: 0x%08lx, size %u\n", (unsigned long)ID3D12Resource_GetPrivateData(r, &A, &n, got), n);
  printf("objects: set: 0x%08lx\n", (unsigned long)ID3D12Resource_SetPrivateData(r, &A, 6, "metro"));
  n = 0; printf("objects: its size: 0x%08lx", (unsigned long)ID3D12Resource_GetPrivateData(r, &A, &n, 0)); printf(", %u\n", n);
  n = 3; printf("objects: into 3 bytes: 0x%08lx", (unsigned long)ID3D12Resource_GetPrivateData(r, &A, &n, got)); printf(", %u\n", n);
  n = sizeof got; printf("objects: into 16: 0x%08lx", (unsigned long)ID3D12Resource_GetPrivateData(r, &A, &n, got)); printf(", %u, %s\n", n, got);
  n = sizeof got; printf("objects: of another object: 0x%08lx\n", (unsigned long)ID3D12Resource_GetPrivateData(s, &A, &n, got));
  check(ID3D12Resource_SetPrivateDataInterface(r, &B, (IUnknown *)s), "SetPrivateDataInterface");
  printf("objects: a buffer kept with another has %lu references\n", count((IUnknown *)s));
  ID3D12Resource *back = 0; n = sizeof back; check(ID3D12Resource_GetPrivateData(r, &B, &n, &back), "GetPrivateData (an interface)");
  printf("objects: asked for, it is %s, with %lu\n", back == s ? "the same" : "another", count((IUnknown *)s)); ID3D12Resource_Release(back);
  Own own = {&own_vtbl, 1}; check(ID3D12Resource_SetPrivateDataInterface(r, &B, (IUnknown *)&own), "SetPrivateDataInterface (the program's)");
  printf("objects: replaced by an object of the program's: %lu and %ld\n", count((IUnknown *)s), own.refs);
  ID3D12Resource_Release(r); printf("objects: the buffer let go: %ld\n", own.refs);
  printf("objects: SetPrivateData of the device: 0x%08lx", (unsigned long)ID3D12Device_SetPrivateData(dev, &A, 4, "abc")); n = sizeof got;
  printf(", read: 0x%08lx, %s\n", (unsigned long)ID3D12Device_GetPrivateData(dev, &A, &n, got), got);

  // a table of two ranges, a root constant buffer, four constants and a sampler, in both versions
  D3D12_DESCRIPTOR_RANGE g0[2] = {{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 3, 1, 0, 0}, {D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND}};
  D3D12_DESCRIPTOR_RANGE1 g1[2] = {{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 3, 1, 0, D3D12_DESCRIPTOR_RANGE_FLAG_DATA_VOLATILE, 0}, {D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0, D3D12_DESCRIPTOR_RANGE_FLAG_NONE, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND}};
  D3D12_ROOT_PARAMETER p0[3]; memset(p0, 0, sizeof p0); D3D12_ROOT_PARAMETER1 p1[3]; memset(p1, 0, sizeof p1);
  p0[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; p0[0].DescriptorTable.NumDescriptorRanges = 2; p0[0].DescriptorTable.pDescriptorRanges = g0;
  p0[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV; p0[1].Descriptor.ShaderRegister = 2; p0[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
  p0[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; p0[2].Constants.ShaderRegister = 3; p0[2].Constants.Num32BitValues = 4;
  p1[0].ParameterType = p0[0].ParameterType; p1[0].DescriptorTable.NumDescriptorRanges = 2; p1[0].DescriptorTable.pDescriptorRanges = g1;
  p1[1].ParameterType = p0[1].ParameterType; p1[1].Descriptor.ShaderRegister = 2; p1[1].Descriptor.Flags = D3D12_ROOT_DESCRIPTOR_FLAG_DATA_STATIC; p1[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
  p1[2].ParameterType = p0[2].ParameterType; p1[2].Constants = p0[2].Constants;
  D3D12_STATIC_SAMPLER_DESC sm; memset(&sm, 0, sizeof sm); sm.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR; sm.AddressU = sm.AddressV = sm.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP; sm.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS; sm.MaxLOD = 9; sm.ShaderRegister = 1;
  for (int v = 1; v <= 2; v++) {
    D3D12_VERSIONED_ROOT_SIGNATURE_DESC d; memset(&d, 0, sizeof d); d.Version = v == 1 ? D3D_ROOT_SIGNATURE_VERSION_1_0 : D3D_ROOT_SIGNATURE_VERSION_1_1;
    if (v == 1) { D3D12_ROOT_SIGNATURE_DESC x = {3, p0, 1, &sm, D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT}; d.Desc_1_0 = x; }
    else { D3D12_ROOT_SIGNATURE_DESC1 x = {3, p1, 1, &sm, D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT}; d.Desc_1_1 = x; }
    ID3DBlob *blob = 0, *err = 0; HRESULT hr = D3D12SerializeVersionedRootSignature(&d, &blob, &err);
    printf("objects: a root signature of version 1.%d: 0x%08lx, errors %s", v - 1, (unsigned long)hr, err ? "said" : "none"); if (FAILED(hr)) { printf("\n"); continue; }
    ID3D12RootSignature *rs = 0; hr = ID3D12Device_CreateRootSignature(dev, 0, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob), &IID_ID3D12RootSignature, (void **)&rs);
    printf(", made: 0x%08lx\n", (unsigned long)hr);
    // (its words, from the RTS0 part when the blob is a container: Windows' is, and each part's header is 8 bytes)
    const unsigned *w = ID3D10Blob_GetBufferPointer(blob); unsigned bytes = (unsigned)ID3D10Blob_GetBufferSize(blob);
    if (w[0] == 0x43425844) for (unsigned i = 0, k = w[7]; i < k; i++) { const unsigned *q = (const unsigned *)((const char *)w + ((const unsigned *)ID3D10Blob_GetBufferPointer(blob))[8 + i]); if (q[0] == 0x30535452) { bytes = q[1]; w = q + 2; break; } }
    printf("objects:   %u bytes:", bytes); for (unsigned i = 0; i < bytes / 4; i++) printf(" %x", w[i]); printf("\n");
  }

  IDXGIFactory1 *f; check(CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&f), "CreateDXGIFactory1");
  IDXGIAdapter1 *a; check(IDXGIFactory1_EnumAdapters1(f, 0, &a), "EnumAdapters1"); DXGI_ADAPTER_DESC1 ad; check(IDXGIAdapter1_GetDesc1(a, &ad), "GetDesc1");
  printf("objects: the first adapter's vendor and device: %s, %s\n", ad.VendorId ? "said" : "0", ad.DeviceId ? "said" : "0");
  ID3D12Pageable *pg = (ID3D12Pageable *)s; ID3D12Device1 *d1; check(ID3D12Device_QueryInterface(dev, &IID_ID3D12Device1, (void **)&d1), "ID3D12Device1");
  D3D12_RESIDENCY_PRIORITY pr = D3D12_RESIDENCY_PRIORITY_HIGH; printf("objects: SetResidencyPriority: 0x%08lx\n", (unsigned long)ID3D12Device1_SetResidencyPriority(d1, 1, &pg, &pr));
  return 0;
}
