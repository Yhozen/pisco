// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d12/rays.c: ray queries in a compute shader (DXR 1.1's inline raytracing) through Direct3D 12: the scenes and
// the lines of ../vulkan/vkrays.c, which says what is in them, so that both must say the same. A fourth picture is the first
// scene again, its structures compacted into others and the first ones let go, and its instances in a buffer that is the
// GPU's only. The structure of instances is bound by a descriptor in a table, or by its address as a root view (the second
// picture). A device without ray queries: one line says so, and the program ends with exit 0.
// `rays.exe <a part of an adapter's name>` takes that one.
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "rays.h"

#define GW 48
#define GH 24
typedef struct { uint32_t what, triangle, t, place, u, v, origin, any; } Cell;
static void check(HRESULT hr, const char *what) { if (FAILED(hr)) { printf("rays: %s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); } }
static ID3D12Device5 *dev; static ID3D12GraphicsCommandList4 *list; static ID3D12CommandQueue *queue; static ID3D12CommandAllocator *alloc; static ID3D12Fence *fence; static HANDLE done; static UINT64 turn;
static ID3D12Resource *buffer(int heap, UINT64 bytes, int flags, D3D12_RESOURCE_STATES state, void **map) {
  D3D12_HEAP_PROPERTIES h = {heap, 0, 0, 1, 1}; ID3D12Resource *r;
  D3D12_RESOURCE_DESC b = {D3D12_RESOURCE_DIMENSION_BUFFER, 0, bytes, 1, 1, 1, DXGI_FORMAT_UNKNOWN, {1, 0}, D3D12_TEXTURE_LAYOUT_ROW_MAJOR, flags};
  check(ID3D12Device5_CreateCommittedResource(dev, &h, 0, &b, state, 0, &IID_ID3D12Resource, (void **)&r), "CreateCommittedResource");
  if (map) check(ID3D12Resource_Map(r, 0, 0, map), "Map"); return r;
}
static UINT64 at_(ID3D12Resource *r) { return ID3D12Resource_GetGPUVirtualAddress(r); }
static void barrier(ID3D12Resource *r, int from, int to) { // (from and to the same: between two uses of what shaders and builds write)
  D3D12_RESOURCE_BARRIER b; memset(&b, 0, sizeof b);
  if (from == to) { b.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV; b.UAV.pResource = r; } else { b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; b.Transition.pResource = r; b.Transition.StateBefore = from; b.Transition.StateAfter = to; }
  ID3D12GraphicsCommandList4_ResourceBarrier(list, 1, &b);
}
static void run(void) {
  check(ID3D12GraphicsCommandList4_Close(list), "Close"); ID3D12CommandQueue_ExecuteCommandLists(queue, 1, (ID3D12CommandList **)&list);
  check(ID3D12CommandQueue_Signal(queue, fence, ++turn), "Signal"); check(ID3D12Fence_SetEventOnCompletion(fence, turn, done), "SetEventOnCompletion"); WaitForSingleObject(done, INFINITE);
  check(ID3D12Device5_GetDeviceRemovedReason(dev), "the device"); check(ID3D12CommandAllocator_Reset(alloc), "Reset"); check(ID3D12GraphicsCommandList4_Reset(list, alloc, 0), "Reset");
}
// root parameter 0: constants; 1: u0; 2: t0, by its address or in a table
static ID3D12RootSignature *root(int by_table) {
  D3D12_DESCRIPTOR_RANGE range = {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0}; D3D12_ROOT_PARAMETER p[3]; memset(p, 0, sizeof p);
  p[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; p[0].Constants.Num32BitValues = 3; p[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV; p[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
  if (by_table) { p[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; p[2].DescriptorTable.NumDescriptorRanges = 1; p[2].DescriptorTable.pDescriptorRanges = &range; }
  D3D12_ROOT_SIGNATURE_DESC d; memset(&d, 0, sizeof d); d.NumParameters = 3; d.pParameters = p; ID3DBlob *blob, *err; check(D3D12SerializeRootSignature(&d, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err), "D3D12SerializeRootSignature");
  ID3D12RootSignature *r; check(ID3D12Device5_CreateRootSignature(dev, 0, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob), &IID_ID3D12RootSignature, (void **)&r), "CreateRootSignature"); return r;
}
static ID3D12PipelineState *compute(ID3D12RootSignature *r, const void *code, size_t n) {
  D3D12_COMPUTE_PIPELINE_STATE_DESC d; memset(&d, 0, sizeof d); d.pRootSignature = r; d.CS.pShaderBytecode = code; d.CS.BytecodeLength = n;
  ID3D12PipelineState *p; check(ID3D12Device5_CreateComputePipelineState(dev, &d, &IID_ID3D12PipelineState, (void **)&p), "CreateComputePipelineState"); return p;
}

int main(int argc, char **argv) {
  setvbuf(stdout, 0, _IONBF, 0); IUnknown *adapter = 0;
  if (argc > 1) {
    IDXGIFactory4 *f; IDXGIAdapter1 *a; check(CreateDXGIFactory1(&IID_IDXGIFactory4, (void **)&f), "CreateDXGIFactory1");
    for (UINT k = 0; !adapter && IDXGIFactory4_EnumAdapters1(f, k, &a) == S_OK; k++) { DXGI_ADAPTER_DESC1 d; char name[256]; IDXGIAdapter1_GetDesc1(a, &d); WideCharToMultiByte(CP_ACP, 0, d.Description, -1, name, sizeof name, 0, 0); if (strstr(name, argv[1])) adapter = (IUnknown *)a; }
    if (!adapter) { printf("rays: no adapter named %s\n", argv[1]); return 1; }
  }
  HRESULT hr = D3D12CreateDevice(adapter, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device5, (void **)&dev); if (hr == E_NOINTERFACE) { printf("rays: the device has no ray queries\n"); return 0; } check(hr, "D3D12CreateDevice");
  D3D12_FEATURE_DATA_D3D12_OPTIONS5 o5; memset(&o5, 0, sizeof o5); D3D12_FEATURE_DATA_SHADER_MODEL sm = {(D3D_SHADER_MODEL)0x65};
  if (FAILED(ID3D12Device5_CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS5, &o5, sizeof o5)) || (int)o5.RaytracingTier < 11 || FAILED(ID3D12Device5_CheckFeatureSupport(dev, D3D12_FEATURE_SHADER_MODEL, &sm, sizeof sm)) || (int)sm.HighestShaderModel < 0x65) { printf("rays: the device has no ray queries\n"); return 0; }
  D3D12_COMMAND_QUEUE_DESC qd = {D3D12_COMMAND_LIST_TYPE_DIRECT, 0, 0, 0}; check(ID3D12Device5_CreateCommandQueue(dev, &qd, &IID_ID3D12CommandQueue, (void **)&queue), "CreateCommandQueue");
  check(ID3D12Device5_CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void **)&alloc), "CreateCommandAllocator");
  check(ID3D12Device5_CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc, 0, &IID_ID3D12GraphicsCommandList4, (void **)&list), "CreateCommandList");
  check(ID3D12Device5_CreateFence(dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&fence), "CreateFence"); done = CreateEventA(0, 0, 0, 0);
  ID3D12RootSignature *roots[2] = {root(0), root(1)}; ID3D12PipelineState *skin = compute(roots[0], skin_code, sizeof skin_code), *rays[2] = {compute(roots[0], rays_code, sizeof rays_code), compute(roots[1], rays_code, sizeof rays_code)};

  // the geometry, as vkrays.c has it
  enum { UPLOAD = D3D12_HEAP_TYPE_UPLOAD, GPU = D3D12_HEAP_TYPE_DEFAULT, READ = D3D12_RESOURCE_STATE_GENERIC_READ, UAV = D3D12_RESOURCE_STATE_UNORDERED_ACCESS, INPUT = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, STRUCTURE = D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE, WRITTEN = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS };
  unsigned char *index_map, *turn_map, *instance_map; float *f; ID3D12Resource *square = buffer(UPLOAD, 28 * 5, 0, READ, (void **)&f), *index = buffer(UPLOAD, 64, 0, READ, (void **)&index_map), *turned = buffer(UPLOAD, 96, 0, READ, (void **)&turn_map);
  for (int i = 0; i < 35; i++) f[i] = 1000;
  const float corner[4][3] = {{0, 0, 0}, {8, 0, 0}, {8, 8, 0}, {0, 8, 0}}; for (int i = 0; i < 4; i++) memcpy(f + 7 * (i + 1), corner[i], 12);
  const uint32_t two[6] = {0, 1, 2, 0, 2, 3}; memcpy(index_map + 8, two, 24); const uint16_t half[6] = {0, 1, 2, 0, 2, 3}; memcpy(index_map + 38, half, 12);
  ID3D12Resource *strip = buffer(UPLOAD, 12 * 24, 0, READ, (void **)&f); for (int i = 0; i < 8; i++) { const float t[9] = {4.f * i, 0, 0, 4.f * i + 3, 0, 0, 4.f * i, 6, 0}; memcpy(f + 9 * i, t, 36); }
  const float move[12] = {1, 0, 0, 0, 0, 1, 0, 1, 0, 0, 1, 2}; memcpy(turn_map + 48, move, 48);
  ID3D12Resource *moved = buffer(GPU, 256 + 48, WRITTEN, UAV, 0), *instances = buffer(UPLOAD, 1024, 0, READ, (void **)&instance_map);

  enum { SQUARE, STRIP, MOVED, SCENE, N };
  D3D12_RAYTRACING_GEOMETRY_DESC g[3]; D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC b[N]; ID3D12Resource *as[N], *scratch[N], *small[3] = {0}; UINT64 most[N]; memset(g, 0, sizeof g); memset(b, 0, sizeof b);
  for (int k = 0; k < 3; k++) { g[k].Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES; g[k].Flags = k == STRIP ? 0 : D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE; g[k].Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT; g[k].Triangles.VertexBuffer.StrideInBytes = 12; g[k].Triangles.VertexCount = 4; g[k].Triangles.IndexCount = 6; }
  g[SQUARE].Triangles.VertexBuffer.StartAddress = at_(square) + 28; g[SQUARE].Triangles.VertexBuffer.StrideInBytes = 28; g[SQUARE].Triangles.IndexFormat = DXGI_FORMAT_R32_UINT; g[SQUARE].Triangles.IndexBuffer = at_(index) + 8;
  g[STRIP].Triangles.VertexBuffer.StartAddress = at_(strip); g[STRIP].Triangles.VertexCount = 24; g[STRIP].Triangles.IndexCount = 0; g[STRIP].Triangles.Transform3x4 = at_(turned) + 48;
  g[MOVED].Triangles.VertexBuffer.StartAddress = at_(moved) + 256; g[MOVED].Triangles.IndexFormat = DXGI_FORMAT_R16_UINT; g[MOVED].Triangles.IndexBuffer = at_(index) + 38;
  for (int k = 0; k < N; k++) {
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS *in = &b[k].Inputs; in->Type = k == SCENE ? D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL : D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
    in->Flags = k == MOVED ? D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD | D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE : D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
    if (k < MOVED) in->Flags |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_COMPACTION;
    in->NumDescs = k == SCENE ? 5 : 1; if (k == SCENE) in->InstanceDescs = at_(instances) + 128; else in->pGeometryDescs = &g[k];
    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO pi; ID3D12Device5_GetRaytracingAccelerationStructurePrebuildInfo(dev, in, &pi); if (!pi.ResultDataMaxSizeInBytes) { printf("rays: no size for a structure\n"); return 1; } most[k] = pi.ResultDataMaxSizeInBytes;
    as[k] = buffer(GPU, pi.ResultDataMaxSizeInBytes, WRITTEN, STRUCTURE, 0); UINT64 need = pi.ScratchDataSizeInBytes > pi.UpdateScratchDataSizeInBytes ? pi.ScratchDataSizeInBytes : pi.UpdateScratchDataSizeInBytes;
    scratch[k] = buffer(GPU, need ? need : 256, WRITTEN, UAV, 0); b[k].DestAccelerationStructureData = at_(as[k]); b[k].ScratchAccelerationStructureData = at_(scratch[k]);
  }
  D3D12_RAYTRACING_INSTANCE_DESC *in5 = (D3D12_RAYTRACING_INSTANCE_DESC *)(instance_map + 128);
  const float place[5][12] = {{1, 0, 0, 2, 0, 1, 0, 2, 0, 0, 1, 5}, {0, -1.5f, 0, 26, 1.5f, 0, 0, 1, 0, 0, 1, 6}, {1, 0, 0, 7, 0, 1, 0, 5, 0, 0, 1, 1}, {1, 0, 0, 1, 0, 1, 0, 14, 0, 0, 1, 0}, {1.5f, 0, 0, 33, 0, 1.25f, 0, 2, .5f, 0, 1, 3}};
  const int which[5] = {SQUARE, SQUARE, MOVED, STRIP, SQUARE}; const uint32_t mask[5] = {1, 2, 0xFF, 1, 1};
  for (int k = 0; k < 5; k++) { memcpy(in5[k].Transform, place[k], 48); in5[k].InstanceID = k + 1; in5[k].InstanceMask = mask[k]; in5[k].InstanceContributionToHitGroupIndex = 0; in5[k].Flags = D3D12_RAYTRACING_INSTANCE_FLAG_TRIANGLE_CULL_DISABLE; in5[k].AccelerationStructure = at_(as[which[k]]); }
  UINT64 *by = (UINT64 *)instance_map; for (int k = 0; k < 5; k++) by[k] = at_(instances) + 128 + sizeof *in5 * (4 - k);

  const UINT64 bytes = sizeof(Cell) * GW * GH; Cell *back_map; UINT64 *size_map; ID3D12Resource *out = buffer(GPU, bytes, WRITTEN, UAV, 0), *back = buffer(D3D12_HEAP_TYPE_READBACK, bytes, 0, D3D12_RESOURCE_STATE_COPY_DEST, (void **)&back_map);
  ID3D12Resource *sizes = buffer(GPU, 64, WRITTEN, UAV, 0), *sizes_back = buffer(D3D12_HEAP_TYPE_READBACK, 64, 0, D3D12_RESOURCE_STATE_COPY_DEST, (void **)&size_map), *own = buffer(GPU, 5 * sizeof *in5, 0, D3D12_RESOURCE_STATE_COPY_DEST, 0);
  D3D12_DESCRIPTOR_HEAP_DESC hd = {D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0}; ID3D12DescriptorHeap *heap; check(ID3D12Device5_CreateDescriptorHeap(dev, &hd, &IID_ID3D12DescriptorHeap, (void **)&heap), "CreateDescriptorHeap");
  typedef void (STDMETHODCALLTYPE *Cpu)(ID3D12DescriptorHeap *, D3D12_CPU_DESCRIPTOR_HANDLE *); typedef void (STDMETHODCALLTYPE *Gpu)(ID3D12DescriptorHeap *, D3D12_GPU_DESCRIPTOR_HANDLE *);   // (a struct returned by its address, which C's headers do not say)
  D3D12_CPU_DESCRIPTOR_HANDLE view; D3D12_GPU_DESCRIPTOR_HANDLE table; ((Cpu)(void *)heap->lpVtbl->GetCPUDescriptorHandleForHeapStart)(heap, &view); ((Gpu)(void *)heap->lpVtbl->GetGPUDescriptorHandleForHeapStart)(heap, &table);
  D3D12_SHADER_RESOURCE_VIEW_DESC vd; memset(&vd, 0, sizeof vd); vd.ViewDimension = D3D12_SRV_DIMENSION_RAYTRACING_ACCELERATION_STRUCTURE; vd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; vd.RaytracingAccelerationStructure.Location = at_(as[SCENE]); ID3D12Device5_CreateShaderResourceView(dev, 0, &vd, view);

  static const char *const title[4] = {"the scene", "the third moved, rays with mask 1, instances by address", "a scene of nothing", "the scene through compacted structures, its instances in the GPU's memory"};
  static Cell seen[4][GW * GH];
  for (int round = 0; round < 4; round++) {
    if (round != 2) { // the third structure's vertices, written by a shader: 0, 7 and again 0 farther away
      if (round) barrier(moved, INPUT, UAV);
      const float raise = round == 1 ? 7 : 0; uint32_t c[2] = {0, 4}; memcpy(c, &raise, 4); ID3D12GraphicsCommandList4_SetComputeRootSignature(list, roots[0]); ID3D12GraphicsCommandList4_SetPipelineState(list, skin); ID3D12GraphicsCommandList4_SetComputeRoot32BitConstants(list, 0, 2, c, 0);
      ID3D12GraphicsCommandList4_SetComputeRootUnorderedAccessView(list, 1, at_(moved)); ID3D12GraphicsCommandList4_SetComputeRootShaderResourceView(list, 2, at_(square)); ID3D12GraphicsCommandList4_Dispatch(list, 1, 1, 1); barrier(moved, UAV, INPUT);
      if (round) { b[MOVED].Inputs.Flags |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE; b[MOVED].SourceAccelerationStructureData = b[MOVED].DestAccelerationStructureData; }
      D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_DESC pd = {at_(sizes), D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_COMPACTED_SIZE};
      for (int k = round ? MOVED : 0; k < SCENE; k++) ID3D12GraphicsCommandList4_BuildRaytracingAccelerationStructure(list, &b[k], !round && k == SQUARE, &pd);   // (the first's size asked for with its build)
      if (!round) {
        barrier(as[STRIP], 0, 0); pd.DestBuffer += 8; UINT64 of = at_(as[STRIP]); ID3D12GraphicsCommandList4_EmitRaytracingAccelerationStructurePostbuildInfo(list, &pd, 1, &of);   // (the second's by itself)
        barrier(sizes, UAV, D3D12_RESOURCE_STATE_COPY_SOURCE); ID3D12GraphicsCommandList4_CopyBufferRegion(list, sizes_back, 0, sizes, 0, 16);
      }
      for (int k = 0; k < 3; k++) if (as[k]) barrier(as[k], 0, 0);
    }
    b[SCENE].Inputs.NumDescs = round == 2 ? 0 : 5; b[SCENE].Inputs.DescsLayout = round == 1 ? D3D12_ELEMENTS_LAYOUT_ARRAY_OF_POINTERS : D3D12_ELEMENTS_LAYOUT_ARRAY; b[SCENE].Inputs.InstanceDescs = at_(instances) + (round == 1 ? 0 : 128);
    if (round == 3) { // the two that do not move: the smaller ones' addresses, in instances that are copied to the GPU's memory
      for (int k = 0; k < 5; k++) if (which[k] != MOVED) in5[k].AccelerationStructure = at_(small[which[k]]);
      ID3D12GraphicsCommandList4_CopyBufferRegion(list, own, 0, instances, 128, 5 * sizeof *in5); barrier(own, D3D12_RESOURCE_STATE_COPY_DEST, INPUT); b[SCENE].Inputs.InstanceDescs = at_(own);
    }
    ID3D12GraphicsCommandList4_BuildRaytracingAccelerationStructure(list, &b[SCENE], 0, 0); barrier(as[SCENE], 0, 0);
    const int by_table = round != 1; const uint32_t grid[3] = {GW, GH, round == 1 ? 1 : 0xFF};
    ID3D12GraphicsCommandList4_SetComputeRootSignature(list, roots[by_table]); ID3D12GraphicsCommandList4_SetPipelineState(list, rays[by_table]); ID3D12GraphicsCommandList4_SetComputeRoot32BitConstants(list, 0, 3, grid, 0); ID3D12GraphicsCommandList4_SetComputeRootUnorderedAccessView(list, 1, at_(out));
    if (by_table) { ID3D12GraphicsCommandList4_SetDescriptorHeaps(list, 1, &heap); ID3D12GraphicsCommandList4_SetComputeRootDescriptorTable(list, 2, table); } else ID3D12GraphicsCommandList4_SetComputeRootShaderResourceView(list, 2, at_(as[SCENE]));
    ID3D12GraphicsCommandList4_Dispatch(list, GW / 8, GH / 8, 1);
    barrier(out, UAV, D3D12_RESOURCE_STATE_COPY_SOURCE); ID3D12GraphicsCommandList4_CopyBufferRegion(list, back, 0, out, 0, bytes); barrier(out, D3D12_RESOURCE_STATE_COPY_SOURCE, UAV); run(); memcpy(seen[round], back_map, bytes);
    printf("rays: gpu rays: %s\n", title[round]);
    if (round < 3) for (int y = 0; y < GH; y++) {
      char row[GW + 1]; for (int x = 0; x < GW; x++) { const Cell *c = &seen[round][y * GW + x]; uint32_t k = c->what & 0xFFFF; row[x] = !k ? (c->any & 1 ? '+' : '.') : k > 5 ? '?' : k == 4 ? (char)((c->any & 1 ? 'P' : 'p') + (c->triangle & 7)) : (char)((c->any & 1 ? 'A' : 'a') + k - 1); }
      row[GW] = 0; printf("rays: gpu %s\n", row);
    }
    uint32_t met[4] = {0}, other = 0; for (int k = 0; k < 4 * GW * GH; k++) met[k & 3] += seen[round][k >> 2].any >> (k & 3) & 1;
    printf("rays: gpu rays started one after another in one query: %u, %u, %u and %u met a triangle\n", met[0], met[1], met[2], met[3]);
    if (round == 3) { for (int k = 0; k < GW * GH; k++) other += memcmp(&seen[0][k], &seen[3][k], sizeof(Cell)) != 0; printf("rays: gpu %u of %u rays say something else than in the first picture\n", other, GW * GH); }
    if (!round) { // two compacted, once their sizes are known, and the ones they were made from let go
      for (int k = 0; k < 2; k++) {
        printf("rays: gpu the %s's compacted size is %s\n", k ? "strip" : "square", size_map[k] > 0 && size_map[k] <= most[k] ? "no more than what was asked for" : "wrong");
        small[k] = buffer(GPU, size_map[k] ? size_map[k] : 256, WRITTEN, STRUCTURE, 0); ID3D12GraphicsCommandList4_CopyRaytracingAccelerationStructure(list, at_(small[k]), at_(as[k]), D3D12_RAYTRACING_ACCELERATION_STRUCTURE_COPY_MODE_COMPACT);
      }
      run();
    }
    if (round == 1) for (int k = 0; k < 2; k++) { ID3D12Resource_Release(as[k]); as[k] = 0; }
  }
  const int at[7][3] = {{0, 4, 4}, {0, 16, 6}, {0, 10, 9}, {0, 2, 16}, {0, 40, 8}, {1, 10, 9}, {1, 14, 12}};
  for (int k = 0; k < 7; k++) {
    const Cell *c = &seen[at[k][0]][at[k][2] * GW + at[k][1]];
    printf("rays: gpu ray %d (%d,%d): custom %u instance %u %s triangle %u of geometry %u, t %.2f, at x %.2f, barycentrics %.2f %.2f, one step from its origin %.0f\n", at[k][0], at[k][1], at[k][2], c->what & 0xFFFF, c->what >> 16 & 0xFF,
           c->what >> 24 & 1 ? "front" : "back", c->triangle & 0xFFFF, c->triangle >> 16, (int32_t)c->t / 256.0, (int32_t)c->place / 256.0, (int32_t)c->u / 256.0, (int32_t)c->v / 256.0, (int32_t)c->origin / 256.0);
  }
  printf("rays: done\n");
  return 0;
}
