// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d12/copy: Direct3D 12 without a window or a shader. 64 KiB written into an upload buffer are copied on
// the GPU into a readback buffer (CopyBufferRegion, two pieces at offsets) and, with --gpu, through a buffer in the
// default heap too (upload -> default -> readback: a buffer the CPU never sees). A fence signalled by the queue
// (Signal, then a second queue Wait on it) says when; the readback buffer is mapped and checked word for word. It
// prints what it found, the same on every GPU: what the GPU back end read and wrote of guest memory, at whatever
// address the runtime gave it (tests/gfx/d3d11.sh runs it built as wasm64 with the high heap: above 4 GiB).
// Node's null back end copies only between buffers the CPU sees, so --gpu is for a back end that draws.
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d12.h>
#include <stdio.h>
#include <string.h>

#define N 65536
static void check(HRESULT hr, const char *what) {
  if (FAILED(hr)) { printf("%s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
}
static ID3D12Resource *buffer(ID3D12Device *dev, D3D12_HEAP_TYPE type, D3D12_RESOURCE_STATES state) {
  D3D12_HEAP_PROPERTIES hp = {type, D3D12_CPU_PAGE_PROPERTY_UNKNOWN, D3D12_MEMORY_POOL_UNKNOWN, 1, 1};
  D3D12_RESOURCE_DESC d = {D3D12_RESOURCE_DIMENSION_BUFFER, 0, N, 1, 1, 1, DXGI_FORMAT_UNKNOWN, {1, 0}, D3D12_TEXTURE_LAYOUT_ROW_MAJOR, D3D12_RESOURCE_FLAG_NONE};
  ID3D12Resource *r; check(ID3D12Device_CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, &d, state, 0, &IID_ID3D12Resource, (void **)&r), "CreateCommittedResource");
  return r;
}
static unsigned word(unsigned i) { return i * 2654435761u ^ 0x5a5a0000u; }

int main(int argc, char **argv) {
  int gpu = argc > 1 && !strcmp(argv[1], "--gpu");
  ID3D12Device *dev; check(D3D12CreateDevice(0, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&dev), "D3D12CreateDevice");
  D3D12_COMMAND_QUEUE_DESC qd = {D3D12_COMMAND_LIST_TYPE_DIRECT, 0, D3D12_COMMAND_QUEUE_FLAG_NONE, 0};
  ID3D12CommandQueue *q, *q2; check(ID3D12Device_CreateCommandQueue(dev, &qd, &IID_ID3D12CommandQueue, (void **)&q), "CreateCommandQueue");
  check(ID3D12Device_CreateCommandQueue(dev, &qd, &IID_ID3D12CommandQueue, (void **)&q2), "CreateCommandQueue (2)");
  ID3D12CommandAllocator *a; check(ID3D12Device_CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void **)&a), "CreateCommandAllocator");
  ID3D12GraphicsCommandList *l; check(ID3D12Device_CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, a, 0, &IID_ID3D12GraphicsCommandList, (void **)&l), "CreateCommandList");
  ID3D12Fence *f; check(ID3D12Device_CreateFence(dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&f), "CreateFence");
  HANDLE ev = CreateEventA(0, FALSE, FALSE, 0);

  ID3D12Resource *up = buffer(dev, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ), *back = buffer(dev, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
  ID3D12Resource *mid = gpu ? buffer(dev, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST) : 0;
  unsigned *p; D3D12_RANGE none = {0, 0};
  check(ID3D12Resource_Map(up, 0, &none, (void **)&p), "Map (upload)");
  for (unsigned i = 0; i < N / 4; i++) p[i] = word(i);
  ID3D12Resource_Unmap(up, 0, 0);

  UINT64 value = 0;
  for (int round = 0; round < 2; round++) {
    if (round) { check(ID3D12CommandAllocator_Reset(a), "Reset (allocator)"); check(ID3D12GraphicsCommandList_Reset(l, a, 0), "Reset (list)"); }
    // round 0: the whole buffer in two pieces, the second half first; round 1: one piece at an offset, 4 KiB in
    ID3D12Resource *src = up;
    if (mid) { ID3D12GraphicsCommandList_CopyBufferRegion(l, mid, 0, up, 0, N); src = mid; }
    if (!round) { ID3D12GraphicsCommandList_CopyBufferRegion(l, back, N / 2, src, N / 2, N / 2); ID3D12GraphicsCommandList_CopyBufferRegion(l, back, 0, src, 0, N / 2); }
    else ID3D12GraphicsCommandList_CopyBufferRegion(l, back, 4096, src, 0, N - 4096);
    check(ID3D12GraphicsCommandList_Close(l), "Close");
    ID3D12CommandQueue_ExecuteCommandLists(q, 1, (ID3D12CommandList **)&l);
    check(ID3D12CommandQueue_Signal(q, f, ++value), "Signal");
    check(ID3D12CommandQueue_Wait(q2, f, value), "Wait");
    check(ID3D12CommandQueue_Signal(q2, f, ++value), "Signal (2)");
    check(ID3D12Fence_SetEventOnCompletion(f, value, ev), "SetEventOnCompletion");
    WaitForSingleObject(ev, INFINITE);
    printf("copy: round %d fence %llu\n", round, (unsigned long long)ID3D12Fence_GetCompletedValue(f));
    unsigned *b; D3D12_RANGE all = {0, N}; check(ID3D12Resource_Map(back, 0, &all, (void **)&b), "Map (readback)");
    unsigned wrong = 0, first = ~0u, sum = 0;
    for (unsigned i = 0; i < N / 4; i++) {
      unsigned want = !round ? word(i) : i < 1024 ? word(i) : word(i - 1024);   // round 1 moved the words 4 KiB up over round 0's
      if (b[i] != want) { if (!wrong) first = i; wrong++; }
      sum += b[i];
    }
    ID3D12Resource_Unmap(back, 0, 0);
    if (wrong) printf("copy: round %d: %u of %u words wrong, the first at %u (0x%08x)\n", round, wrong, N / 4, first, b[first]);
    else printf("copy: round %d: %u words as written, sum %08x\n", round, N / 4, sum);
  }
  printf("copy: done\n");
  return 0;
}
