// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d12/lists: what a Direct3D 12 command list asks for beside its draws and copies: unordered access views
// cleared, arguments the GPU reads (ExecuteIndirect), a depth buffer's array slices as targets. A Windows program of
// our own that writes its shaders itself (../d3d11-many/sm4.h): no shader compiler, no game file.
//   - ClearUnorderedAccessViewUint and Float of views of a buffer the CPU sees (a custom heap), by four kinds of
//     view: the bytes of the view, and none before or after it (a structured view cannot be cleared so)
//   - the same through a buffer in the default heap, which only the GPU sees
//   - command signatures: a draw, an indexed draw, a dispatch; one whose commands are too short for it is refused
//   - two dispatches from one ExecuteIndirect, 16 bytes apart: their groups counted by the shader, through a view that
//     starts at a buffer's 70th word
//   - two dispatches that write through two views side by side in one buffer, a view of no buffer and one of no texture
//   - one that writes through typed views side by side, and through a raw one the bytes that view has
//   - the event for a changed memory budget: taken with a cookie and given back; without a cookie's place, refused
//   - a depth buffer of three slices, copied out: each cleared through its own view, all through one, and all through
//     a view made without a description; the same of a render target and of an unordered access view
//   - clears by one rectangle that covers the view, of each of the three: all of it
//   - clears by two rectangles, parts of a depth and of a colour view, one of them past the edge: those texels alone;
//     and by 20,000 rectangles
//   - a texture's levels, each drawn from the one above through one view of all of them, which a dispatch read before
//   - constants at new places for each of 40 dispatches: root constants, a root view, a table's, and none
//   - a read back heap: 9 lists in a row, and what each wrote there once its fence is reached
// A line with " gpu " is for a back end that draws (Node's runs no shader and keeps no buffer the CPU does not see).
#define COBJMACROS
#define WIDL_C_INLINE_WRAPPERS   // (the methods that return a structure)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <stdio.h>
#include <string.h>
#include "../d3d11-many/sm4.h"

typedef unsigned u32;
static ID3D12Device *dev; static ID3D12CommandQueue *queue; static ID3D12CommandAllocator *alloc; static ID3D12GraphicsCommandList *list;
static ID3D12Fence *fence; static HANDLE done; static UINT64 fence_at;
static ID3D12DescriptorHeap *heap; static UINT step;
static void check(HRESULT hr, const char *what) {
  if (FAILED(hr)) { printf("lists: %s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
}
#define BYTES 4096
static ID3D12Resource *buffer(D3D12_HEAP_TYPE type, D3D12_RESOURCE_FLAGS flags, D3D12_RESOURCE_STATES state) {
  int custom = type == D3D12_HEAP_TYPE_CUSTOM;
  D3D12_HEAP_PROPERTIES hp = {type, custom ? D3D12_CPU_PAGE_PROPERTY_WRITE_BACK : D3D12_CPU_PAGE_PROPERTY_UNKNOWN, custom ? D3D12_MEMORY_POOL_L0 : D3D12_MEMORY_POOL_UNKNOWN, 1, 1};
  D3D12_RESOURCE_DESC d = {D3D12_RESOURCE_DIMENSION_BUFFER, 0, BYTES, 1, 1, 1, DXGI_FORMAT_UNKNOWN, {1, 0}, D3D12_TEXTURE_LAYOUT_ROW_MAJOR, flags};
  ID3D12Resource *r; check(ID3D12Device_CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, &d, state, 0, &IID_ID3D12Resource, (void **)&r), "CreateCommittedResource (buffer)");
  return r;
}
static u32 *mapped(ID3D12Resource *r) { void *p; check(ID3D12Resource_Map(r, 0, 0, &p), "Map"); return p; }
static void barrier(ID3D12Resource *r, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to) {
  D3D12_RESOURCE_BARRIER b = {.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION, .Transition = {r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, from, to}};
  ID3D12GraphicsCommandList_ResourceBarrier(list, 1, &b);
}
// the list so far runs, and has run
static void run(void) {
  check(ID3D12GraphicsCommandList_Close(list), "Close");
  ID3D12CommandQueue_ExecuteCommandLists(queue, 1, (ID3D12CommandList **)&list);
  check(ID3D12CommandQueue_Signal(queue, fence, ++fence_at), "Signal"); check(ID3D12Fence_SetEventOnCompletion(fence, fence_at, done), "SetEventOnCompletion");
  WaitForSingleObject(done, INFINITE);
  check(ID3D12CommandAllocator_Reset(alloc), "Reset (allocator)"); check(ID3D12GraphicsCommandList_Reset(list, alloc, 0), "Reset (list)");
}

// ---- clears ----
typedef struct { const char *name; DXGI_FORMAT format; UINT first, count; int raw, is_float; u32 v[4]; float f[4]; u32 bytes, want[4]; } Clear;   // want: the element's words, `bytes` of them repeated
static const Clear clears[] = {
  {"raw", DXGI_FORMAT_R32_TYPELESS, 8, 100, 1, 0, {0x11223344, 5, 6, 7}, {0}, 4, {0x11223344}},
  {"R32G32B32A32_UINT", DXGI_FORMAT_R32G32B32A32_UINT, 5, 20, 0, 0, {1, 2, 3, 0xFFFFFFFF}, {0}, 16, {1, 2, 3, 0xFFFFFFFF}},
  {"R16_UINT", DXGI_FORMAT_R16_UINT, 128, 64, 0, 0, {0xABCD, 0, 0, 0}, {0}, 2, {0xABCDABCD}},
  {"R8G8B8A8_UNORM", DXGI_FORMAT_R8G8B8A8_UNORM, 16, 32, 0, 1, {0}, {1, 0, 0.2f, 1}, 4, {0xFF3300FF}},
};
#define CLEARS (sizeof clears / sizeof clears[0])
static D3D12_CPU_DESCRIPTOR_HANDLE cpu_at(ID3D12DescriptorHeap *h, UINT i) { D3D12_CPU_DESCRIPTOR_HANDLE c = ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(h); c.ptr += i * step; return c; }
static D3D12_GPU_DESCRIPTOR_HANDLE gpu_at(UINT i) { D3D12_GPU_DESCRIPTOR_HANDLE g = ID3D12DescriptorHeap_GetGPUDescriptorHandleForHeapStart(heap); g.ptr += i * step; return g; }
static void clear(const Clear *c, ID3D12DescriptorHeap *cpu_heap, UINT i, ID3D12Resource *r) {
  D3D12_UNORDERED_ACCESS_VIEW_DESC d = {.Format = c->format, .ViewDimension = D3D12_UAV_DIMENSION_BUFFER, .Buffer = {c->first, c->count, 0, 0, c->raw ? D3D12_BUFFER_UAV_FLAG_RAW : D3D12_BUFFER_UAV_FLAG_NONE}};
  ID3D12Device_CreateUnorderedAccessView(dev, r, 0, &d, cpu_at(heap, i)); ID3D12Device_CreateUnorderedAccessView(dev, r, 0, &d, cpu_at(cpu_heap, i));
  if (c->is_float) ID3D12GraphicsCommandList_ClearUnorderedAccessViewFloat(list, gpu_at(i), cpu_at(cpu_heap, i), r, c->f, 0, 0);
  else ID3D12GraphicsCommandList_ClearUnorderedAccessViewUint(list, gpu_at(i), cpu_at(cpu_heap, i), r, c->v, 0, 0);
}
static void checked(const Clear *c, const u32 *p, const char *where) {
  u32 a = c->first * c->bytes / 4, n = c->count * c->bytes / 4, in = 0, out = 0, k = c->bytes < 4 ? 1 : c->bytes / 4;
  for (u32 i = 0; i < BYTES / 4; i++) if (i >= a && i < a + n) in += p[i] == c->want[(i - a) % k]; else out += p[i] == 0xEEEEEEEE;
  printf("lists: clear%s %s: %u of %u words written, %u of %u others as before\n", where, c->name, in, n, out, BYTES / 4 - n);
}

// ---- textures of three slices, 4 x 4 ----
static ID3D12Resource *layers(DXGI_FORMAT format, D3D12_RESOURCE_FLAGS flags, D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE *cv) {
  D3D12_HEAP_PROPERTIES hp = {D3D12_HEAP_TYPE_DEFAULT, 0, 0, 1, 1}; ID3D12Resource *r;
  D3D12_RESOURCE_DESC d = {D3D12_RESOURCE_DIMENSION_TEXTURE2D, 0, 4, 4, 3, 1, format, {1, 0}, D3D12_TEXTURE_LAYOUT_UNKNOWN, flags};
  check(ID3D12Device_CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, &d, state, cv, &IID_ID3D12Resource, (void **)&r), "CreateCommittedResource (texture)");
  return r;
}
// the list so far runs, and the first texel (4 bytes) of each slice is copied out; the texture is in `state` again after
static u32 texels_of[3][16];   // (all of them: slice, then row by row)
static void first_texels(ID3D12Resource *r, DXGI_FORMAT format, D3D12_RESOURCE_STATES state, u32 *texel) {
  static ID3D12Resource *out; if (!out) out = buffer(D3D12_HEAP_TYPE_READBACK, 0, D3D12_RESOURCE_STATE_COPY_DEST);
  barrier(r, state, D3D12_RESOURCE_STATE_COPY_SOURCE);
  for (u32 i = 0; i < 3; i++) {
    D3D12_TEXTURE_COPY_LOCATION from = {.pResource = r, .Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, .SubresourceIndex = i}, to = {.pResource = out, .Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, .PlacedFootprint = {1024 * i, {format, 4, 4, 1, 256}}};
    ID3D12GraphicsCommandList_CopyTextureRegion(list, &to, 0, 0, 0, &from, 0);
  }
  barrier(r, D3D12_RESOURCE_STATE_COPY_SOURCE, state); run();
  const u32 *p = mapped(out); for (u32 i = 0; i < 3; i++) { texel[i] = p[256 * i]; for (u32 j = 0; j < 16; j++) texels_of[i][j] = p[256 * i + 64 * (j / 4) + j % 4]; }
}
// a slice's texels, row by row: # for those that are `value`, . for those that are `was`, ? for others
static const char *rows(u32 slice, u32 value, u32 was) {
  static char t[3][20]; char *o = t[slice];
  for (u32 j = 0; j < 16; j++) { u32 v = texels_of[slice][j]; if (j && j % 4 == 0) *o++ = ' '; *o++ = v == value ? '#' : v == was ? '.' : '?'; }
  *o = 0; return t[slice];
}

