// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d12/groups: indirect dispatches of few groups and of very many, in shader model 6 (groups.hlsl). WebGPU has 65,535 a side, and a browser
// leaves one of more out without a word; Direct3D 12's drivers run them, and Unreal Engine 5 asks for 313,456. The GPU writes the arguments.
// The same shader is asked for few 96 times, then for many, then for few again, at the same place in the same buffer: nothing
// before the large one says that it comes. expected-groups.txt is what it prints on Windows 11 (build 26200, an NVIDIA card).
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d12.h>
#include <stdio.h>
#include <string.h>
#include "groups.h"

static void check(HRESULT hr, const char *what) {
  if (FAILED(hr)) { printf("groups: %s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
}
static ID3D12Device *dev; static ID3D12GraphicsCommandList *list; static ID3D12RootSignature *root;
static ID3D12Resource *buffer(int heap, unsigned n, D3D12_RESOURCE_FLAGS flags, D3D12_RESOURCE_STATES state) {
  D3D12_HEAP_PROPERTIES p = {heap, 0, 0, 1, 1}; D3D12_RESOURCE_DESC d = {D3D12_RESOURCE_DIMENSION_BUFFER, 0, n, 1, 1, 1, DXGI_FORMAT_UNKNOWN, {1, 0}, D3D12_TEXTURE_LAYOUT_ROW_MAJOR, flags}; ID3D12Resource *r;
  check(ID3D12Device_CreateCommittedResource(dev, &p, 0, &d, state, 0, &IID_ID3D12Resource, (void **)&r), "CreateCommittedResource"); return r;
}
static ID3D12PipelineState *compute(const void *code, size_t n) {
  D3D12_COMPUTE_PIPELINE_STATE_DESC d; memset(&d, 0, sizeof d); d.pRootSignature = root; d.CS.pShaderBytecode = code; d.CS.BytecodeLength = n; ID3D12PipelineState *p;
  check(ID3D12Device_CreateComputePipelineState(dev, &d, &IID_ID3D12PipelineState, (void **)&p), "CreateComputePipelineState"); return p;
}
#define CS(x) compute(x, sizeof x)
static void barrier(ID3D12Resource *r, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to) {
  D3D12_RESOURCE_BARRIER b = {.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION, .Transition = {r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, from, to}}; ID3D12GraphicsCommandList_ResourceBarrier(list, 1, &b);
}
// what each dispatch is asked for, and where in the buffer its arguments are
static const struct { unsigned groups[3], at; } ASKED[] = {
  {{130000, 1, 1}, 0}, {{100, 1, 1}, 0}, {{313456, 1, 1}, 0}, {{65535, 1, 1}, 16}, {{65536, 1, 1}, 16}, {{300, 3, 2}, 260}, {{0, 5, 5}, 260}, {{2, 40000, 1}, 516}, {{7, 1, 1}, 1020}};
enum { MANY = sizeof ASKED / sizeof *ASKED, FEW = 96, WORDS = 8 };

int main(void) {
  const D3D12_RESOURCE_STATES UA = D3D12_RESOURCE_STATE_UNORDERED_ACCESS, ARGS = D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT, SRC = D3D12_RESOURCE_STATE_COPY_SOURCE, DST = D3D12_RESOURCE_STATE_COPY_DEST; const D3D12_RESOURCE_FLAGS uav = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
  check(D3D12CreateDevice(0, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&dev), "D3D12CreateDevice");
  D3D12_COMMAND_QUEUE_DESC qd = {D3D12_COMMAND_LIST_TYPE_DIRECT, 0, 0, 0}; ID3D12CommandQueue *queue; check(ID3D12Device_CreateCommandQueue(dev, &qd, &IID_ID3D12CommandQueue, (void **)&queue), "CreateCommandQueue");
  ID3D12CommandAllocator *alloc; check(ID3D12Device_CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void **)&alloc), "CreateCommandAllocator");
  check(ID3D12Device_CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc, 0, &IID_ID3D12GraphicsCommandList, (void **)&list), "CreateCommandList");
  ID3D12Fence *fence; check(ID3D12Device_CreateFence(dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&fence), "CreateFence"); HANDLE done = CreateEventA(0, 0, 0, 0);
  D3D12_ROOT_PARAMETER rp[2]; memset(rp, 0, sizeof rp); rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; rp[0].Constants.Num32BitValues = 4; rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
  D3D12_ROOT_SIGNATURE_DESC rd; memset(&rd, 0, sizeof rd); rd.NumParameters = 2; rd.pParameters = rp; ID3DBlob *blob, *err; check(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err), "D3D12SerializeRootSignature");
  check(ID3D12Device_CreateRootSignature(dev, 0, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob), &IID_ID3D12RootSignature, (void **)&root), "CreateRootSignature");
  D3D12_INDIRECT_ARGUMENT_DESC ad = {.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH}; D3D12_COMMAND_SIGNATURE_DESC sd = {12, 1, &ad, 0}; ID3D12CommandSignature *sign; check(ID3D12Device_CreateCommandSignature(dev, &sd, 0, &IID_ID3D12CommandSignature, (void **)&sign), "CreateCommandSignature");
  ID3D12PipelineState *args = CS(cs_args), *count = CS(cs_count); const int own = D3D12_HEAP_TYPE_DEFAULT, size = 4 * WORDS * (FEW + MANY);
  ID3D12Resource *in = buffer(own, 1032, uav, ARGS), *out = buffer(own, size, uav, UA), *back = buffer(D3D12_HEAP_TYPE_READBACK, size, 0, DST);

  // (in lists of 32: three of few groups alone, and what was asked for in them is known by the fourth)
  const unsigned *c; for (int k = 0; k < FEW + MANY;) {
    ID3D12GraphicsCommandList_SetComputeRootSignature(list, root);
    for (int n = 0; n < 32 && k < FEW + MANY; n++, k++) {
      unsigned push[4] = {100, 1, 1, 0}; if (k >= FEW) { memcpy(push, ASKED[k - FEW].groups, 12); push[3] = ASKED[k - FEW].at; } const unsigned at = push[3];
      barrier(in, ARGS, UA); ID3D12GraphicsCommandList_SetPipelineState(list, args); ID3D12GraphicsCommandList_SetComputeRoot32BitConstants(list, 0, 4, push, 0); ID3D12GraphicsCommandList_SetComputeRootUnorderedAccessView(list, 1, ID3D12Resource_GetGPUVirtualAddress(in)); ID3D12GraphicsCommandList_Dispatch(list, 1, 1, 1); barrier(in, UA, ARGS);
      ID3D12GraphicsCommandList_SetPipelineState(list, count); ID3D12GraphicsCommandList_SetComputeRoot32BitConstant(list, 0, 4 * WORDS * k, 3); ID3D12GraphicsCommandList_SetComputeRootUnorderedAccessView(list, 1, ID3D12Resource_GetGPUVirtualAddress(out)); ID3D12GraphicsCommandList_ExecuteIndirect(list, sign, 1, in, at, 0, 0);
    }
    if (k == FEW + MANY) { barrier(out, UA, SRC); ID3D12GraphicsCommandList_CopyBufferRegion(list, back, 0, out, 0, size); }
    check(ID3D12GraphicsCommandList_Close(list), "Close"); ID3D12CommandQueue_ExecuteCommandLists(queue, 1, (ID3D12CommandList **)&list); check(ID3D12CommandQueue_Signal(queue, fence, k), "Signal"); check(ID3D12Fence_SetEventOnCompletion(fence, k, done), "SetEventOnCompletion"); WaitForSingleObject(done, INFINITE);
    Sleep(50);   // (as between two frames: what is read back of a list has come by the next)
    check(ID3D12CommandAllocator_Reset(alloc), "Reset"); check(ID3D12GraphicsCommandList_Reset(list, alloc, 0), "Reset");
  }
  check(ID3D12Device_GetDeviceRemovedReason(dev), "the device"); check(ID3D12Resource_Map(back, 0, 0, (void **)&c), "Map");

  printf("groups: run\n"); int right = 0; for (int k = 0; k < FEW; k++) right += c[WORDS * k] == 800 && !c[WORDS * k + 2] && c[WORDS * k + 1] == c[1]; printf("groups: gpu %d of %d dispatches of 100 groups as the first, %u threads, sum %08x\n", right, FEW, c[0], c[1]);
  for (int k = 0; k < MANY; k++) { const unsigned *w = c + WORDS * (FEW + k), *a = ASKED[k].groups; printf("groups: gpu %u x %u x %u: %u threads, sum %08x, %u of another group, the last group %u %u %u\n", a[0], a[1], a[2], w[0], w[1], w[2], w[3], w[4], w[5]); }
  return 0;
}
