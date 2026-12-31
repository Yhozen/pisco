// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d12/rows: a constant buffer read past the size its shader declares. 16 columns each read one row of an array
// that the shader declares with 13 (rows.hlsl), by a number from another buffer; the buffer bound has 256. Read in the
// vertex shader and in the pixel shader, through a view in a table and through a root view, which has no size (so what
// is past the buffer is not printed for it). Row r is r in red, 7 in green, 255 in blue, and one past the view's end is
// zeros. expected-rows.txt is what it prints on Windows 11 (build 26200, an NVIDIA card; with --warp, Microsoft's
// software device, the same).
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <stdio.h>
#include <string.h>
#include "rows.h"

static void check(HRESULT hr, const char *what) {
  if (FAILED(hr)) { printf("rows: %s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
}
static ID3D12Device *dev;
static ID3D12Resource *buffer(int heap, unsigned bytes, D3D12_RESOURCE_STATES state) {
  D3D12_HEAP_PROPERTIES h = {heap, 0, 0, 1, 1}; ID3D12Resource *r;
  D3D12_RESOURCE_DESC b = {D3D12_RESOURCE_DIMENSION_BUFFER, 0, bytes, 1, 1, 1, DXGI_FORMAT_UNKNOWN, {1, 0}, D3D12_TEXTURE_LAYOUT_ROW_MAJOR, 0};
  check(ID3D12Device_CreateCommittedResource(dev, &h, 0, &b, state, 0, &IID_ID3D12Resource, (void **)&r), "CreateCommittedResource (a buffer)"); return r;
}
int main(int argc, char **argv) {
  // (two inside the 13 declared; to 255 inside the buffer; to 4,095 inside the largest constant buffer; and past that)
  static const unsigned row[16] = {0, 12, 13, 20, 40, 63, 64, 100, 255, 256, 300, 4095, 4096, 4109, 65536, 0xffffffff};
  IUnknown *adapter = 0;
  if (argc > 1 && !strcmp(argv[1], "--warp")) { IDXGIFactory4 *f; check(CreateDXGIFactory1(&IID_IDXGIFactory4, (void **)&f), "CreateDXGIFactory1"); check(IDXGIFactory4_EnumWarpAdapter(f, &IID_IDXGIAdapter, (void **)&adapter), "EnumWarpAdapter"); }
  check(D3D12CreateDevice(adapter, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&dev), "D3D12CreateDevice");
  D3D12_COMMAND_QUEUE_DESC qd = {D3D12_COMMAND_LIST_TYPE_DIRECT, 0, 0, 0}; ID3D12CommandQueue *queue; check(ID3D12Device_CreateCommandQueue(dev, &qd, &IID_ID3D12CommandQueue, (void **)&queue), "CreateCommandQueue");
  ID3D12CommandAllocator *alloc; check(ID3D12Device_CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void **)&alloc), "CreateCommandAllocator");
  ID3D12GraphicsCommandList *list; check(ID3D12Device_CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc, 0, &IID_ID3D12GraphicsCommandList, (void **)&list), "CreateCommandList");
  ID3D12Fence *fence; check(ID3D12Device_CreateFence(dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&fence), "CreateFence"); HANDLE done = CreateEventA(0, 0, 0, 0);

  ID3D12RootSignature *root[2]; ID3D12PipelineState *pso[2];
  for (int k = 0; k < 2; k++) {
    D3D12_DESCRIPTOR_RANGE range = {D3D12_DESCRIPTOR_RANGE_TYPE_CBV, 1, 1, 0, 0};
    D3D12_ROOT_PARAMETER rp[2]; memset(rp, 0, sizeof rp); rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    if (k) { rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV; rp[1].Descriptor.ShaderRegister = 1; }
    else { rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; rp[1].DescriptorTable.NumDescriptorRanges = 1; rp[1].DescriptorTable.pDescriptorRanges = &range; }
    D3D12_ROOT_SIGNATURE_DESC rd; memset(&rd, 0, sizeof rd); rd.NumParameters = 2; rd.pParameters = rp; ID3DBlob *blob, *err; check(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err), "D3D12SerializeRootSignature");
    check(ID3D12Device_CreateRootSignature(dev, 0, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob), &IID_ID3D12RootSignature, (void **)&root[k]), "CreateRootSignature");
    D3D12_GRAPHICS_PIPELINE_STATE_DESC p; memset(&p, 0, sizeof p); p.pRootSignature = root[k];
    p.VS.pShaderBytecode = vs_code; p.VS.BytecodeLength = sizeof vs_code; p.PS.pShaderBytecode = ps_code; p.PS.BytecodeLength = sizeof ps_code;
    p.BlendState.RenderTarget[0].RenderTargetWriteMask = 15; p.SampleMask = ~0u; p.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; p.RasterizerState.CullMode = D3D12_CULL_MODE_NONE; p.RasterizerState.DepthClipEnable = 1;
    p.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE; p.NumRenderTargets = 1; p.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM; p.SampleDesc.Count = 1;
    check(ID3D12Device_CreateGraphicsPipelineState(dev, &p, &IID_ID3D12PipelineState, (void **)&pso[k]), "CreateGraphicsPipelineState");
  }

  ID3D12Resource *at = buffer(D3D12_HEAP_TYPE_UPLOAD, 256, D3D12_RESOURCE_STATE_GENERIC_READ), *rows = buffer(D3D12_HEAP_TYPE_UPLOAD, 4096, D3D12_RESOURCE_STATE_GENERIC_READ), *back = buffer(D3D12_HEAP_TYPE_READBACK, 32 * 256, D3D12_RESOURCE_STATE_COPY_DEST);
  void *m; check(ID3D12Resource_Map(at, 0, 0, &m), "Map"); memcpy(m, row, sizeof row);
  float (*f)[4]; check(ID3D12Resource_Map(rows, 0, 0, (void **)&f), "Map"); for (int i = 0; i < 256; i++) { f[i][0] = i / 255.0f; f[i][1] = 7 / 255.0f; f[i][2] = f[i][3] = 1; }
  D3D12_HEAP_PROPERTIES gpu = {D3D12_HEAP_TYPE_DEFAULT, 0, 0, 1, 1}; ID3D12Resource *target; const float black[4] = {0, 0, 0, 1}; D3D12_CLEAR_VALUE cv = {DXGI_FORMAT_R8G8B8A8_UNORM, {{0, 0, 0, 1}}};
  D3D12_RESOURCE_DESC t = {D3D12_RESOURCE_DIMENSION_TEXTURE2D, 0, 16, 32, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D12_TEXTURE_LAYOUT_UNKNOWN, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET};
  check(ID3D12Device_CreateCommittedResource(dev, &gpu, 0, &t, D3D12_RESOURCE_STATE_RENDER_TARGET, &cv, &IID_ID3D12Resource, (void **)&target), "CreateCommittedResource (target)");
  D3D12_DESCRIPTOR_HEAP_DESC hd = {D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, 0, 0}, vd = {D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0}; ID3D12DescriptorHeap *heap, *views;
  check(ID3D12Device_CreateDescriptorHeap(dev, &hd, &IID_ID3D12DescriptorHeap, (void **)&heap), "CreateDescriptorHeap"); check(ID3D12Device_CreateDescriptorHeap(dev, &vd, &IID_ID3D12DescriptorHeap, (void **)&views), "CreateDescriptorHeap (views)");
  typedef void (STDMETHODCALLTYPE *Cpu)(ID3D12DescriptorHeap *, D3D12_CPU_DESCRIPTOR_HANDLE *); typedef void (STDMETHODCALLTYPE *Gpu)(ID3D12DescriptorHeap *, D3D12_GPU_DESCRIPTOR_HANDLE *);   // (a struct returned by its address, which the C header leaves out)
  D3D12_CPU_DESCRIPTOR_HANDLE rtv, view; D3D12_GPU_DESCRIPTOR_HANDLE table; ((Cpu)(void *)heap->lpVtbl->GetCPUDescriptorHandleForHeapStart)(heap, &rtv); ((Cpu)(void *)views->lpVtbl->GetCPUDescriptorHandleForHeapStart)(views, &view); ((Gpu)(void *)views->lpVtbl->GetGPUDescriptorHandleForHeapStart)(views, &table);
  ID3D12Device_CreateRenderTargetView(dev, target, 0, rtv);
  D3D12_CONSTANT_BUFFER_VIEW_DESC cd = {ID3D12Resource_GetGPUVirtualAddress(rows), 256 * 16}; ID3D12Device_CreateConstantBufferView(dev, &cd, view);

  D3D12_RECT sc = {0, 0, 16, 32}; ID3D12GraphicsCommandList_RSSetScissorRects(list, 1, &sc); ID3D12GraphicsCommandList_SetDescriptorHeaps(list, 1, &views);
  ID3D12GraphicsCommandList_OMSetRenderTargets(list, 1, &rtv, 0, 0); ID3D12GraphicsCommandList_ClearRenderTargetView(list, rtv, black, 0, 0); ID3D12GraphicsCommandList_IASetPrimitiveTopology(list, D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
  for (int k = 0; k < 2; k++) {
    D3D12_VIEWPORT vp = {0, 16.0f * k, 16, 16, 0, 1}; ID3D12GraphicsCommandList_RSSetViewports(list, 1, &vp);
    ID3D12GraphicsCommandList_SetGraphicsRootSignature(list, root[k]); ID3D12GraphicsCommandList_SetPipelineState(list, pso[k]); ID3D12GraphicsCommandList_SetGraphicsRootConstantBufferView(list, 0, ID3D12Resource_GetGPUVirtualAddress(at));
    if (k) ID3D12GraphicsCommandList_SetGraphicsRootConstantBufferView(list, 1, ID3D12Resource_GetGPUVirtualAddress(rows)); else ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(list, 1, table);
    ID3D12GraphicsCommandList_DrawInstanced(list, 4, 16, 0, 0);
  }
  D3D12_RESOURCE_BARRIER ba = {.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION, .Transition = {target, 0, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE}}; ID3D12GraphicsCommandList_ResourceBarrier(list, 1, &ba);
  D3D12_TEXTURE_COPY_LOCATION to = {.pResource = back, .Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, .PlacedFootprint = {0, {DXGI_FORMAT_R8G8B8A8_UNORM, 16, 32, 1, 256}}}, from = {.pResource = target, .Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX};
  ID3D12GraphicsCommandList_CopyTextureRegion(list, &to, 0, 0, 0, &from, 0); check(ID3D12GraphicsCommandList_Close(list), "Close");
  ID3D12CommandQueue_ExecuteCommandLists(queue, 1, (ID3D12CommandList **)&list); check(ID3D12CommandQueue_Signal(queue, fence, 1), "Signal"); check(ID3D12Fence_SetEventOnCompletion(fence, 1, done), "SetEventOnCompletion"); WaitForSingleObject(done, INFINITE);
  check(ID3D12Device_GetDeviceRemovedReason(dev), "the device"); const unsigned char *c; check(ID3D12Resource_Map(back, 0, 0, (void **)&c), "Map");
  printf("rows: drawn\n");
  for (int k = 0; k < 2; k++) for (int s = 0; s < 2; s++) for (int i = 0; i < (k ? 9 : 16); i++) {
    const unsigned char *x = c + (16 * k + 8 * s + 4) * 256 + 4 * i;
    printf("rows: gpu %s, %s shader, row %u: %u %u %u\n", k ? "root view" : "view", s ? "pixel" : "vertex", row[i], x[0], x[1], x[2]);
  }
  return 0;
}