// ---- the shaders: each group adds 1 to the first word of u0, or of u0 to u2; the second also writes u3, a texture; the
// third writes 5 to the first element of u0 and of u1, typed buffers, and the bytes of u2, a raw one, to its first word ----
static ID3D12PipelineState *typed_and_sized(ID3D12RootSignature *rs) {
  static unsigned char code[2048]; Sm4 s; memset(&s, 0, sizeof s); sm4_begin(&s, 0); s.w[0] = 0x00050050;
  enum { T_UAV = 30, DCL_GLOBAL = 106, OP_BUFINFO = 121, DCL_GROUP = 155, DCL_UAV_TYPED = 156, DCL_UAV_RAW = 157, OP_STORE_UAV_TYPED = 164, OP_STORE_RAW = 166 };
  sm4_op(&s, DCL_GLOBAL | 1 << 11);
  for (u32 i = 0; i < 2; i++) { sm4_op(&s, DCL_UAV_TYPED | 1 << 11); sm4_reg(&s, T_UAV, i); sm4_word(&s, 0x4444); }   // (a buffer, whole numbers)
  sm4_op(&s, DCL_UAV_RAW); sm4_reg(&s, T_UAV, 2);
  sm4_dcl_temps(&s, 1);
  sm4_op(&s, DCL_GROUP); sm4_word(&s, 1); sm4_word(&s, 1); sm4_word(&s, 1);
  for (u32 i = 0; i < 2; i++) { sm4_op(&s, OP_STORE_UAV_TYPED); sm4_dst(&s, T_UAV, i, 15); sm4_imm4(&s, 0, 0, 0, 0); s.w[s.n] = 0x00004002u; for (u32 k = 1; k < 5; k++) s.w[s.n + k] = 5; s.n += 5; }
  sm4_op(&s, OP_BUFINFO); sm4_dst(&s, T_TEMP, 0, 1); sm4_src(&s, T_UAV, 2, SWZ(0, 0, 0, 0));
  sm4_op(&s, OP_STORE_RAW); sm4_dst(&s, T_UAV, 2, 1); sm4_word(&s, 0x4001); sm4_word(&s, 0); sm4_one(&s, T_TEMP, 0, 0);
  sm4_op(&s, OP_RET); sm4_end(&s);
  D3D12_COMPUTE_PIPELINE_STATE_DESC d = {.pRootSignature = rs, .CS = {code, dxbc_build(code, 0, 0, 0, 0, &s)}};
  ID3D12PipelineState *p; check(ID3D12Device_CreateComputePipelineState(dev, &d, &IID_ID3D12PipelineState, (void **)&p), "CreateComputePipelineState (typed)");
  return p;
}
static ID3D12PipelineState *counting(ID3D12RootSignature *rs, u32 buffers, int texture) {
  static unsigned char code[2048]; Sm4 s; memset(&s, 0, sizeof s); sm4_begin(&s, 0); s.w[0] = 0x00050050;
  enum { T_UAV = 30, DCL_GLOBAL = 106, DCL_GROUP = 155, DCL_UAV_TYPED = 156, DCL_UAV_RAW = 157, OP_STORE_UAV_TYPED = 164, OP_ATOMIC_IADD = 173 };
  sm4_op(&s, DCL_GLOBAL | 1 << 11);
  for (u32 i = 0; i < buffers; i++) { sm4_op(&s, DCL_UAV_RAW); sm4_reg(&s, T_UAV, i); }
  if (texture) { sm4_op(&s, DCL_UAV_TYPED | 3 << 11); sm4_reg(&s, T_UAV, buffers); sm4_word(&s, 0x4444); }   // (two dimensions, whole numbers)
  sm4_op(&s, DCL_GROUP); sm4_word(&s, 1); sm4_word(&s, 1); sm4_word(&s, 1);
  for (u32 i = 0; i < buffers; i++) { sm4_op(&s, OP_ATOMIC_IADD); sm4_reg(&s, T_UAV, i); sm4_word(&s, 0x4001); sm4_word(&s, 0); sm4_word(&s, 0x4001); sm4_word(&s, 1); }
  if (texture) { sm4_op(&s, OP_STORE_UAV_TYPED); sm4_dst(&s, T_UAV, buffers, 15); for (u32 i = 0; i < 2; i++) sm4_imm4(&s, 0, 0, 0, 0); }
  sm4_op(&s, OP_RET); sm4_end(&s);
  D3D12_COMPUTE_PIPELINE_STATE_DESC d = {.pRootSignature = rs, .CS = {code, dxbc_build(code, 0, 0, 0, 0, &s)}};
  ID3D12PipelineState *p; check(ID3D12Device_CreateComputePipelineState(dev, &d, &IID_ID3D12PipelineState, (void **)&p), "CreateComputePipelineState");
  return p;
}
static HRESULT signature(D3D12_INDIRECT_ARGUMENT_TYPE type, UINT bytes, ID3D12CommandSignature **s) {
  D3D12_INDIRECT_ARGUMENT_DESC a = {.Type = type}; D3D12_COMMAND_SIGNATURE_DESC d = {bytes, 1, &a, 0};
  return ID3D12Device_CreateCommandSignature(dev, &d, 0, &IID_ID3D12CommandSignature, (void **)s);
}

