// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d12/pipeline.c: a raytracing pipeline through Direct3D 12 (DXR 1.0): a state object, its shaders' identifiers in shader
// tables, and DispatchRays. pipeline.hlsl has the shaders. The scene is seen from the front, a ray a letter: squares of two
// hit groups chosen by the instance, a square that lets the ray through its upper half, and a strip of triangles of which every other is not
// there (any-hit shaders); behind each square of the second group a second ray looks on (a hit shader that traces). Two kinds
// of ray have hit groups and miss shaders of their own, by the numbers TraceRay is given. The tables' arguments are a local root
// signature's: a table of descriptors and a constant. The strip's 16-bit indices are copied to a place that is no word's, and
// what is around them has to stay. A device without ray tracing: one line says so, and the program ends with exit 0.
// `pipeline.exe <a part of an adapter's name>` takes that one.
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "pipeline.h"

#define GW 45
#define GH 22
typedef struct { uint32_t what, triangle, t, place, u, v, seen, lit; } Cell;
static void check(HRESULT hr, const char *what) { if (FAILED(hr)) { printf("pipeline: %s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); } }
static ID3D12Device5 *dev; static ID3D12GraphicsCommandList4 *list;
static ID3D12Resource *buffer(int heap, UINT64 bytes, int flags, D3D12_RESOURCE_STATES state, void **map) {
  D3D12_HEAP_PROPERTIES h = {heap, 0, 0, 1, 1}; ID3D12Resource *r;
  D3D12_RESOURCE_DESC b = {D3D12_RESOURCE_DIMENSION_BUFFER, 0, bytes, 1, 1, 1, DXGI_FORMAT_UNKNOWN, {1, 0}, D3D12_TEXTURE_LAYOUT_ROW_MAJOR, flags};
  check(ID3D12Device5_CreateCommittedResource(dev, &h, 0, &b, state, 0, &IID_ID3D12Resource, (void **)&r), "CreateCommittedResource");
  if (map) check(ID3D12Resource_Map(r, 0, 0, map), "Map"); return r;
}
static UINT64 at_(ID3D12Resource *r) { return ID3D12Resource_GetGPUVirtualAddress(r); }
static void barrier(ID3D12Resource *r, int from, int to) {
  D3D12_RESOURCE_BARRIER b; memset(&b, 0, sizeof b);
  if (from == to) { b.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV; b.UAV.pResource = r; } else { b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; b.Transition.pResource = r; b.Transition.StateBefore = from; b.Transition.StateAfter = to; }
  ID3D12GraphicsCommandList4_ResourceBarrier(list, 1, &b);
}
static ID3D12RootSignature *root(const D3D12_ROOT_PARAMETER *p, UINT n, int flags) {
  D3D12_ROOT_SIGNATURE_DESC d; memset(&d, 0, sizeof d); d.NumParameters = n; d.pParameters = p; d.Flags = flags; ID3DBlob *blob, *err; check(D3D12SerializeRootSignature(&d, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err), "D3D12SerializeRootSignature");
  ID3D12RootSignature *r; check(ID3D12Device5_CreateRootSignature(dev, 0, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob), &IID_ID3D12RootSignature, (void **)&r), "CreateRootSignature"); return r;
}

int main(int argc, char **argv) {
  setvbuf(stdout, 0, _IONBF, 0); IUnknown *adapter = 0;
  if (argc > 1) {
    IDXGIFactory4 *f; IDXGIAdapter1 *a; check(CreateDXGIFactory1(&IID_IDXGIFactory4, (void **)&f), "CreateDXGIFactory1");
    for (UINT k = 0; !adapter && IDXGIFactory4_EnumAdapters1(f, k, &a) == S_OK; k++) { DXGI_ADAPTER_DESC1 d; char name[256]; IDXGIAdapter1_GetDesc1(a, &d); WideCharToMultiByte(CP_ACP, 0, d.Description, -1, name, sizeof name, 0, 0); if (strstr(name, argv[1])) adapter = (IUnknown *)a; }
    if (!adapter) { printf("pipeline: no adapter named %s\n", argv[1]); return 1; }
  }
  HRESULT hr = D3D12CreateDevice(adapter, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device5, (void **)&dev); if (hr == E_NOINTERFACE) { printf("pipeline: the device has no ray tracing\n"); return 0; } check(hr, "D3D12CreateDevice");
  D3D12_FEATURE_DATA_D3D12_OPTIONS5 o5; memset(&o5, 0, sizeof o5);
  if (FAILED(ID3D12Device5_CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS5, &o5, sizeof o5)) || (int)o5.RaytracingTier < 10) { printf("pipeline: the device has no ray tracing\n"); return 0; }
  ID3D12CommandQueue *queue; ID3D12CommandAllocator *alloc; ID3D12Fence *fence; HANDLE done = CreateEventA(0, 0, 0, 0);
  D3D12_COMMAND_QUEUE_DESC qd = {D3D12_COMMAND_LIST_TYPE_DIRECT, 0, 0, 0}; check(ID3D12Device5_CreateCommandQueue(dev, &qd, &IID_ID3D12CommandQueue, (void **)&queue), "CreateCommandQueue");
  check(ID3D12Device5_CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void **)&alloc), "CreateCommandAllocator");
  check(ID3D12Device5_CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc, 0, &IID_ID3D12GraphicsCommandList4, (void **)&list), "CreateCommandList");
  check(ID3D12Device5_CreateFence(dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&fence), "CreateFence");

  // the pipeline. Global: two constants. Local: a constant, and a table of the structure and the cells
  D3D12_ROOT_PARAMETER gp[1], lp[2]; memset(gp, 0, sizeof gp); memset(lp, 0, sizeof lp); gp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; gp[0].Constants.Num32BitValues = 2;
  D3D12_DESCRIPTOR_RANGE range[2] = {{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0}, {D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0, 1}};
  lp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; lp[0].Constants.Num32BitValues = 1; lp[0].Constants.ShaderRegister = 1; lp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; lp[1].DescriptorTable.NumDescriptorRanges = 2; lp[1].DescriptorTable.pDescriptorRanges = range;
  ID3D12RootSignature *global = root(gp, 1, 0), *local = root(lp, 2, D3D12_ROOT_SIGNATURE_FLAG_LOCAL_ROOT_SIGNATURE);
  static const WCHAR *const shaders[] = {L"begin", L"nothing", L"elsewhere", L"lit", L"plain", L"through", L"odd", L"lower", L"shade"};
  enum { SHADERS = sizeof shaders / sizeof *shaders }; D3D12_EXPORT_DESC ex[SHADERS]; memset(ex, 0, sizeof ex); for (int k = 0; k < SHADERS; k++) ex[k].Name = shaders[k];
  ex[2].Name = L"other"; ex[2].ExportToRename = L"elsewhere";   // (a shader under another name)
  D3D12_DXIL_LIBRARY_DESC lib = {{pipeline_code, sizeof pipeline_code}, SHADERS, ex};
  D3D12_HIT_GROUP_DESC hg[4] = {{L"Plain", D3D12_HIT_GROUP_TYPE_TRIANGLES, 0, L"plain", 0}, {L"Strip", D3D12_HIT_GROUP_TYPE_TRIANGLES, L"odd", L"plain", 0}, {L"Through", D3D12_HIT_GROUP_TYPE_TRIANGLES, L"lower", L"through", 0}, {L"Shade", D3D12_HIT_GROUP_TYPE_TRIANGLES, L"shade", 0, 0}};
  D3D12_RAYTRACING_SHADER_CONFIG sc = {28, 8}; D3D12_RAYTRACING_PIPELINE_CONFIG pc = {2}; D3D12_GLOBAL_ROOT_SIGNATURE gr = {global}; D3D12_LOCAL_ROOT_SIGNATURE lr = {local};
  static const WCHAR *const all[] = {L"begin", L"nothing", L"other", L"lit", L"Plain", L"Strip", L"Through", L"Shade"};
  D3D12_STATE_SUBOBJECT so[10] = {{D3D12_STATE_SUBOBJECT_TYPE_LOCAL_ROOT_SIGNATURE, &lr}, {0, 0}, {D3D12_STATE_SUBOBJECT_TYPE_DXIL_LIBRARY, &lib}, {D3D12_STATE_SUBOBJECT_TYPE_HIT_GROUP, &hg[0]}, {D3D12_STATE_SUBOBJECT_TYPE_HIT_GROUP, &hg[1]}, {D3D12_STATE_SUBOBJECT_TYPE_HIT_GROUP, &hg[2]}, {D3D12_STATE_SUBOBJECT_TYPE_HIT_GROUP, &hg[3]},
    {D3D12_STATE_SUBOBJECT_TYPE_RAYTRACING_SHADER_CONFIG, &sc}, {D3D12_STATE_SUBOBJECT_TYPE_RAYTRACING_PIPELINE_CONFIG, &pc}, {D3D12_STATE_SUBOBJECT_TYPE_GLOBAL_ROOT_SIGNATURE, &gr}};
  D3D12_SUBOBJECT_TO_EXPORTS_ASSOCIATION as_ = {&so[0], 8, (LPCWSTR *)all}; so[1].Type = D3D12_STATE_SUBOBJECT_TYPE_SUBOBJECT_TO_EXPORTS_ASSOCIATION; so[1].pDesc = &as_;
  D3D12_STATE_OBJECT_DESC sd = {D3D12_STATE_OBJECT_TYPE_RAYTRACING_PIPELINE, 10, so}; ID3D12StateObject *state; ID3D12StateObjectProperties *props; IUnknown *one = 0, *two = 0;
  check(ID3D12Device5_CreateStateObject(dev, &sd, &IID_ID3D12StateObject, (void **)&state), "CreateStateObject"); check(ID3D12StateObject_QueryInterface(state, &IID_ID3D12StateObjectProperties, (void **)&props), "ID3D12StateObjectProperties");
  ID3D12StateObject_QueryInterface(state, &IID_IUnknown, (void **)&one); ID3D12StateObjectProperties_QueryInterface(props, &IID_IUnknown, (void **)&two);
  printf("pipeline: its properties are %s object\n", one && one == two ? "the same" : "another");
  // the tables. A record: 32 bytes of a shader's identifier, a constant at 32, the descriptor table at 40
  enum { RECORD = 64 }; unsigned char *t_map; ID3D12Resource *tables = buffer(D3D12_HEAP_TYPE_UPLOAD, 1024, 0, D3D12_RESOURCE_STATE_GENERIC_READ, (void **)&t_map);
  D3D12_DESCRIPTOR_HEAP_DESC hd = {D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 2, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0}; ID3D12DescriptorHeap *heap; check(ID3D12Device5_CreateDescriptorHeap(dev, &hd, &IID_ID3D12DescriptorHeap, (void **)&heap), "CreateDescriptorHeap");
  typedef void (STDMETHODCALLTYPE *Cpu)(ID3D12DescriptorHeap *, D3D12_CPU_DESCRIPTOR_HANDLE *); typedef void (STDMETHODCALLTYPE *Gpu)(ID3D12DescriptorHeap *, D3D12_GPU_DESCRIPTOR_HANDLE *);   // (a struct returned by its address, which C's headers do not say)
  D3D12_CPU_DESCRIPTOR_HANDLE view; D3D12_GPU_DESCRIPTOR_HANDLE table; ((Cpu)(void *)heap->lpVtbl->GetCPUDescriptorHandleForHeapStart)(heap, &view); ((Gpu)(void *)heap->lpVtbl->GetGPUDescriptorHandleForHeapStart)(heap, &table);
  // miss: 0 nothing, 1 other, 2 lit. hits, two a kind of thing (one for each kind of ray): plain, shade; strip, shade; through, shade
  static const struct { int at; const WCHAR *name; } records[] = {{0, L"begin"}, {4, L"nothing"}, {5, L"other"}, {6, L"lit"}, {8, L"Plain"}, {9, L"Shade"}, {10, L"Strip"}, {11, L"Shade"}, {12, L"Through"}, {13, L"Shade"}};
  int none = 0; for (unsigned k = 0; k < sizeof records / sizeof *records; k++) { const void *id = ID3D12StateObjectProperties_GetShaderIdentifier(props, records[k].name); unsigned char *to = t_map + RECORD * records[k].at; const float reach = 100; if (!id) { none++; continue; } memcpy(to, id, 32); memcpy(to + 32, &reach, 4); memcpy(to + 40, &table, 8); }
  printf("pipeline: %d of its names have no identifier, an unknown one has %s, \"elsewhere\" has %s\n", none, ID3D12StateObjectProperties_GetShaderIdentifier(props, L"unknown") ? "one" : "none", ID3D12StateObjectProperties_GetShaderIdentifier(props, L"elsewhere") ? "one" : "none");
  printf("pipeline: Plain and Strip are %s\n", memcmp(t_map + RECORD * 8, t_map + RECORD * 10, 32) ? "two" : "one");

  enum { UPLOAD = D3D12_HEAP_TYPE_UPLOAD, GPU = D3D12_HEAP_TYPE_DEFAULT, READ = D3D12_RESOURCE_STATE_GENERIC_READ, UAV = D3D12_RESOURCE_STATE_UNORDERED_ACCESS, STRUCTURE = D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE, WRITTEN = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, COPY = D3D12_RESOURCE_STATE_COPY_DEST, INPUT = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE };
  // a square of 8 by 8; a strip of 8 triangles whose corners are its indices', copied from byte 2 of one buffer to byte 14 of another, over 0xEE
  float *f; uint16_t *x; ID3D12Resource *points = buffer(UPLOAD, 12 * 40, 0, READ, (void **)&f), *from = buffer(UPLOAD, 256, 0, READ, (void **)&x), *index = buffer(GPU, 256, 0, COPY, 0);
  const float corner[4][3] = {{0, 0, 0}, {8, 0, 0}, {8, 8, 0}, {0, 8, 0}}; memcpy(f, corner, sizeof corner);
  for (int i = 0; i < 8; i++) { const float t[9] = {4.f * i, 0, 0, 4.f * i + 3, 0, 0, 4.f * i, 6, 0}; memcpy(f + 12 + 9 * i, t, 36); }
  memset(x, 0xEE, 128); for (int i = 0; i < 24; i++) x[1 + i] = (uint16_t)(23 - i); const uint16_t two6[6] = {0, 1, 2, 0, 2, 3}; memcpy((char *)x + 128, two6, 12);
  ID3D12GraphicsCommandList4_CopyBufferRegion(list, index, 0, from, 64, 64); ID3D12GraphicsCommandList4_CopyBufferRegion(list, index, 14, from, 2, 47); ID3D12GraphicsCommandList4_CopyBufferRegion(list, index, 61, from, 49, 1); ID3D12GraphicsCommandList4_CopyBufferRegion(list, index, 128, from, 128, 12);
  barrier(index, COPY, INPUT | D3D12_RESOURCE_STATE_COPY_SOURCE);
  enum { SQUARE, STRIP, SEEN, SCENE, N };
  D3D12_RAYTRACING_GEOMETRY_DESC g[3]; D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC b[N]; ID3D12Resource *as[N]; memset(g, 0, sizeof g); memset(b, 0, sizeof b); void *im; ID3D12Resource *instances = buffer(UPLOAD, 1024, 0, READ, &im);
  for (int k = 0; k < 3; k++) { g[k].Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES; g[k].Flags = k == SQUARE ? D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE : 0; D3D12_RAYTRACING_GEOMETRY_TRIANGLES_DESC *t = &g[k].Triangles; t->VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT; t->VertexBuffer.StrideInBytes = 12; t->VertexBuffer.StartAddress = at_(points) + (k == STRIP ? 48 : 0); t->VertexCount = k == STRIP ? 24 : 4; t->IndexFormat = DXGI_FORMAT_R16_UINT; t->IndexCount = k == STRIP ? 24 : 6; t->IndexBuffer = at_(index) + (k == STRIP ? 14 : 128); }
  for (int k = 0; k < N; k++) {
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS *in = &b[k].Inputs; in->Type = k == SCENE ? D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL : D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL; in->Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
    in->NumDescs = k == SCENE ? 6 : 1; if (k == SCENE) in->InstanceDescs = at_(instances); else in->pGeometryDescs = &g[k];
    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO pi; ID3D12Device5_GetRaytracingAccelerationStructurePrebuildInfo(dev, in, &pi); as[k] = buffer(GPU, pi.ResultDataMaxSizeInBytes, WRITTEN, STRUCTURE, 0);
    b[k].DestAccelerationStructureData = at_(as[k]); b[k].ScratchAccelerationStructureData = at_(buffer(GPU, pi.ScratchDataSizeInBytes ? pi.ScratchDataSizeInBytes : 256, WRITTEN, UAV, 0));
  }
  static const struct { int of, mask, hit; float place[12]; } inst[6] = {{SQUARE, 1, 0, {1, 0, 0, 2, 0, 1, 0, 1, 0, 0, 1, 5}}, {SEEN, 2, 4, {1, 0, 0, 12, 0, 1, 0, 1, 0, 0, 1, 6}}, {SQUARE, 0xFF, 0, {.5f, 0, 0, 14, 0, .5f, 0, 2, 0, 0, 1, 9}}, {STRIP, 1, 2, {1, 0, 0, 1, 0, 1, 0, 12, 0, 0, 1, 0}}, {SEEN, 1, 4, {1.5f, 0, 0, 24, 0, 1.25f, 0, 1, .5f, 0, 1, 3}}, {SQUARE, 1, 0, {.75f, 0, 0, 36, 0, 1, 0, 4, 0, 0, 1, 20}}};
  for (int k = 0; k < 6; k++) { D3D12_RAYTRACING_INSTANCE_DESC *i = (D3D12_RAYTRACING_INSTANCE_DESC *)im + k; memcpy(i->Transform, inst[k].place, 48); i->InstanceID = k + 1; i->InstanceMask = inst[k].mask; i->InstanceContributionToHitGroupIndex = inst[k].hit; i->Flags = D3D12_RAYTRACING_INSTANCE_FLAG_TRIANGLE_CULL_DISABLE; i->AccelerationStructure = at_(as[inst[k].of]); }
  for (int k = 0; k < SCENE; k++) { ID3D12GraphicsCommandList4_BuildRaytracingAccelerationStructure(list, &b[k], 0, 0); barrier(as[k], 0, 0); } ID3D12GraphicsCommandList4_BuildRaytracingAccelerationStructure(list, &b[SCENE], 0, 0); barrier(as[SCENE], 0, 0);

  const UINT64 bytes = sizeof(Cell) * GW * GH; ID3D12Resource *out = buffer(GPU, bytes, WRITTEN, UAV, 0), *back[2]; Cell *seen[2]; unsigned char *ib; ID3D12Resource *iback = buffer(D3D12_HEAP_TYPE_READBACK, 256, 0, COPY, (void **)&ib); for (int k = 0; k < 2; k++) back[k] = buffer(D3D12_HEAP_TYPE_READBACK, bytes, 0, COPY, (void **)&seen[k]);
  D3D12_SHADER_RESOURCE_VIEW_DESC vd; memset(&vd, 0, sizeof vd); vd.ViewDimension = D3D12_SRV_DIMENSION_RAYTRACING_ACCELERATION_STRUCTURE; vd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; vd.RaytracingAccelerationStructure.Location = at_(as[SCENE]); ID3D12Device5_CreateShaderResourceView(dev, 0, &vd, view);
  D3D12_UNORDERED_ACCESS_VIEW_DESC ud; memset(&ud, 0, sizeof ud); ud.ViewDimension = D3D12_UAV_DIMENSION_BUFFER; ud.Buffer.NumElements = GW * GH; ud.Buffer.StructureByteStride = sizeof(Cell); view.ptr += ID3D12Device5_GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV); ID3D12Device5_CreateUnorderedAccessView(dev, out, 0, &ud, view);
  ID3D12GraphicsCommandList4_CopyBufferRegion(list, iback, 0, index, 0, 256);
  for (int k = 0; k < 2; k++) { // all of it; then what has mask 1, with the second miss shader
    const uint32_t c[2] = {k ? 1 : 0xFF, k}; D3D12_DISPATCH_RAYS_DESC r; memset(&r, 0, sizeof r); r.RayGenerationShaderRecord.StartAddress = at_(tables); r.RayGenerationShaderRecord.SizeInBytes = RECORD;
    r.MissShaderTable.StartAddress = at_(tables) + 4 * RECORD; r.MissShaderTable.SizeInBytes = 3 * RECORD; r.MissShaderTable.StrideInBytes = RECORD; r.HitGroupTable.StartAddress = at_(tables) + 8 * RECORD; r.HitGroupTable.SizeInBytes = 6 * RECORD; r.HitGroupTable.StrideInBytes = RECORD; r.Width = GW; r.Height = GH; r.Depth = 1;
    ID3D12GraphicsCommandList4_SetDescriptorHeaps(list, 1, &heap); ID3D12GraphicsCommandList4_SetComputeRootSignature(list, global); ID3D12GraphicsCommandList4_SetComputeRoot32BitConstants(list, 0, 2, c, 0); ID3D12GraphicsCommandList4_SetPipelineState1(list, state); ID3D12GraphicsCommandList4_DispatchRays(list, &r);
    barrier(out, UAV, D3D12_RESOURCE_STATE_COPY_SOURCE); ID3D12GraphicsCommandList4_CopyBufferRegion(list, back[k], 0, out, 0, bytes); barrier(out, D3D12_RESOURCE_STATE_COPY_SOURCE, UAV);
  }
  check(ID3D12GraphicsCommandList4_Close(list), "Close"); ID3D12CommandQueue_ExecuteCommandLists(queue, 1, (ID3D12CommandList **)&list); check(ID3D12CommandQueue_Signal(queue, fence, 1), "Signal"); check(ID3D12Fence_SetEventOnCompletion(fence, 1, done), "SetEventOnCompletion"); WaitForSingleObject(done, INFINITE); check(ID3D12Device5_GetDeviceRemovedReason(dev), "the device");

  int wrong = 0; for (int i = 0; i < 24; i++) wrong += (ib[14 + 2 * i] | ib[15 + 2 * i] << 8) != 23 - i; for (int i = 0; i < 64; i++) if (i < 14 || i >= 62) wrong += ib[i] != 0xEE;
  printf("pipeline: %d bytes and indices of the copy are not as they should be\n", wrong);
  static const char *const title[2] = {"all of the scene", "what has mask 1, the second miss shader"};
  for (int k = 0; k < 2; k++) {
    printf("pipeline: %s\n", title[k]); uint32_t lit = 0, asked[2] = {0, 0}, on[8] = {0}, passed[2] = {0, 0};
    for (int y = 0; y < GH; y++) { // a letter for a thing: a capital was met by the closest hit shader that looks on; . and , the miss shaders
      char row[GW + 1]; for (int i = 0; i < GW; i++) { const Cell *c = &seen[k][y * GW + i]; const uint32_t w = c->what, by = w >> 12 & 15; row[i] = w == 0x100 ? '.' : w == 0x200 ? ',' : by == 1 ? (char)('a' + (w & 15) - 1) : by == 2 ? (char)('A' + (w & 15) - 1) : '?'; lit += c->lit; asked[0] += c->seen & 15; asked[1] += c->seen >> 4 & 15; if (by == 2) { on[c->seen >> 8 & 7]++; passed[c->seen >> 16 & 1]++; } }
      row[GW] = 0; printf("pipeline: %s\n", row);
    }
    printf("pipeline: %u rays of the second kind are lit; any-hit shaders were%s asked\n", lit, asked[0] && asked[1] ? "" : " not both"); printf("pipeline: looking on, %u meet nothing, %u the small square, %u else\n", passed[1], on[3], passed[0] - on[3]);
  }
  static const int at[8][3] = {{0, 4, 4}, {0, 13, 3}, {0, 15, 4}, {0, 2, 13}, {0, 30, 4}, {0, 38, 8}, {0, 44, 21}, {1, 44, 21}};
  for (int k = 0; k < 8; k++) { const Cell *c = &seen[at[k][0]][at[k][2] * GW + at[k][1]];
    printf("pipeline: ray %d (%d,%d): 0x%x triangle 0x%x t %.2f at x %.2f barycentrics %.2f %.2f, told more 0x%x\n", at[k][0], at[k][1], at[k][2], c->what, c->triangle, (int32_t)c->t / 256.0, (int32_t)c->place / 256.0, (int32_t)c->u / 256.0, (int32_t)c->v / 256.0, c->seen >> 8); }
  ID3D12StateObjectProperties_Release(props); IUnknown_Release(one); IUnknown_Release(two); printf("pipeline: %lu references are left of the state object\n", ID3D12StateObject_Release(state)); printf("pipeline: done\n");
  return 0;
}
