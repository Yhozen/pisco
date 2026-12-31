// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d12/patches: two patches of 3 points, drawn through a hull and a domain shader that leave them as they are
// (every factor is 1), into a target of 64x64. Their vertex shader makes the position and all the pixel shader reads,
// so a back end without tessellation can draw them as the triangles they are, and the picture is the same. The shaders
// are patches.hlsl. expected-patches.txt is what it prints on Windows 11 (build 26200, an NVIDIA card).
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d12.h>
#include <stdio.h>
#include <string.h>
#include "patches.h"

static void check(HRESULT hr, const char *what) {
  if (FAILED(hr)) { printf("patches: %s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
}
int main(void) {
  ID3D12Device *dev; check(D3D12CreateDevice(0, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&dev), "D3D12CreateDevice");
  D3D12_COMMAND_QUEUE_DESC qd = {D3D12_COMMAND_LIST_TYPE_DIRECT, 0, 0, 0}; ID3D12CommandQueue *queue; check(ID3D12Device_CreateCommandQueue(dev, &qd, &IID_ID3D12CommandQueue, (void **)&queue), "CreateCommandQueue");
  ID3D12CommandAllocator *alloc; check(ID3D12Device_CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void **)&alloc), "CreateCommandAllocator");
  ID3D12GraphicsCommandList *list; check(ID3D12Device_CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc, 0, &IID_ID3D12GraphicsCommandList, (void **)&list), "CreateCommandList");
  ID3D12Fence *fence; check(ID3D12Device_CreateFence(dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&fence), "CreateFence"); HANDLE done = CreateEventA(0, 0, 0, 0);

  D3D12_ROOT_SIGNATURE_DESC rd; memset(&rd, 0, sizeof rd); ID3DBlob *blob, *err; check(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err), "D3D12SerializeRootSignature");
  ID3D12RootSignature *root; check(ID3D12Device_CreateRootSignature(dev, 0, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob), &IID_ID3D12RootSignature, (void **)&root), "CreateRootSignature");
  D3D12_GRAPHICS_PIPELINE_STATE_DESC p; memset(&p, 0, sizeof p); p.pRootSignature = root;
  p.VS.pShaderBytecode = vs_code; p.VS.BytecodeLength = sizeof vs_code; p.HS.pShaderBytecode = hs_code; p.HS.BytecodeLength = sizeof hs_code;
  p.DS.pShaderBytecode = ds_code; p.DS.BytecodeLength = sizeof ds_code; p.PS.pShaderBytecode = ps_code; p.PS.BytecodeLength = sizeof ps_code;
  p.BlendState.RenderTarget[0].RenderTargetWriteMask = 15; p.SampleMask = ~0u; p.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; p.RasterizerState.CullMode = D3D12_CULL_MODE_BACK; p.RasterizerState.DepthClipEnable = 1;
  p.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH; p.NumRenderTargets = 1; p.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM; p.SampleDesc.Count = 1;
  ID3D12PipelineState *pso; check(ID3D12Device_CreateGraphicsPipelineState(dev, &p, &IID_ID3D12PipelineState, (void **)&pso), "CreateGraphicsPipelineState");

  D3D12_HEAP_PROPERTIES gpu = {D3D12_HEAP_TYPE_DEFAULT, 0, 0, 1, 1}, cpu = {D3D12_HEAP_TYPE_READBACK, 0, 0, 1, 1};
  D3D12_RESOURCE_DESC t = {D3D12_RESOURCE_DIMENSION_TEXTURE2D, 0, 64, 64, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D12_TEXTURE_LAYOUT_UNKNOWN, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET}, b = {D3D12_RESOURCE_DIMENSION_BUFFER, 0, 64 * 256, 1, 1, 1, DXGI_FORMAT_UNKNOWN, {1, 0}, D3D12_TEXTURE_LAYOUT_ROW_MAJOR, 0};
  ID3D12Resource *target, *back; const float black[4] = {0, 0, 0, 1}; D3D12_CLEAR_VALUE cv = {DXGI_FORMAT_R8G8B8A8_UNORM, {{0, 0, 0, 1}}};
  check(ID3D12Device_CreateCommittedResource(dev, &gpu, 0, &t, D3D12_RESOURCE_STATE_RENDER_TARGET, &cv, &IID_ID3D12Resource, (void **)&target), "CreateCommittedResource (target)");
  check(ID3D12Device_CreateCommittedResource(dev, &cpu, 0, &b, D3D12_RESOURCE_STATE_COPY_DEST, 0, &IID_ID3D12Resource, (void **)&back), "CreateCommittedResource (read back)");
  D3D12_DESCRIPTOR_HEAP_DESC hd = {D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, 0, 0}; ID3D12DescriptorHeap *heap; check(ID3D12Device_CreateDescriptorHeap(dev, &hd, &IID_ID3D12DescriptorHeap, (void **)&heap), "CreateDescriptorHeap");
  D3D12_CPU_DESCRIPTOR_HANDLE rtv; ((void (STDMETHODCALLTYPE *)(ID3D12DescriptorHeap *, D3D12_CPU_DESCRIPTOR_HANDLE *))(void *)heap->lpVtbl->GetCPUDescriptorHandleForHeapStart)(heap, &rtv);
  ID3D12Device_CreateRenderTargetView(dev, target, 0, rtv);

  D3D12_VIEWPORT vp = {0, 0, 64, 64, 0, 1}; D3D12_RECT sc = {0, 0, 64, 64};
  ID3D12GraphicsCommandList_SetGraphicsRootSignature(list, root); ID3D12GraphicsCommandList_SetPipelineState(list, pso); ID3D12GraphicsCommandList_RSSetViewports(list, 1, &vp); ID3D12GraphicsCommandList_RSSetScissorRects(list, 1, &sc);
  ID3D12GraphicsCommandList_OMSetRenderTargets(list, 1, &rtv, 0, 0); ID3D12GraphicsCommandList_ClearRenderTargetView(list, rtv, black, 0, 0);
  ID3D12GraphicsCommandList_IASetPrimitiveTopology(list, D3D_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST); ID3D12GraphicsCommandList_DrawInstanced(list, 6, 1, 0, 0);
  D3D12_RESOURCE_BARRIER ba = {.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION, .Transition = {target, 0, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE}}; ID3D12GraphicsCommandList_ResourceBarrier(list, 1, &ba);
  D3D12_TEXTURE_COPY_LOCATION to = {.pResource = back, .Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, .PlacedFootprint = {0, {DXGI_FORMAT_R8G8B8A8_UNORM, 64, 64, 1, 256}}}, from = {.pResource = target, .Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX};
  ID3D12GraphicsCommandList_CopyTextureRegion(list, &to, 0, 0, 0, &from, 0); check(ID3D12GraphicsCommandList_Close(list), "Close");
  ID3D12CommandQueue_ExecuteCommandLists(queue, 1, (ID3D12CommandList **)&list); check(ID3D12CommandQueue_Signal(queue, fence, 1), "Signal"); check(ID3D12Fence_SetEventOnCompletion(fence, 1, done), "SetEventOnCompletion"); WaitForSingleObject(done, INFINITE);
  const unsigned char *m; check(ID3D12Resource_Map(back, 0, 0, (void **)&m), "Map");
  static const int at[4][2] = {{8, 8}, {40, 40}, {60, 8}, {8, 60}}; unsigned seen = 0;
  printf("patches: drawn\n");
  for (int i = 0; i < 4; i++) { const unsigned char *c = m + at[i][1] * 256 + at[i][0] * 4; printf("patches: gpu at %d,%d: %u %u %u %u\n", at[i][0], at[i][1], c[0], c[1], c[2], c[3]); }
  for (int y = 0; y < 64; y++) for (int x = 0; x < 64; x++) seen += m[y * 256 + x * 4 + 2] != 0;
  printf("patches: gpu %u pixels of 4096\n", seen);
  return 0;
}