// ---- a texture's levels, each drawn from the one above through one view of all of them ----
// the shaders: a vertex's place from a structured buffer, t0; a pixel is the texel of t1 at twice its place, in the level
// the constant names, and 0.2 more; the dispatch writes t1's first texel's first component to u0
enum { T_UAV_ = 30, OP_FTOI = 27, OP_IADD = 30, OP_LD = 45, DCL_INPUT_SGV = 96, DCL_GLOBAL_ = 106, DCL_GROUP_ = 155, DCL_UAV_RAW_ = 157, DCL_STRUCTURED = 162, OP_STORE_RAW_ = 166, OP_LD_STRUCTURED = 167 };
static void drawn_levels(void) {
  static unsigned char vs[2048], ps[2048], cs[2048]; Sm4 s; memset(&s, 0, sizeof s);
  static const Sig id = {"SV_VertexID", 0, 6, 0, 1, 1}, place = {"SV_Position", 0, 1, 0, 15, 15}, at = {"SV_Position", 0, 1, 0, 15, 3}, target = {"SV_Target", 0, 0, 0, 15, 15};
  sm4_begin(&s, 1); s.w[0] = 0x00010050; sm4_op(&s, DCL_GLOBAL_ | 1 << 11);
  sm4_op(&s, DCL_STRUCTURED); sm4_reg(&s, T_TEXTURE, 0); sm4_word(&s, 16); sm4_op(&s, DCL_INPUT_SGV); sm4_dst(&s, T_IN, 0, 1); sm4_word(&s, 6); sm4_dcl_position(&s, 0);
  sm4_op(&s, OP_LD_STRUCTURED); sm4_dst(&s, T_OUT, 0, 15); sm4_one(&s, T_IN, 0, 0); sm4_word(&s, 0x4001); sm4_word(&s, 0); sm4_src(&s, T_TEXTURE, 0, XYZW);
  sm4_op(&s, OP_RET); sm4_end(&s); u32 nv = dxbc_build(vs, &id, 1, &place, 1, &s), whole = 1; memcpy(vs + 72, &whole, 4); dxbc_checksum(vs, nv, vs + 4);   // (the input is a whole number)
  memset(&s, 0, sizeof s); sm4_begin(&s, 0); s.w[0] = 0x00000050; sm4_op(&s, DCL_GLOBAL_ | 1 << 11);
  sm4_dcl_cb(&s, 0, 1); sm4_dcl_texture2d(&s, 1); sm4_op(&s, DCL_INPUT_PS_SIV | 4 << 11); sm4_dst(&s, T_IN, 0, 3); sm4_word(&s, 1); sm4_dcl_output(&s, 0, 15); sm4_dcl_temps(&s, 1);
  sm4_op(&s, OP_FTOI); sm4_dst(&s, T_TEMP, 0, 3); sm4_src(&s, T_IN, 0, XYXX); sm4_op(&s, OP_IADD); sm4_dst(&s, T_TEMP, 0, 3); sm4_src(&s, T_TEMP, 0, XYXX); sm4_src(&s, T_TEMP, 0, XYXX);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_TEMP, 0, 12); sm4_cb(&s, 0, 0, SWZ(0, 0, 0, 0));
  sm4_op(&s, OP_LD); sm4_dst(&s, T_TEMP, 0, 15); sm4_src(&s, T_TEMP, 0, XYZW); sm4_src(&s, T_TEXTURE, 1, XYZW);
  sm4_op(&s, OP_ADD); sm4_dst(&s, T_OUT, 0, 15); sm4_src(&s, T_TEMP, 0, XYZW); sm4_imm4(&s, 0.2f, 0.2f, 0.2f, 0.2f); sm4_op(&s, OP_RET); sm4_end(&s); u32 np = dxbc_build(ps, &at, 1, &target, 1, &s);
  memset(&s, 0, sizeof s); sm4_begin(&s, 0); s.w[0] = 0x00050050; sm4_op(&s, DCL_GLOBAL_ | 1 << 11);
  sm4_dcl_texture2d(&s, 1); sm4_op(&s, DCL_UAV_RAW_); sm4_reg(&s, T_UAV_, 0); sm4_dcl_temps(&s, 1); sm4_op(&s, DCL_GROUP_); sm4_word(&s, 1); sm4_word(&s, 1); sm4_word(&s, 1);
  sm4_op(&s, OP_LD); sm4_dst(&s, T_TEMP, 0, 15); sm4_imm4(&s, 0, 0, 0, 0); sm4_src(&s, T_TEXTURE, 1, XYZW);
  sm4_op(&s, OP_STORE_RAW_); sm4_dst(&s, T_UAV_, 0, 1); sm4_word(&s, 0x4001); sm4_word(&s, 0); sm4_one(&s, T_TEMP, 0, 0); sm4_op(&s, OP_RET); sm4_end(&s); u32 nc = dxbc_build(cs, 0, 0, 0, 0, &s);

  // one table: t0, t1, u0; and a constant, b0
  D3D12_DESCRIPTOR_RANGE range[2] = {{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 2, 0, 0, 0}, {D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0, 2}}; ID3DBlob *blob, *errors = 0; ID3D12RootSignature *rs; ID3D12PipelineState *drawing, *reading;
  D3D12_ROOT_PARAMETER param[2] = {{.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE, .DescriptorTable = {2, range}, .ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL}, {.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, .Constants = {0, 0, 1}, .ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL}};
  D3D12_ROOT_SIGNATURE_DESC rd = {2, param, 0, 0, D3D12_ROOT_SIGNATURE_FLAG_NONE}; check(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors), "D3D12SerializeRootSignature (levels)");
  check(ID3D12Device_CreateRootSignature(dev, 0, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob), &IID_ID3D12RootSignature, (void **)&rs), "CreateRootSignature (levels)");
  D3D12_GRAPHICS_PIPELINE_STATE_DESC gd = {.pRootSignature = rs, .VS = {vs, nv}, .PS = {ps, np}, .SampleMask = ~0u, .RasterizerState = {.FillMode = D3D12_FILL_MODE_SOLID, .CullMode = D3D12_CULL_MODE_NONE, .DepthClipEnable = TRUE},
    .PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE, .NumRenderTargets = 1, .RTVFormats = {DXGI_FORMAT_R8G8B8A8_UNORM}, .SampleDesc = {1, 0}}; gd.BlendState.RenderTarget[0].RenderTargetWriteMask = 15;
  check(ID3D12Device_CreateGraphicsPipelineState(dev, &gd, &IID_ID3D12PipelineState, (void **)&drawing), "CreateGraphicsPipelineState");
  D3D12_COMPUTE_PIPELINE_STATE_DESC cd = {.pRootSignature = rs, .CS = {cs, nc}}; check(ID3D12Device_CreateComputePipelineState(dev, &cd, &IID_ID3D12PipelineState, (void **)&reading), "CreateComputePipelineState (levels)");

  D3D12_HEAP_PROPERTIES hp = {D3D12_HEAP_TYPE_DEFAULT, 0, 0, 1, 1}; ID3D12Resource *tex; enum { READ = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE };
  D3D12_RESOURCE_DESC d = {D3D12_RESOURCE_DIMENSION_TEXTURE2D, 0, 8, 8, 1, 3, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D12_TEXTURE_LAYOUT_UNKNOWN, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET};
  check(ID3D12Device_CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_RENDER_TARGET, 0, &IID_ID3D12Resource, (void **)&tex), "CreateCommittedResource (levels)");
  D3D12_DESCRIPTOR_HEAP_DESC td = {D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 3, 0, 0}; ID3D12DescriptorHeap *rtvs; check(ID3D12Device_CreateDescriptorHeap(dev, &td, &IID_ID3D12DescriptorHeap, (void **)&rtvs), "CreateDescriptorHeap (levels)");
  D3D12_CPU_DESCRIPTOR_HANDLE rtv[3]; for (u32 i = 0; i < 3; i++) {
    rtv[i] = ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(rtvs); rtv[i].ptr += i * ID3D12Device_GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    D3D12_RENDER_TARGET_VIEW_DESC v = {.Format = DXGI_FORMAT_R8G8B8A8_UNORM, .ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D, .Texture2D = {i, 0}}; ID3D12Device_CreateRenderTargetView(dev, tex, &v, rtv[i]);
  }
  // (the vertices from byte 80 of their buffer: no multiple of 256)
  static const float corner[3][4] = {{-1, -1, 0, 1}, {3, -1, 0, 1}, {-1, 3, 0, 1}}; ID3D12Resource *corners = buffer(D3D12_HEAP_TYPE_UPLOAD, 0, D3D12_RESOURCE_STATE_GENERIC_READ), *told = buffer(D3D12_HEAP_TYPE_CUSTOM, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
  memcpy(mapped(corners) + 20, corner, sizeof corner); memset(mapped(told), 0, BYTES);
  D3D12_SHADER_RESOURCE_VIEW_DESC sb = {.Format = DXGI_FORMAT_UNKNOWN, .ViewDimension = D3D12_SRV_DIMENSION_BUFFER, .Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING, .Buffer = {5, 3, 16, D3D12_BUFFER_SRV_FLAG_NONE}},
    st = {.Format = DXGI_FORMAT_R8G8B8A8_UNORM, .ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D, .Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING, .Texture2D = {0, 3, 0, 0}};
  D3D12_UNORDERED_ACCESS_VIEW_DESC ud = {.Format = DXGI_FORMAT_R32_TYPELESS, .ViewDimension = D3D12_UAV_DIMENSION_BUFFER, .Buffer = {7, 1, 0, 0, D3D12_BUFFER_UAV_FLAG_RAW}};
  ID3D12Device_CreateShaderResourceView(dev, corners, &sb, cpu_at(heap, 28)); ID3D12Device_CreateShaderResourceView(dev, tex, &st, cpu_at(heap, 29)); ID3D12Device_CreateUnorderedAccessView(dev, told, 0, &ud, cpu_at(heap, 30));

  static const float fifth[4] = {0.2f, 0.2f, 0.2f, 0.2f}; ID3D12GraphicsCommandList_ClearRenderTargetView(list, rtv[0], fifth, 0, 0); barrier(tex, D3D12_RESOURCE_STATE_RENDER_TARGET, READ);
  ID3D12GraphicsCommandList_SetDescriptorHeaps(list, 1, &heap); ID3D12GraphicsCommandList_SetPipelineState(list, reading); ID3D12GraphicsCommandList_SetComputeRootSignature(list, rs); ID3D12GraphicsCommandList_SetComputeRootDescriptorTable(list, 0, gpu_at(28)); ID3D12GraphicsCommandList_Dispatch(list, 1, 1, 1);
  ID3D12GraphicsCommandList_SetPipelineState(list, drawing); ID3D12GraphicsCommandList_SetGraphicsRootSignature(list, rs); ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(list, 0, gpu_at(28)); ID3D12GraphicsCommandList_IASetPrimitiveTopology(list, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  for (u32 l = 1; l < 3; l++) {
    D3D12_RESOURCE_BARRIER b = {.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION, .Transition = {tex, l, READ, D3D12_RESOURCE_STATE_RENDER_TARGET}}; ID3D12GraphicsCommandList_ResourceBarrier(list, 1, &b);
    D3D12_VIEWPORT vp = {0, 0, (float)(8 >> l), (float)(8 >> l), 0, 1}; D3D12_RECT sc = {0, 0, 8 >> l, 8 >> l}; ID3D12GraphicsCommandList_RSSetViewports(list, 1, &vp); ID3D12GraphicsCommandList_RSSetScissorRects(list, 1, &sc);
    ID3D12GraphicsCommandList_OMSetRenderTargets(list, 1, &rtv[l], FALSE, 0); ID3D12GraphicsCommandList_SetGraphicsRoot32BitConstant(list, 1, l - 1, 0); ID3D12GraphicsCommandList_DrawInstanced(list, 3, 1, 0, 0);
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET; b.Transition.StateAfter = READ; ID3D12GraphicsCommandList_ResourceBarrier(list, 1, &b);
  }
  barrier(tex, READ, D3D12_RESOURCE_STATE_COPY_SOURCE); ID3D12Resource *out = buffer(D3D12_HEAP_TYPE_READBACK, 0, D3D12_RESOURCE_STATE_COPY_DEST);
  for (u32 l = 1; l < 3; l++) {
    D3D12_TEXTURE_COPY_LOCATION from = {.pResource = tex, .Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, .SubresourceIndex = l}, to = {.pResource = out, .Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, .PlacedFootprint = {1024 * (l - 1), {DXGI_FORMAT_R8G8B8A8_UNORM, 8 >> l, 8 >> l, 1, 256}}};
    ID3D12GraphicsCommandList_CopyTextureRegion(list, &to, 0, 0, 0, &from, 0);
  }
  run(); const u32 *p = mapped(out); u32 right = 0; for (u32 i = 0; i < 16; i++) right += p[64 * (i / 4) + i % 4] == 0x66666666; for (u32 i = 0; i < 4; i++) right += p[256 + 64 * (i / 2) + i % 2] == 0x99999999;
  float first; memcpy(&first, mapped(told) + 7, 4);
  printf("lists: gpu levels, each drawn from the one above through a view of all: %08x %08x, %u of 20 texels; a dispatch read %.1f through that view\n", p[0], p[256], right, first);
}

// ---- the same levels made by dispatches: each from the one above, through one view of all of them ----
// (a thread writes the texel of t1 at twice its place, in the level the constant names, and 0.2 more to u0, a texture)
static void dispatched_levels(void) {
  static unsigned char cs[2048]; Sm4 s; memset(&s, 0, sizeof s);
  enum { T_THREAD = 32, DCL_UAV_TYPED = 156, OP_STORE_UAV_TYPED = 164 };
  sm4_begin(&s, 0); s.w[0] = 0x00050050; sm4_op(&s, DCL_GLOBAL_ | 1 << 11); sm4_dcl_cb(&s, 0, 1); sm4_dcl_texture2d(&s, 1);
  sm4_op(&s, DCL_UAV_TYPED | 3 << 11); sm4_reg(&s, T_UAV_, 0); sm4_word(&s, 0x5555); sm4_op(&s, DCL_INPUT); sm4_word(&s, 0x00000032u | T_THREAD << 12);
  sm4_dcl_temps(&s, 1); sm4_op(&s, DCL_GROUP_); sm4_word(&s, 4); sm4_word(&s, 4); sm4_word(&s, 1);
  sm4_op(&s, OP_IADD); sm4_dst(&s, T_TEMP, 0, 3); for (u32 i = 0; i < 2; i++) sm4_word(&s, 0x00000006u | XYXX << 4 | T_THREAD << 12);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_TEMP, 0, 12); sm4_cb(&s, 0, 0, SWZ(0, 0, 0, 0));
  sm4_op(&s, OP_LD); sm4_dst(&s, T_TEMP, 0, 15); sm4_src(&s, T_TEMP, 0, XYZW); sm4_src(&s, T_TEXTURE, 1, XYZW);
  sm4_op(&s, OP_ADD); sm4_dst(&s, T_TEMP, 0, 15); sm4_src(&s, T_TEMP, 0, XYZW); sm4_imm4(&s, 0.2f, 0.2f, 0.2f, 0.2f);
  sm4_op(&s, OP_STORE_UAV_TYPED); sm4_dst(&s, T_UAV_, 0, 15); sm4_word(&s, 0x00000006u | SWZ(0, 1, 1, 1) << 4 | T_THREAD << 12); sm4_src(&s, T_TEMP, 0, XYZW); sm4_op(&s, OP_RET); sm4_end(&s); u32 nc = dxbc_build(cs, 0, 0, 0, 0, &s);

  // two tables, t1 and u0; and a constant, b0
  D3D12_DESCRIPTOR_RANGE range[2] = {{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 1, 0, 0}, {D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0, 0}}; ID3DBlob *blob, *errors = 0; ID3D12RootSignature *rs; ID3D12PipelineState *making;
  D3D12_ROOT_PARAMETER param[3] = {{.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE, .DescriptorTable = {1, range}}, {.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE, .DescriptorTable = {1, range + 1}}, {.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, .Constants = {0, 0, 1}}};
  D3D12_ROOT_SIGNATURE_DESC rd = {3, param, 0, 0, D3D12_ROOT_SIGNATURE_FLAG_NONE}; check(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors), "D3D12SerializeRootSignature (dispatched levels)");
  check(ID3D12Device_CreateRootSignature(dev, 0, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob), &IID_ID3D12RootSignature, (void **)&rs), "CreateRootSignature (dispatched levels)");
  D3D12_COMPUTE_PIPELINE_STATE_DESC cd = {.pRootSignature = rs, .CS = {cs, nc}}; check(ID3D12Device_CreateComputePipelineState(dev, &cd, &IID_ID3D12PipelineState, (void **)&making), "CreateComputePipelineState (dispatched levels)");

  D3D12_HEAP_PROPERTIES hp = {D3D12_HEAP_TYPE_DEFAULT, 0, 0, 1, 1}; ID3D12Resource *tex; enum { READ = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, WRITE = D3D12_RESOURCE_STATE_UNORDERED_ACCESS };
  D3D12_RESOURCE_DESC d = {D3D12_RESOURCE_DIMENSION_TEXTURE2D, 0, 8, 8, 1, 3, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D12_TEXTURE_LAYOUT_UNKNOWN, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS};
  check(ID3D12Device_CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_RENDER_TARGET, 0, &IID_ID3D12Resource, (void **)&tex), "CreateCommittedResource (dispatched levels)");
  D3D12_DESCRIPTOR_HEAP_DESC td = {D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, 0, 0}; ID3D12DescriptorHeap *rtvs; check(ID3D12Device_CreateDescriptorHeap(dev, &td, &IID_ID3D12DescriptorHeap, (void **)&rtvs), "CreateDescriptorHeap (dispatched levels)");
  D3D12_CPU_DESCRIPTOR_HANDLE rtv = ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(rtvs); ID3D12Device_CreateRenderTargetView(dev, tex, 0, rtv);
  D3D12_SHADER_RESOURCE_VIEW_DESC st = {.Format = DXGI_FORMAT_R8G8B8A8_UNORM, .ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D, .Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING, .Texture2D = {0, 3, 0, 0}};
  ID3D12Device_CreateShaderResourceView(dev, tex, &st, cpu_at(heap, 34));
  for (u32 l = 1; l < 3; l++) { D3D12_UNORDERED_ACCESS_VIEW_DESC ud = {.Format = DXGI_FORMAT_R8G8B8A8_UNORM, .ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D, .Texture2D = {l, 0}}; ID3D12Device_CreateUnorderedAccessView(dev, tex, 0, &ud, cpu_at(heap, 34 + l)); }

  static const float fifth[4] = {0.2f, 0.2f, 0.2f, 0.2f}; ID3D12GraphicsCommandList_ClearRenderTargetView(list, rtv, fifth, 0, 0); barrier(tex, D3D12_RESOURCE_STATE_RENDER_TARGET, READ);
  ID3D12GraphicsCommandList_SetDescriptorHeaps(list, 1, &heap); ID3D12GraphicsCommandList_SetPipelineState(list, making); ID3D12GraphicsCommandList_SetComputeRootSignature(list, rs); ID3D12GraphicsCommandList_SetComputeRootDescriptorTable(list, 0, gpu_at(34));
  for (u32 l = 1; l < 3; l++) {
    D3D12_RESOURCE_BARRIER b = {.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION, .Transition = {tex, l, READ, WRITE}}; ID3D12GraphicsCommandList_ResourceBarrier(list, 1, &b);
    ID3D12GraphicsCommandList_SetComputeRootDescriptorTable(list, 1, gpu_at(34 + l)); ID3D12GraphicsCommandList_SetComputeRoot32BitConstant(list, 2, l - 1, 0); ID3D12GraphicsCommandList_Dispatch(list, 1, 1, 1);
    b.Transition.StateBefore = WRITE; b.Transition.StateAfter = READ; ID3D12GraphicsCommandList_ResourceBarrier(list, 1, &b);
  }
  barrier(tex, READ, D3D12_RESOURCE_STATE_COPY_SOURCE); ID3D12Resource *out = buffer(D3D12_HEAP_TYPE_READBACK, 0, D3D12_RESOURCE_STATE_COPY_DEST);
  for (u32 l = 1; l < 3; l++) {
    D3D12_TEXTURE_COPY_LOCATION from = {.pResource = tex, .Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, .SubresourceIndex = l}, to = {.pResource = out, .Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, .PlacedFootprint = {1024 * (l - 1), {DXGI_FORMAT_R8G8B8A8_UNORM, 8 >> l, 8 >> l, 1, 256}}};
    ID3D12GraphicsCommandList_CopyTextureRegion(list, &to, 0, 0, 0, &from, 0);
  }
  run(); const u32 *p = mapped(out); u32 right = 0; for (u32 i = 0; i < 16; i++) right += p[64 * (i / 4) + i % 4] == 0x66666666; for (u32 i = 0; i < 4; i++) right += p[256 + 64 * (i / 2) + i % 2] == 0x99999999;
  printf("lists: gpu levels, each made by a dispatch from the one above through a view of all: %08x %08x, %u of 20 texels\n", p[0], p[256], right);
}

