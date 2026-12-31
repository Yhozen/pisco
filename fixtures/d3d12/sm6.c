// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d12/sm6: what Unreal Engine 5 asks of Direct3D 12 beside what copy.c to rows.c do, in shader model 6 (sm6.hlsl):
//   64 dispatches that write a texture side by side, with a barrier of the app's only where they are read, and an atomic of all
//   of them on the same texels; elements of 16 bits written from a pixel shader; a geometry shader that works its triangles out.
// expected-sm6.txt is what it prints on Windows 11 (build 26200, an NVIDIA card; with --warp, Microsoft's software device, the
// same).
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <stdio.h>
#include <string.h>
#include "sm6.h"

static void check(HRESULT hr, const char *what) {
  if (FAILED(hr)) { printf("sm6: %s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
}
static ID3D12Device *dev; static ID3D12GraphicsCommandList *list; static ID3D12RootSignature *root;
static ID3D12Resource *resource(int heap, D3D12_RESOURCE_DIMENSION dim, unsigned w, unsigned h, unsigned layers, DXGI_FORMAT f, D3D12_RESOURCE_FLAGS flags, D3D12_RESOURCE_STATES state) {
  D3D12_HEAP_PROPERTIES p = {heap, 0, 0, 1, 1}; ID3D12Resource *r;
  D3D12_RESOURCE_DESC d = {dim, 0, w, h, (UINT16)layers, 1, f, {1, 0}, dim == D3D12_RESOURCE_DIMENSION_BUFFER ? D3D12_TEXTURE_LAYOUT_ROW_MAJOR : D3D12_TEXTURE_LAYOUT_UNKNOWN, flags};
  check(ID3D12Device_CreateCommittedResource(dev, &p, 0, &d, state, 0, &IID_ID3D12Resource, (void **)&r), "CreateCommittedResource"); return r;
}
static ID3D12Resource *buffer(int heap, unsigned n, D3D12_RESOURCE_FLAGS flags, D3D12_RESOURCE_STATES state) { return resource(heap, D3D12_RESOURCE_DIMENSION_BUFFER, n, 1, 1, DXGI_FORMAT_UNKNOWN, flags, state); }
static ID3D12PipelineState *compute(const void *code, size_t n) {
  D3D12_COMPUTE_PIPELINE_STATE_DESC d; memset(&d, 0, sizeof d); d.pRootSignature = root; d.CS.pShaderBytecode = code; d.CS.BytecodeLength = n; ID3D12PipelineState *p;
  check(ID3D12Device_CreateComputePipelineState(dev, &d, &IID_ID3D12PipelineState, (void **)&p), "CreateComputePipelineState"); return p;
}
#define CS(x) compute(x, sizeof x)
static ID3D12PipelineState *graphics(D3D12_SHADER_BYTECODE vs, D3D12_SHADER_BYTECODE gs, D3D12_SHADER_BYTECODE ps, int adds) {
  D3D12_GRAPHICS_PIPELINE_STATE_DESC p; memset(&p, 0, sizeof p); p.pRootSignature = root; p.VS = vs; p.GS = gs; p.PS = ps; p.SampleMask = ~0u; p.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; p.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
  D3D12_RENDER_TARGET_BLEND_DESC *b = p.BlendState.RenderTarget; b->RenderTargetWriteMask = 15;
  if (adds) { b->BlendEnable = 1; b->SrcBlend = b->DestBlend = b->SrcBlendAlpha = b->DestBlendAlpha = D3D12_BLEND_ONE; b->BlendOp = b->BlendOpAlpha = D3D12_BLEND_OP_ADD; }
  p.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE; p.NumRenderTargets = 1; p.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM; p.SampleDesc.Count = 1; ID3D12PipelineState *s;
  check(ID3D12Device_CreateGraphicsPipelineState(dev, &p, &IID_ID3D12PipelineState, (void **)&s), "CreateGraphicsPipelineState"); return s;
}
#define SHADER(x) (D3D12_SHADER_BYTECODE){x, sizeof x}
static void written(void) { D3D12_RESOURCE_BARRIER b = {.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV}; ID3D12GraphicsCommandList_ResourceBarrier(list, 1, &b); }
static void to(ID3D12Resource *r, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES state) {
  D3D12_RESOURCE_BARRIER b = {.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION, .Transition = {r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, from, state}}; ID3D12GraphicsCommandList_ResourceBarrier(list, 1, &b);
}
static void dispatches(ID3D12PipelineState *p, unsigned many, unsigned first) {
  ID3D12GraphicsCommandList_SetPipelineState(list, p); ID3D12GraphicsCommandList_SetComputeRoot32BitConstant(list, 0, first, 1);
  for (unsigned n = 0; n < many; n++) { ID3D12GraphicsCommandList_SetComputeRoot32BitConstant(list, 0, n, 0); ID3D12GraphicsCommandList_Dispatch(list, 1, 1, 1); }
}
int main(int argc, char **argv) {
  IUnknown *adapter = 0; const D3D12_RESOURCE_FLAGS uav = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, rt = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET; const D3D12_RESOURCE_STATES UA = D3D12_RESOURCE_STATE_UNORDERED_ACCESS, RT = D3D12_RESOURCE_STATE_RENDER_TARGET, SRC = D3D12_RESOURCE_STATE_COPY_SOURCE, DST = D3D12_RESOURCE_STATE_COPY_DEST;
  if (argc > 1 && !strcmp(argv[1], "--warp")) { IDXGIFactory4 *f; check(CreateDXGIFactory1(&IID_IDXGIFactory4, (void **)&f), "CreateDXGIFactory1"); check(IDXGIFactory4_EnumWarpAdapter(f, &IID_IDXGIAdapter, (void **)&adapter), "EnumWarpAdapter"); }
  check(D3D12CreateDevice(adapter, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&dev), "D3D12CreateDevice");
  D3D12_COMMAND_QUEUE_DESC qd = {D3D12_COMMAND_LIST_TYPE_DIRECT, 0, 0, 0}; ID3D12CommandQueue *queue; check(ID3D12Device_CreateCommandQueue(dev, &qd, &IID_ID3D12CommandQueue, (void **)&queue), "CreateCommandQueue");
  ID3D12CommandAllocator *alloc; check(ID3D12Device_CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void **)&alloc), "CreateCommandAllocator");
  check(ID3D12Device_CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc, 0, &IID_ID3D12GraphicsCommandList, (void **)&list), "CreateCommandList");
  ID3D12Fence *fence; check(ID3D12Device_CreateFence(dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&fence), "CreateFence"); HANDLE done = CreateEventA(0, 0, 0, 0);

  D3D12_DESCRIPTOR_RANGE range = {D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 2, 1, 0, 0}; D3D12_ROOT_PARAMETER rp[3]; memset(rp, 0, sizeof rp);
  rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; rp[0].Constants.Num32BitValues = 3; rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
  rp[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; rp[2].DescriptorTable.NumDescriptorRanges = 1; rp[2].DescriptorTable.pDescriptorRanges = &range;
  D3D12_ROOT_SIGNATURE_DESC rd; memset(&rd, 0, sizeof rd); rd.NumParameters = 3; rd.pParameters = rp; ID3DBlob *blob, *err; check(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err), "D3D12SerializeRootSignature");
  check(ID3D12Device_CreateRootSignature(dev, 0, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob), &IID_ID3D12RootSignature, (void **)&root), "CreateRootSignature");
  ID3D12PipelineState *fill = CS(cs_fill), *sum = CS(cs_sum), *twice = CS(cs_twice), *small = graphics(SHADER(vs_all), (D3D12_SHADER_BYTECODE){0, 0}, SHADER(ps_small), 0), *slices = graphics(SHADER(vs_corner), SHADER(gs_slices), SHADER(ps_colour), 1);

  const int own = D3D12_HEAP_TYPE_DEFAULT; const D3D12_RESOURCE_DIMENSION flat = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
  ID3D12Resource *sums = buffer(own, 1024, uav, UA), *shorts = buffer(own, 2048, uav, UA), *tiles = resource(own, flat, 72, 64, 1, DXGI_FORMAT_R32_UINT, uav, UA), *target = resource(own, flat, 32, 32, 1, DXGI_FORMAT_R8G8B8A8_UNORM, rt, RT),
    *layers = resource(own, flat, 16, 16, 4, DXGI_FORMAT_R8G8B8A8_UNORM, rt, RT), *back = buffer(D3D12_HEAP_TYPE_READBACK, 65536, 0, DST);
  typedef void (STDMETHODCALLTYPE *Cpu)(ID3D12DescriptorHeap *, D3D12_CPU_DESCRIPTOR_HANDLE *); typedef void (STDMETHODCALLTYPE *Gpu)(ID3D12DescriptorHeap *, D3D12_GPU_DESCRIPTOR_HANDLE *);   // (a struct returned by its address, which the C header leaves out)
  D3D12_DESCRIPTOR_HEAP_DESC hd = {D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 2, 0, 0}, vd = {D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 2, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0}; ID3D12DescriptorHeap *heap, *views;
  check(ID3D12Device_CreateDescriptorHeap(dev, &hd, &IID_ID3D12DescriptorHeap, (void **)&heap), "CreateDescriptorHeap"); check(ID3D12Device_CreateDescriptorHeap(dev, &vd, &IID_ID3D12DescriptorHeap, (void **)&views), "CreateDescriptorHeap");
  D3D12_CPU_DESCRIPTOR_HANDLE rtv[2], view[2]; D3D12_GPU_DESCRIPTOR_HANDLE table; ((Cpu)(void *)heap->lpVtbl->GetCPUDescriptorHandleForHeapStart)(heap, rtv); ((Cpu)(void *)views->lpVtbl->GetCPUDescriptorHandleForHeapStart)(views, view); ((Gpu)(void *)views->lpVtbl->GetGPUDescriptorHandleForHeapStart)(views, &table);
  rtv[1].ptr = rtv[0].ptr + ID3D12Device_GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV); view[1].ptr = view[0].ptr + ID3D12Device_GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
  ID3D12Device_CreateRenderTargetView(dev, target, 0, rtv[0]); ID3D12Device_CreateRenderTargetView(dev, layers, 0, rtv[1]);
  D3D12_UNORDERED_ACCESS_VIEW_DESC ud; memset(&ud, 0, sizeof ud); ud.Format = DXGI_FORMAT_R16_UINT; ud.ViewDimension = D3D12_UAV_DIMENSION_BUFFER; ud.Buffer.NumElements = 1024; ID3D12Device_CreateUnorderedAccessView(dev, shorts, 0, &ud, view[0]); ID3D12Device_CreateUnorderedAccessView(dev, tiles, 0, 0, view[1]);

  ID3D12GraphicsCommandList_SetDescriptorHeaps(list, 1, &views); ID3D12GraphicsCommandList_SetComputeRootSignature(list, root); ID3D12GraphicsCommandList_SetComputeRootUnorderedAccessView(list, 1, ID3D12Resource_GetGPUVirtualAddress(sums)); ID3D12GraphicsCommandList_SetComputeRootDescriptorTable(list, 2, table);
  dispatches(fill, 64, 0); written(); dispatches(sum, 65, 0); written(); dispatches(twice, 65, 0); written(); dispatches(sum, 65, 65); to(sums, UA, SRC); ID3D12GraphicsCommandList_CopyBufferRegion(list, back, 0, sums, 0, 520);

  ID3D12GraphicsCommandList_SetGraphicsRootSignature(list, root); ID3D12GraphicsCommandList_SetGraphicsRootUnorderedAccessView(list, 1, ID3D12Resource_GetGPUVirtualAddress(shorts)); ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(list, 2, table); ID3D12GraphicsCommandList_SetGraphicsRoot32BitConstant(list, 0, 4, 2);
  const float black[4] = {0, 0, 0, 0}; ID3D12GraphicsCommandList_IASetPrimitiveTopology(list, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  for (int k = 0; k < 2; k++) {
    const int size = k ? 16 : 32; D3D12_VIEWPORT vp = {0, 0, (float)size, (float)size, 0, 1}; D3D12_RECT sc = {0, 0, size, size}; ID3D12GraphicsCommandList_RSSetViewports(list, 1, &vp); ID3D12GraphicsCommandList_RSSetScissorRects(list, 1, &sc);
    ID3D12GraphicsCommandList_OMSetRenderTargets(list, 1, &rtv[k], 0, 0); ID3D12GraphicsCommandList_ClearRenderTargetView(list, rtv[k], black, 0, 0); ID3D12GraphicsCommandList_SetPipelineState(list, k ? slices : small); ID3D12GraphicsCommandList_DrawInstanced(list, k ? 9 : 3, 1, 0, 0);
  }
  to(shorts, UA, SRC); ID3D12GraphicsCommandList_CopyBufferRegion(list, back, 4096, shorts, 0, 2048); to(layers, RT, SRC);
  for (unsigned s = 0; s < 4; s++) {
    D3D12_TEXTURE_COPY_LOCATION d = {.pResource = back, .Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, .PlacedFootprint = {8192 + 4096 * s, {DXGI_FORMAT_R8G8B8A8_UNORM, 16, 16, 1, 256}}}, f = {.pResource = layers, .Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, .SubresourceIndex = s};
    ID3D12GraphicsCommandList_CopyTextureRegion(list, &d, 0, 0, 0, &f, 0);
  }
  check(ID3D12GraphicsCommandList_Close(list), "Close"); ID3D12CommandQueue_ExecuteCommandLists(queue, 1, (ID3D12CommandList **)&list); check(ID3D12CommandQueue_Signal(queue, fence, 1), "Signal"); check(ID3D12Fence_SetEventOnCompletion(fence, 1, done), "SetEventOnCompletion"); WaitForSingleObject(done, INFINITE);
  check(ID3D12Device_GetDeviceRemovedReason(dev), "the device"); const unsigned char *c; check(ID3D12Resource_Map(back, 0, 0, (void **)&c), "Map");

  printf("sm6: drawn\n"); const unsigned *s = (const unsigned *)c; const unsigned short *w = (const unsigned short *)(c + 4096);
  for (int k = 0; k < 2; k++) { unsigned all = 0; for (int i = 0; i < 65; i++) all = all * 31 + s[65 * k + i]; printf("sm6: gpu tiles %s: %08x, the first %08x, the last %08x, all dispatches' %08x\n", k ? "changed" : "written", all, s[65 * k], s[65 * k + 63], s[65 * k + 64]); }
  int right = 0; for (int i = 0; i < 1024; i++) right += w[i] == (unsigned short)((i & 31) * 1000 + (i >> 5)); printf("sm6: gpu 16 bits: %d of 1024 as written, %u %u %u %u\n", right, w[0], w[1], w[33], w[1023]);
  for (int k = 0; k < 4; k++) { unsigned lit = 0, sum3[3] = {0, 0, 0}; for (int i = 0; i < 256; i++) { const unsigned char *x = c + 8192 + 4096 * k + 256 * (i >> 4) + 4 * (i & 15); lit += x[2] != 0; for (int j = 0; j < 3; j++) sum3[j] += x[j]; } printf("sm6: gpu slice %d: %u texels, %u %u %u\n", k, lit, sum3[0], sum3[1], sum3[2]); }
  return 0;
}