// ---- constants that move ----
// 40 dispatches of one shader, each with its constants at new places: b0 root constants (where in u0 it writes), b1 a root
// view (a new place in one buffer each time), b2 in a table (two places in turn, and no buffer). It writes b1's second
// vector's last component, then b2's first
static void moving_constants(void) {
  static unsigned char cs[2048]; Sm4 s; memset(&s, 0, sizeof s); sm4_begin(&s, 0); s.w[0] = 0x00050050; sm4_op(&s, DCL_GLOBAL_ | 1 << 11);
  sm4_dcl_cb(&s, 0, 1); sm4_dcl_cb(&s, 1, 2); sm4_dcl_cb(&s, 2, 1); sm4_op(&s, DCL_UAV_RAW_); sm4_reg(&s, T_UAV_, 0); sm4_dcl_temps(&s, 1); sm4_op(&s, DCL_GROUP_); sm4_word(&s, 1); sm4_word(&s, 1); sm4_word(&s, 1);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_TEMP, 0, 1); sm4_cb(&s, 0, 0, SWZ(0, 0, 0, 0)); sm4_op(&s, OP_MOV); sm4_dst(&s, T_TEMP, 0, 2); sm4_cb(&s, 1, 1, SWZ(3, 3, 3, 3)); sm4_op(&s, OP_MOV); sm4_dst(&s, T_TEMP, 0, 4); sm4_cb(&s, 2, 0, SWZ(0, 0, 0, 0));
  sm4_op(&s, OP_STORE_RAW_); sm4_dst(&s, T_UAV_, 0, 3); sm4_one(&s, T_TEMP, 0, 0); sm4_src(&s, T_TEMP, 0, SWZ(1, 2, 1, 2)); sm4_op(&s, OP_RET); sm4_end(&s); u32 n = dxbc_build(cs, 0, 0, 0, 0, &s);
  D3D12_DESCRIPTOR_RANGE range = {D3D12_DESCRIPTOR_RANGE_TYPE_CBV, 1, 2, 0, 0}; ID3DBlob *blob, *errors = 0; ID3D12RootSignature *rs; ID3D12PipelineState *moving;
  D3D12_ROOT_PARAMETER param[4] = {{.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, .Constants = {0, 0, 1}}, {.ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV, .Descriptor = {1, 0}}, {.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE, .DescriptorTable = {1, &range}}, {.ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV, .Descriptor = {0, 0}}};
  D3D12_ROOT_SIGNATURE_DESC rd = {4, param, 0, 0, D3D12_ROOT_SIGNATURE_FLAG_NONE}; check(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors), "D3D12SerializeRootSignature (constants)");
  check(ID3D12Device_CreateRootSignature(dev, 0, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob), &IID_ID3D12RootSignature, (void **)&rs), "CreateRootSignature (constants)");
  D3D12_COMPUTE_PIPELINE_STATE_DESC cd = {.pRootSignature = rs, .CS = {cs, n}}; check(ID3D12Device_CreateComputePipelineState(dev, &cd, &IID_ID3D12PipelineState, (void **)&moving), "CreateComputePipelineState (constants)");

  D3D12_HEAP_PROPERTIES hp = {D3D12_HEAP_TYPE_UPLOAD, 0, 0, 1, 1}; D3D12_RESOURCE_DESC d = {D3D12_RESOURCE_DIMENSION_BUFFER, 0, 42 * 256, 1, 1, 1, DXGI_FORMAT_UNKNOWN, {1, 0}, D3D12_TEXTURE_LAYOUT_ROW_MAJOR, 0}; ID3D12Resource *places, *told = buffer(D3D12_HEAP_TYPE_CUSTOM, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
  check(ID3D12Device_CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_GENERIC_READ, 0, &IID_ID3D12Resource, (void **)&places), "CreateCommittedResource (constants)");
  u32 *w = mapped(places); for (u32 i = 0; i < 42 * 64; i++) w[i] = i; memset(mapped(told), 0, BYTES); D3D12_GPU_VIRTUAL_ADDRESS at = ID3D12Resource_GetGPUVirtualAddress(places);
  for (u32 i = 0; i < 3; i++) { D3D12_CONSTANT_BUFFER_VIEW_DESC v = {i < 2 ? at + (40 + i) * 256 : 0, i < 2 ? 256 : 0}; ID3D12Device_CreateConstantBufferView(dev, &v, cpu_at(heap, 31 + i)); }
  ID3D12GraphicsCommandList_SetDescriptorHeaps(list, 1, &heap); ID3D12GraphicsCommandList_SetPipelineState(list, moving); ID3D12GraphicsCommandList_SetComputeRootSignature(list, rs); ID3D12GraphicsCommandList_SetComputeRootUnorderedAccessView(list, 3, ID3D12Resource_GetGPUVirtualAddress(told));
  for (u32 i = 0; i < 40; i++) {
    ID3D12GraphicsCommandList_SetComputeRoot32BitConstant(list, 0, 8 * i, 0); ID3D12GraphicsCommandList_SetComputeRootConstantBufferView(list, 1, at + 256 * i); ID3D12GraphicsCommandList_SetComputeRootDescriptorTable(list, 2, gpu_at(31 + i % 3)); ID3D12GraphicsCommandList_Dispatch(list, 1, 1, 1);
  }
  run(); const u32 *p = mapped(told); u32 right = 0; for (u32 i = 0; i < 40; i++) right += p[2 * i] == 64 * i + 7 && p[2 * i + 1] == (i % 3 < 2 ? (40 + i % 3) * 64 : 0);
  printf("lists: gpu constants at new places for each of 40 dispatches: %u right\n", right);
}

// ---- a read back heap, by its fence ----
// 9 lists go to the queue one after another, each with a signal after it and a wait of the queue for that signal: each
// copies its number to a place of its own in a read back buffer. The last but one asks for the count of a query with no
// draws in another one, where ~0 was, and the last copies a texture's two rows around it. Once a fence says a list is
// done, what it wrote is there, and the count is as it was written
static void read_back(void) {
  enum { N = 9 }; ID3D12CommandAllocator *a[N]; ID3D12GraphicsCommandList *l[N]; ID3D12QueryHeap *queries; D3D12_QUERY_HEAP_DESC qd = {D3D12_QUERY_HEAP_TYPE_OCCLUSION, 1, 0};
  ID3D12Resource *numbers = buffer(D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ), *home = buffer(D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST), *rows = buffer(D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST), *tex;
  D3D12_HEAP_PROPERTIES hp = {D3D12_HEAP_TYPE_DEFAULT, 0, 0, 1, 1}; D3D12_RESOURCE_DESC td = {D3D12_RESOURCE_DIMENSION_TEXTURE2D, 0, 8, 2, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D12_TEXTURE_LAYOUT_UNKNOWN, 0};
  check(ID3D12Device_CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_COPY_SOURCE, 0, &IID_ID3D12Resource, (void **)&tex), "CreateCommittedResource (read back)");
  D3D12_TEXTURE_COPY_LOCATION to = {.pResource = rows, .Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, .PlacedFootprint = {0, {DXGI_FORMAT_R8G8B8A8_UNORM, 8, 2, 1, 256}}}, from = {.pResource = tex, .Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX};
  check(ID3D12Device_CreateQueryHeap(dev, &qd, &IID_ID3D12QueryHeap, (void **)&queries), "CreateQueryHeap");
  u32 *w = mapped(numbers); for (u32 i = 0; i < N; i++) w[i] = 100 + i; w[N] = w[N + 1] = ~0u; const volatile u32 *p = mapped(home), *q = mapped(rows);
  ID3D12GraphicsCommandList_CopyBufferRegion(list, rows, 64, numbers, 4 * N, 8); run(); UINT64 first = fence_at + 1;
  for (u32 i = 0; i < N; i++) {
    check(ID3D12Device_CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void **)&a[i]), "CreateCommandAllocator (read back)");
    check(ID3D12Device_CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, a[i], 0, &IID_ID3D12GraphicsCommandList, (void **)&l[i]), "CreateCommandList (read back)");
    if (i < N - 2) ID3D12GraphicsCommandList_CopyBufferRegion(l[i], home, 4 * i, numbers, 4 * i, 4);
    if (i == N - 1) ID3D12GraphicsCommandList_CopyTextureRegion(l[i], &to, 0, 0, 0, &from, 0);
    if (i == N - 2) { ID3D12GraphicsCommandList_BeginQuery(l[i], queries, D3D12_QUERY_TYPE_OCCLUSION, 0); ID3D12GraphicsCommandList_EndQuery(l[i], queries, D3D12_QUERY_TYPE_OCCLUSION, 0); ID3D12GraphicsCommandList_ResolveQueryData(l[i], queries, D3D12_QUERY_TYPE_OCCLUSION, 0, 1, rows, 64); }
    check(ID3D12GraphicsCommandList_Close(l[i]), "Close (read back)");
  }
  for (u32 i = 0; i < N; i++) { ID3D12CommandQueue_ExecuteCommandLists(queue, 1, (ID3D12CommandList **)&l[i]); check(ID3D12CommandQueue_Signal(queue, fence, ++fence_at), "Signal (read back)"); check(ID3D12CommandQueue_Wait(queue, fence, fence_at), "Wait (read back)"); }
  u32 there = 0; for (u32 i = 0; i < N; i++) { check(ID3D12Fence_SetEventOnCompletion(fence, first + i, 0), "SetEventOnCompletion (read back)"); there += i < N - 2 && p[i] == 100 + i; }
  printf("lists: read back by a fence: %u of 7 numbers there\n", there);
  printf("lists: gpu a query of no draws, between a texture's rows, read back by a fence: %x %x\n", q[16], q[17]);
}

int main(void) {
  check(D3D12CreateDevice(0, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&dev), "D3D12CreateDevice");
  D3D12_COMMAND_QUEUE_DESC qd = {D3D12_COMMAND_LIST_TYPE_DIRECT, 0, D3D12_COMMAND_QUEUE_FLAG_NONE, 0};
  check(ID3D12Device_CreateCommandQueue(dev, &qd, &IID_ID3D12CommandQueue, (void **)&queue), "CreateCommandQueue");
  check(ID3D12Device_CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void **)&alloc), "CreateCommandAllocator");
  check(ID3D12Device_CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc, 0, &IID_ID3D12GraphicsCommandList, (void **)&list), "CreateCommandList");
  check(ID3D12Device_CreateFence(dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&fence), "CreateFence"); done = CreateEventA(0, FALSE, FALSE, 0);
  // the GPU's heap, and one of the CPU's: a clear takes a view's handle from each
  D3D12_DESCRIPTOR_HEAP_DESC hd = {D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 37, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0}; ID3D12DescriptorHeap *cpu_heap;
  check(ID3D12Device_CreateDescriptorHeap(dev, &hd, &IID_ID3D12DescriptorHeap, (void **)&heap), "CreateDescriptorHeap");
  hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE; check(ID3D12Device_CreateDescriptorHeap(dev, &hd, &IID_ID3D12DescriptorHeap, (void **)&cpu_heap), "CreateDescriptorHeap (CPU)");
  step = ID3D12Device_GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
  ID3D12GraphicsCommandList_SetDescriptorHeaps(list, 1, &heap);

  // clears: each in a buffer of its own that the CPU filled, then the same in the default heap
  ID3D12Resource *seen[CLEARS], *fill = buffer(D3D12_HEAP_TYPE_UPLOAD, 0, D3D12_RESOURCE_STATE_GENERIC_READ), *hidden[CLEARS], *back[CLEARS];
  memset(mapped(fill), 0xEE, BYTES);
  for (u32 i = 0; i < CLEARS; i++) {
    seen[i] = buffer(D3D12_HEAP_TYPE_CUSTOM, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_UNORDERED_ACCESS); memset(mapped(seen[i]), 0xEE, BYTES);
    clear(&clears[i], cpu_heap, i, seen[i]);
  }
  run();
  for (u32 i = 0; i < CLEARS; i++) checked(&clears[i], mapped(seen[i]), "");
  ID3D12GraphicsCommandList_SetDescriptorHeaps(list, 1, &heap);
  for (u32 i = 0; i < CLEARS; i++) {
    hidden[i] = buffer(D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_DEST); back[i] = buffer(D3D12_HEAP_TYPE_READBACK, 0, D3D12_RESOURCE_STATE_COPY_DEST);
    ID3D12GraphicsCommandList_CopyBufferRegion(list, hidden[i], 0, fill, 0, BYTES); barrier(hidden[i], D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    clear(&clears[i], cpu_heap, CLEARS + i, hidden[i]); barrier(hidden[i], D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
    ID3D12GraphicsCommandList_CopyBufferRegion(list, back[i], 0, hidden[i], 0, BYTES);
  }
  run();
  for (u32 i = 0; i < CLEARS; i++) checked(&clears[i], mapped(back[i]), " gpu");

  // command signatures, and two dispatches
  ID3D12CommandSignature *draw = 0, *indexed = 0, *dispatch = 0, *less = 0;
  check(signature(D3D12_INDIRECT_ARGUMENT_TYPE_DRAW, 16, &draw), "CreateCommandSignature (draw)");
  check(signature(D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED, 20, &indexed), "CreateCommandSignature (indexed draw)");
  check(signature(D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH, 16, &dispatch), "CreateCommandSignature (dispatch)");
  printf("lists: three command signatures; one of 16 bytes for an indexed draw: 0x%08lx\n", (unsigned long)signature(D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED, 16, &less));
  D3D12_DESCRIPTOR_RANGE range = {D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 4, 0, 0, 0}; D3D12_ROOT_PARAMETER param = {.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE, .DescriptorTable = {1, &range}, .ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL};
  D3D12_ROOT_SIGNATURE_DESC rd = {1, &param, 0, 0, D3D12_ROOT_SIGNATURE_FLAG_NONE}; ID3DBlob *blob, *errors = 0; ID3D12RootSignature *rs;
  check(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors), "D3D12SerializeRootSignature");
  check(ID3D12Device_CreateRootSignature(dev, 0, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob), &IID_ID3D12RootSignature, (void **)&rs), "CreateRootSignature");
  ID3D12PipelineState *count = counting(rs, 1, 0), *beside = counting(rs, 3, 1);
  ID3D12Resource *args = buffer(D3D12_HEAP_TYPE_UPLOAD, 0, D3D12_RESOURCE_STATE_GENERIC_READ), *counted = buffer(D3D12_HEAP_TYPE_CUSTOM, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
  static const u32 groups[] = {2, 1, 1, 99, 3, 2, 1, 99}; memcpy(mapped(args) + 8, groups, sizeof groups); memset(mapped(counted), 0, BYTES);   // (the 4th word of each is past its command)
  D3D12_UNORDERED_ACCESS_VIEW_DESC ud = {.Format = DXGI_FORMAT_R32_TYPELESS, .ViewDimension = D3D12_UAV_DIMENSION_BUFFER, .Buffer = {69, 4, 0, 0, D3D12_BUFFER_UAV_FLAG_RAW}};   // (from the 70th word: no multiple of 256 bytes)
  ID3D12Device_CreateUnorderedAccessView(dev, counted, 0, &ud, cpu_at(heap, 15));
  ID3D12GraphicsCommandList_SetDescriptorHeaps(list, 1, &heap); ID3D12GraphicsCommandList_SetPipelineState(list, count);
  ID3D12GraphicsCommandList_SetComputeRootSignature(list, rs); ID3D12GraphicsCommandList_SetComputeRootDescriptorTable(list, 0, gpu_at(15));
  ID3D12GraphicsCommandList_ExecuteIndirect(list, dispatch, 2, args, 32, 0, 0);
  run();
  u32 others = 0; for (u32 i = 0; i < BYTES / 4; i++) others += i != 69 && mapped(counted)[i];
  printf("lists: gpu dispatches from a buffer, 2 and 6 groups: %u counted, %u other words written\n", mapped(counted)[69], others);
  // two views of one buffer side by side (words 100 to 189, and 190 on), a view of no buffer, one of no texture
  ud.Buffer.FirstElement = 100; ud.Buffer.NumElements = 90; ID3D12Device_CreateUnorderedAccessView(dev, counted, 0, &ud, cpu_at(heap, 19));
  ud.Buffer.FirstElement = 190; ud.Buffer.NumElements = 1; ID3D12Device_CreateUnorderedAccessView(dev, counted, 0, &ud, cpu_at(heap, 20));
  ID3D12Device_CreateUnorderedAccessView(dev, 0, 0, &ud, cpu_at(heap, 21));
  D3D12_UNORDERED_ACCESS_VIEW_DESC none = {.Format = DXGI_FORMAT_R32_UINT, .ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D}; ID3D12Device_CreateUnorderedAccessView(dev, 0, 0, &none, cpu_at(heap, 22));
  memset(mapped(counted), 0, BYTES);
  ID3D12GraphicsCommandList_SetDescriptorHeaps(list, 1, &heap); ID3D12GraphicsCommandList_SetPipelineState(list, beside);
  ID3D12GraphicsCommandList_SetComputeRootSignature(list, rs); ID3D12GraphicsCommandList_SetComputeRootDescriptorTable(list, 0, gpu_at(19));
  ID3D12GraphicsCommandList_Dispatch(list, 3, 1, 1); ID3D12GraphicsCommandList_Dispatch(list, 1, 2, 1);
  run();
  others = 0; for (u32 i = 0; i < BYTES / 4; i++) others += i != 100 && i != 190 && mapped(counted)[i];
  printf("lists: gpu two views side by side, and two of nothing: %u and %u counted, %u other words written\n", mapped(counted)[100], mapped(counted)[190], others);

  // typed views side by side (elements 300 to 409, and 410 on), and a raw view that is asked its size, of 11 words
  D3D12_UNORDERED_ACCESS_VIEW_DESC ty = {.Format = DXGI_FORMAT_R32_UINT, .ViewDimension = D3D12_UAV_DIMENSION_BUFFER, .Buffer = {300, 110, 0, 0, 0}};
  ID3D12Device_CreateUnorderedAccessView(dev, counted, 0, &ty, cpu_at(heap, 23)); ty.Buffer.FirstElement = 410; ty.Buffer.NumElements = 7; ID3D12Device_CreateUnorderedAccessView(dev, counted, 0, &ty, cpu_at(heap, 24));
  ud.Buffer.FirstElement = 77; ud.Buffer.NumElements = 11; ID3D12Device_CreateUnorderedAccessView(dev, counted, 0, &ud, cpu_at(heap, 25));
  memset(mapped(counted), 0, BYTES);
  ID3D12GraphicsCommandList_SetDescriptorHeaps(list, 1, &heap); ID3D12GraphicsCommandList_SetPipelineState(list, typed_and_sized(rs));
  ID3D12GraphicsCommandList_SetComputeRootSignature(list, rs); ID3D12GraphicsCommandList_SetComputeRootDescriptorTable(list, 0, gpu_at(23));
  ID3D12GraphicsCommandList_Dispatch(list, 1, 1, 1);
  run();
  others = 0; for (u32 i = 0; i < BYTES / 4; i++) others += i != 300 && i != 410 && i != 77 && mapped(counted)[i];
  printf("lists: gpu typed views side by side: %u and %u; a view's size: %u bytes; %u other words written\n", mapped(counted)[300], mapped(counted)[410], mapped(counted)[77], others);

  // the slices of a depth buffer: each cleared through its own view, all through one, all through a view without a description
  D3D12_CLEAR_VALUE cv = {.Format = DXGI_FORMAT_D32_FLOAT, .DepthStencil = {1, 0}};
  ID3D12Resource *depth = layers(DXGI_FORMAT_D32_FLOAT, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL, D3D12_RESOURCE_STATE_DEPTH_WRITE, &cv);
  D3D12_DESCRIPTOR_HEAP_DESC zd = {D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 5, 0, 0}; ID3D12DescriptorHeap *dsvs; check(ID3D12Device_CreateDescriptorHeap(dev, &zd, &IID_ID3D12DescriptorHeap, (void **)&dsvs), "CreateDescriptorHeap (depth)");
  UINT dstep = ID3D12Device_GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_DSV); D3D12_CPU_DESCRIPTOR_HANDLE d0 = ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(dsvs);
  u32 t[3]; float z[3]; static const D3D12_RECT all = {0, 0, 4, 4};
  for (u32 i = 0; i < 5; i++) {   // (3: the three slices; 4: no description)
    D3D12_DEPTH_STENCIL_VIEW_DESC v = {.Format = DXGI_FORMAT_D32_FLOAT, .ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DARRAY, .Texture2DArray = {0, i < 3 ? i : 0, i < 3 ? 1 : 3}};
    ID3D12Device_CreateDepthStencilView(dev, depth, i < 4 ? &v : 0, (D3D12_CPU_DESCRIPTOR_HANDLE){d0.ptr + i * dstep});
  }
  for (u32 i = 0; i < 3; i++) ID3D12GraphicsCommandList_ClearDepthStencilView(list, ((D3D12_CPU_DESCRIPTOR_HANDLE){d0.ptr + i * dstep}), D3D12_CLEAR_FLAG_DEPTH, 0.25f * (float)(i + 1), 0, 0, 0);
  first_texels(depth, DXGI_FORMAT_D32_FLOAT, D3D12_RESOURCE_STATE_DEPTH_WRITE, t); memcpy(z, t, sizeof z);
  printf("lists: gpu depth of three slices, cleared to 0.25, 0.50, 0.75: %.2f %.2f %.2f\n", z[0], z[1], z[2]);
  ID3D12GraphicsCommandList_ClearDepthStencilView(list, ((D3D12_CPU_DESCRIPTOR_HANDLE){d0.ptr + 3 * dstep}), D3D12_CLEAR_FLAG_DEPTH, 0.5f, 0, 1, &all);   // (a rectangle over all of it)
  first_texels(depth, DXGI_FORMAT_D32_FLOAT, D3D12_RESOURCE_STATE_DEPTH_WRITE, t); memcpy(z, t, sizeof z);
  printf("lists: gpu depth of three slices, cleared to 0.50 through one view: %.2f %.2f %.2f\n", z[0], z[1], z[2]);
  ID3D12GraphicsCommandList_ClearDepthStencilView(list, ((D3D12_CPU_DESCRIPTOR_HANDLE){d0.ptr + 4 * dstep}), D3D12_CLEAR_FLAG_DEPTH, 0.125f, 0, 0, 0);
  first_texels(depth, DXGI_FORMAT_D32_FLOAT, D3D12_RESOURCE_STATE_DEPTH_WRITE, t); memcpy(z, t, sizeof z);
  printf("lists: gpu depth of three slices, cleared to 0.125 without a description: %.3f %.3f %.3f\n", z[0], z[1], z[2]);
  // two parts of the last two slices: rows 1 to 3 of columns 1 and 2, and a corner whose rectangle goes past the edge
  static const D3D12_RECT parts[2] = {{1, 1, 3, 4}, {3, -2, 9, 1}}; static const float quarter = 0.25f, eighth = 0.125f; u32 fq, fe; memcpy(&fq, &quarter, 4); memcpy(&fe, &eighth, 4);
  ID3D12GraphicsCommandList_ClearDepthStencilView(list, ((D3D12_CPU_DESCRIPTOR_HANDLE){d0.ptr + 1 * dstep}), D3D12_CLEAR_FLAG_DEPTH, 0.25f, 0, 2, parts);
  ID3D12GraphicsCommandList_ClearDepthStencilView(list, ((D3D12_CPU_DESCRIPTOR_HANDLE){d0.ptr + 2 * dstep}), D3D12_CLEAR_FLAG_DEPTH, 0.25f, 0, 1, parts);
  first_texels(depth, DXGI_FORMAT_D32_FLOAT, D3D12_RESOURCE_STATE_DEPTH_WRITE, t);
  printf("lists: gpu depth, parts of two slices cleared to 0.25: %s | %s | %s\n", rows(0, fq, fe), rows(1, fq, fe), rows(2, fq, fe));

  // a render target of three slices: all of them without a description, then the last two through one view
  static const float red[4] = {1, 0, 0.2f, 1}, green[4] = {0, 1, 0, 1}; D3D12_CLEAR_VALUE rv = {.Format = DXGI_FORMAT_R8G8B8A8_UNORM, .Color = {1, 0, 0.2f, 1}};
  ID3D12Resource *colour = layers(DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, D3D12_RESOURCE_STATE_RENDER_TARGET, &rv);
  D3D12_DESCRIPTOR_HEAP_DESC td = {D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 2, 0, 0}; ID3D12DescriptorHeap *rtvs; check(ID3D12Device_CreateDescriptorHeap(dev, &td, &IID_ID3D12DescriptorHeap, (void **)&rtvs), "CreateDescriptorHeap (colour)");
  D3D12_CPU_DESCRIPTOR_HANDLE whole = ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(rtvs), two = {whole.ptr + ID3D12Device_GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV)};
  D3D12_RENDER_TARGET_VIEW_DESC last = {.Format = DXGI_FORMAT_R8G8B8A8_UNORM, .ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DARRAY, .Texture2DArray = {0, 1, 2, 0}};
  ID3D12Device_CreateRenderTargetView(dev, colour, 0, whole); ID3D12Device_CreateRenderTargetView(dev, colour, &last, two);
  ID3D12GraphicsCommandList_ClearRenderTargetView(list, whole, red, 0, 0);
  first_texels(colour, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_STATE_RENDER_TARGET, t);
  printf("lists: gpu colour of three slices, cleared without a description: %08x %08x %08x\n", t[0], t[1], t[2]);
  ID3D12GraphicsCommandList_ClearRenderTargetView(list, two, green, 1, &all);
  first_texels(colour, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_STATE_RENDER_TARGET, t);
  printf("lists: gpu colour, the last two cleared through one view: %08x %08x %08x\n", t[0], t[1], t[2]);
  static const float blue[4] = {0, 0, 1, 1};
  ID3D12GraphicsCommandList_ClearRenderTargetView(list, two, blue, 2, parts);
  first_texels(colour, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_STATE_RENDER_TARGET, t);
  printf("lists: gpu colour, parts of the last two: %s | %s | %s\n", rows(0, 0xffff0000, 0xff3300ff), rows(1, 0xffff0000, 0xff00ff00), rows(2, 0xffff0000, 0xff00ff00));

  // more rectangles than one command of a list holds: 20,000, all of them the second texel of the first row but the last
  static D3D12_RECT many[20000]; for (u32 i = 0; i < 20000; i++) many[i] = i < 19999 ? (D3D12_RECT){1, 0, 2, 1} : (D3D12_RECT){2, 3, 3, 4};
  ID3D12GraphicsCommandList_ClearRenderTargetView(list, two, red, 20000, many);
  first_texels(colour, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_STATE_RENDER_TARGET, t);
  printf("lists: gpu colour, 20000 rectangles: %s | %s\n", rows(1, 0xff3300ff, 0xff00ff00), rows(2, 0xff3300ff, 0xff00ff00));

  // an unordered access view of three slices without a description; then a rectangle that is all of it
  static const u32 sevens[4] = {7, 0, 0, 0}, nines[4] = {9, 0, 0, 0};
  ID3D12Resource *numbers = layers(DXGI_FORMAT_R32_UINT, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, 0);
  ID3D12Device_CreateUnorderedAccessView(dev, numbers, 0, 0, cpu_at(heap, 14)); ID3D12Device_CreateUnorderedAccessView(dev, numbers, 0, 0, cpu_at(cpu_heap, 14));
  ID3D12GraphicsCommandList_SetDescriptorHeaps(list, 1, &heap); ID3D12GraphicsCommandList_ClearUnorderedAccessViewUint(list, gpu_at(14), cpu_at(cpu_heap, 14), numbers, sevens, 0, 0);
  first_texels(numbers, DXGI_FORMAT_R32_UINT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, t);
  printf("lists: gpu numbers of three slices, cleared without a description: %u %u %u\n", t[0], t[1], t[2]);
  ID3D12GraphicsCommandList_SetDescriptorHeaps(list, 1, &heap); ID3D12GraphicsCommandList_ClearUnorderedAccessViewUint(list, gpu_at(14), cpu_at(cpu_heap, 14), numbers, nines, 1, &all);
  first_texels(numbers, DXGI_FORMAT_R32_UINT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, t);
  printf("lists: gpu numbers of three slices, cleared by a rectangle over all of it: %u %u %u\n", t[0], t[1], t[2]);

  drawn_levels();
  dispatched_levels();
  moving_constants();
  read_back();

  // the adapter's memory budget, and the event for when it changes
  IDXGIFactory1 *factory; IDXGIAdapter1 *a1; IDXGIAdapter3 *a3; DWORD cookie = 0; HANDLE changed = CreateEventA(0, FALSE, FALSE, 0); DXGI_QUERY_VIDEO_MEMORY_INFO info = {0};
  check(CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&factory), "CreateDXGIFactory1"); check(IDXGIFactory1_EnumAdapters1(factory, 0, &a1), "EnumAdapters1");
  check(IDXGIAdapter1_QueryInterface(a1, &IID_IDXGIAdapter3, (void **)&a3), "QueryInterface (IDXGIAdapter3)");
  check(IDXGIAdapter3_QueryVideoMemoryInfo(a3, 0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info), "QueryVideoMemoryInfo");
  check(IDXGIAdapter3_RegisterVideoMemoryBudgetChangeNotificationEvent(a3, changed, &cookie), "RegisterVideoMemoryBudgetChangeNotificationEvent");
  printf("lists: a memory budget%s, its event%s; without a cookie: 0x%08lx\n", info.Budget ? "" : " of 0", cookie ? " with a cookie" : " without a cookie", (unsigned long)IDXGIAdapter3_RegisterVideoMemoryBudgetChangeNotificationEvent(a3, changed, 0));
  IDXGIAdapter3_UnregisterVideoMemoryBudgetChangeNotification(a3, cookie);
  printf("lists: done\n");
  return 0;
}
