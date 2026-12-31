// SPDX-License-Identifier: GPL-2.0-or-later
// D3D12 and D3D12.X, the front end: COM objects whose methods answer on the calling thread, command lists
// recorded into words, and one ordered ring of records (rt/d3d12_cmd.h) that a GPU back end consumes
// (web/gpu/backend.js in the browser, web/gpu/null.js in Node). Nothing here waits for the GPU except
// fences, and they wait on words the back end writes.
//
// Two flavours of the same objects: a device from D3D12CreateDevice has the PC vtables (d3d12.h order,
// rt/gdk/d3d12_layout.gen.h); one from D3D12XboxCreateDevice has the console's, whose differences follow
// XCL's findings on retail apps (github.com/ivall/xcl, GPL-2.0): the command list's methods from
// SetDescriptorHeaps on sit 4 slots later, the device's extensions start at #44 (frame clock #78-#80),
// the queue's PresentX is #30, and descriptor heaps return their start handles in RAX.
#include <time.h>
#include "rt.h"
#include "d3d12_cmd.h"
#include "private_data.h"
#include "d3d12_layout.gen.h"
#include "input.h"

#include "d3d12.h"
static const char *const cls_name[C_COUNT] = {"Device", "CommandQueue", "CommandAllocator", "CommandList", "Fence", "Resource", "DescriptorHeap", "RootSignature", "PipelineState", "Heap", "QueryHeap", "CommandSignature", "StateObject", "StateObjectProperties"};
static Device *the_device[2]; // [console]
static u32 next_id = 1;
static pthread_mutex_t d3d_lock = PTHREAD_MUTEX_INITIALIZER;

// ---- fences: the back end writes `completed`, then bumps the epoch word and wakes its waiters ----
static u64 fence_value(Fence *f) { return __atomic_load_n(&f->completed, __ATOMIC_ACQUIRE); }
static void epoch_bump(void) { gpu_open(); __atomic_fetch_add(&ring[GPU_H_EPOCH], 1, __ATOMIC_ACQ_REL); __builtin_wasm_memory_atomic_notify((int *)&ring[GPU_H_EPOCH], 0x7FFFFFFF); }
static void fence_wait(Fence *f, u64 v) {
  gpu_open();
  while (fence_value(f) < v) {
    u32 e = __atomic_load_n(&ring[GPU_H_EPOCH], __ATOMIC_ACQUIRE);
    if (fence_value(f) >= v) break;
    __builtin_wasm_memory_atomic_wait32((int *)&ring[GPU_H_EPOCH], (int)e, 100000000);
  }
}
// SetEventOnCompletion with an event: one helper thread sets the events whose values were reached
typedef struct Waiter { Fence *f; u64 value, event; struct Waiter *next; } Waiter;
static Waiter *waiters; static int waiter_thread;
static pthread_mutex_t waiter_lock = PTHREAD_MUTEX_INITIALIZER;
static void set_event(u64 h) {
  Object *o = rt_handle_get(h); if (!o) return;
  pthread_mutex_lock(&rt_wait_lock); o->signaled = 1; rt_signal(); pthread_mutex_unlock(&rt_wait_lock);
}
static void *waiter_main(void *arg) {
  (void)arg;
  for (;;) {
    u32 e = __atomic_load_n(&ring[GPU_H_EPOCH], __ATOMIC_ACQUIRE);
    pthread_mutex_lock(&waiter_lock); int fired = 0;
    for (Waiter **pw = &waiters; *pw;) {
      Waiter *w = *pw;
      if (fence_value(w->f) >= w->value) { *pw = w->next; set_event(w->event); free(w); fired++; } else pw = &w->next;
    }
    pthread_mutex_unlock(&waiter_lock);
    if (fired) rt_clock_host_pending(-fired);
    __builtin_wasm_memory_atomic_wait32((int *)&ring[GPU_H_EPOCH], (int)e, 100000000);
  }
  return 0;
}

// ---- vtables ----
static int parse_guid(const char *s, u8 out[16]) {
  unsigned a, b, c2, d[8];
  if (sscanf(s, "%8x-%4x-%4x-%2x%2x-%2x%2x%2x%2x%2x%2x", &a, &b, &c2, &d[0], &d[1], &d[2], &d[3], &d[4], &d[5], &d[6], &d[7]) != 11) return 0;
  memcpy(out, &a, 4); u16 bb = (u16)b, cc = (u16)c2; memcpy(out + 4, &bb, 2); memcpy(out + 6, &cc, 2);
  for (int i = 0; i < 8; i++) out[8 + i] = (u8)d[i];
  return 1;
}
static const D3dLayout *layout_of(int cls) { for (unsigned i = 0; i < sizeof d3d_layouts / sizeof d3d_layouts[0]; i++) if (!strcmp(d3d_layouts[i].cls, cls_name[cls])) return &d3d_layouts[i]; return 0; }
// the function for method `m` of class `cls`: "<Class>_<m>", then "Object_<m>", else a named stub
static u64 method(int cls, const char *iface, const char *m) {
  char n[160]; snprintf(n, sizeof n, "%s_%s", cls_name[cls], m);
  u64 a = rt_dynamic_import("d3d12", n);
  if (!a) { snprintf(n, sizeof n, "Object_%s", m); a = rt_dynamic_import("d3d12", n); }
  if (!a) { snprintf(n, sizeof n, "d3d12.dll!%s::%s", iface, m); a = rt_stub_import(n); }
  return a;
}
// console slots that are not the PC's: (slot, PC method name, or our own console method)
typedef struct { int slot; const char *name; } Slot;
// (every other console slot is a named stub that logs and returns 0, as XCL answers extensions it does not model)
static const Slot device_x[] = {{44, "CreatePlacedResourceX"}, {48, "CreateCommandQueueX"}, {52, "SetDebugFlagsX"}, {55, "CreateDerivedPipelineStateX"},
  {56, "SerializePipelineStateX"}, {60, "CreateGraphicsPipelineStateX"}, {73, "CreateCommandListX"}, {74, "RegisterPagePoolX"}, {75, "UnregisterPagePoolX"},
  {76, "CreateCommittedResource"}, {78, "SetFrameIntervalX"}, {79, "ScheduleFrameEventX"}, {80, "WaitFrameEventX"}, {81, "GetFrameStatisticsX"}, {0, 0}};
static const Slot queue_x[] = {{23, "SignalX"}, {30, "PresentX"}, {0, 0}};
static const Slot list_x[] = {{60, "CopyMemoryToMemoryX"}, {61, "FillMemoryWith32BitValueX"}, {69, "Write32BitValueBottomOfPipeX"}, {70, "Write64BitValueBottomOfPipeX"},
  {71, "Wait32BitValueX"}, {72, "Wait64BitValueX"}, {81, "DrawIndexedX"}, {89, "Write64BitValueTopOfPipeX"}, {93, "KickoffX"}, {94, "RSSetDepthBiasX"},
  {146, "UavBarrierX"}, {148, "AllocateUploadMemoryX"}, {0, 0}};
// flavour: 0 PC, 1 console, 2 the console's DMA (copy) list, whose vtable has the copies right after Reset
static u64 vtables[C_COUNT][3];
static u64 vtable(int cls, int flavour) {
  if (vtables[cls][flavour]) return vtables[cls][flavour];
  int console = flavour != 0;
  const D3dLayout *l = layout_of(cls);
  unsigned n = l->count, total = n;
  if (console) total = cls == C_DEVICE ? 128 : cls == C_LIST ? (flavour == 2 ? 16 : 160) : cls == C_QUEUE ? 40 : n;
  u64 *vt = calloc(total, 8);
  char ext[96];
  for (unsigned i = 0; i < total; i++) {
    int pc = (int)i;
    if (flavour == 2) pc = i < 11 ? (int)i : i <= 14 ? (int)i + 4 : -1; // Close #9, Reset #10, CopyBufferRegion #11 ... CopyTiles #14
    else if (console && cls == C_LIST) { // XCL's console_remap: console slot -> PC slot
      if (i >= 28 && i <= 31) pc = (int)i + 24;
      else if (i >= 32 && i <= 55) pc = (int)i - 4;
      else if (i >= 56 && i <= 59) pc = (int)i;
      else if (i >= 104 && i <= 109) pc = (int)i - 44;
      else if (i == 124) pc = 77; else if (i == 125) pc = 78;
      else if (i >= 60) pc = -1;
    }
    if (console && cls == C_DEVICE && i >= 44) pc = -1;
    if (console && cls == C_QUEUE && i >= 19) pc = -1;
    const char *name = pc >= 0 && (unsigned)pc < n ? l->methods[pc] : 0;
    const Slot *ov = flavour != 1 ? 0 : cls == C_DEVICE ? device_x : cls == C_QUEUE ? queue_x : cls == C_LIST ? list_x : 0;
    for (; ov && ov->name; ov++) if (ov->slot == (int)i) name = ov->name;
    if (name) vt[i] = method(cls, l->iface, name);
    else { snprintf(ext, sizeof ext, "d3d12_xs.dll!%sX::#%u", l->iface, i); vt[i] = rt_stub_import(ext); }
  }
  return vtables[cls][flavour] = (uptr)vt;
}
static void *obj_new(int cls, size_t size, int flavour) {
  Obj *o = aligned_alloc(16, (size + 15) & ~15ul); memset(o, 0, size);
  o->vtbl = vtable(cls, flavour); o->magic = OMAGIC; o->cls = (u32)cls; o->refs = 1; o->console = flavour != 0;
  pthread_mutex_lock(&d3d_lock); o->id = next_id++; pthread_mutex_unlock(&d3d_lock);
  return o;
}
void *d3d12_new(int cls, size_t size, int console) { return obj_new(cls, size, console); }
Obj *d3d12_obj(u64 p) { Obj *o = (Obj *)GP(p); return p && o->magic == OMAGIC ? o : 0; }
u32 d3d12_id_of(u64 p) { Obj *o = d3d12_obj(p); return o ? o->id : 0; }
// the resources alive, by id: a view's descriptor says no more of its resource
static Resource *by_id[1024];
static void listed(Resource *r, int on) {
  pthread_mutex_lock(&d3d_lock); Resource **p = &by_id[r->o.id % 1024];
  if (on) { r->next = *p; *p = r; } else { while (*p && *p != r) p = &(*p)->next; if (*p) *p = r->next; }
  pthread_mutex_unlock(&d3d_lock);
}
static Resource *resource_of(u32 id) {
  pthread_mutex_lock(&d3d_lock); Resource *r = by_id[id % 1024]; while (r && r->o.id != id) r = r->next;
  pthread_mutex_unlock(&d3d_lock); return r;
}
#define THIS(T) T *self = (T *)GP(ARG(0))
// a use of a method that is not done here: SW_STRICT=1 stops, as at a method that is not there (rt/process.c); else said once
#define unanswered(...) do { static int told; const char *e = getenv("SW_STRICT"); \
  if (e && *e == '1') rt_fatal("d3d12: not implemented: " __VA_ARGS__); if (!told++) rt_log("d3d12: not implemented: " __VA_ARGS__); } while (0)
static int iid_is(u64 riid, const char *s) { u8 g[16]; return riid && parse_guid(s, g) && !memcmp((void *)GP(riid), g, 16); }
static int has_iid(int cls, u64 riid) {
  const D3dLayout *l = layout_of(cls);
  for (unsigned i = 0; i < l->iid_count; i++) if (iid_is(riid, l->iids[i])) return 1;
  return 0;
}
int d3d12_has_iid(int cls, u64 riid) { return has_iid(cls, riid); }
// hands out `o` through (riid, ppv) as QueryInterface does
u32 d3d12_give(Obj *o, u64 riid, u64 ppv) {
  if (!ppv) return S_FALSE;
  if (riid && !has_iid((int)o->cls, riid)) { M64(ppv) = 0; return E_NOINTERFACE; }
  M64(ppv) = (uptr)o; return S_OK;
}

// ---- IUnknown, ID3D12Object, ID3D12DeviceChild ----
u64 rt_dxgi_device(u64 d3d_device); // dxgi.c: the device's IDXGIDevice
int rt_d3d12_is_device_iid(u64 riid) { return has_iid(C_DEVICE, riid); }
IMP(d3d12, Object_QueryInterface) {
  Obj *o = d3d12_obj(ARG(0));
  // (a pipeline's properties are the pipeline by every other interface, IUnknown too: that says which objects are one)
  if (o && o->cls == C_STATEPROPS && d3d12_state_other(o, ARG(1), ARG(2))) { RET(S_OK); return; }
  if (o && has_iid((int)o->cls, ARG(1))) { __atomic_add_fetch(&d3d12_state_whole(o)->refs, 1, __ATOMIC_RELAXED); M64(ARG(2)) = ARG(0); RET(S_OK); return; }
  // a raytracing pipeline's properties, and back: two interfaces of one object (d3d12_rays.c)
  if (o && o->cls == C_STATEOBJ && d3d12_state_other(o, ARG(1), ARG(2))) { RET(S_OK); return; }
  // IDXGIDevice, IDXGIDevice1..4: the display side of the device (dxgi.c)
  if (o && o->cls == C_DEVICE && (iid_is(ARG(1), "54ec77fa-1377-44e6-8c32-88fd5f44c84c") || iid_is(ARG(1), "77db970f-6276-48ba-ba28-070143b4392c") || iid_is(ARG(1), "05008617-fbfd-4051-a790-144884b4f6a9") || iid_is(ARG(1), "6007896c-3244-4afd-bf18-a6d3beda5023") || iid_is(ARG(1), "95b4f95f-d8da-4ca4-9ee6-3b76d5968a10"))) {
    M64(ARG(2)) = rt_dxgi_device(ARG(0)); RET(S_OK); return; }
  if (rt_trace) { u8 *g = (u8 *)GP(ARG(1)); rt_log("d3d12: %s QueryInterface %02x%02x%02x%02x-...: no", o ? cls_name[o->cls] : "?", g[3], g[2], g[1], g[0]); }
  if (ARG(2)) M64(ARG(2)) = 0;
  RET(E_NOINTERFACE);
}
// (counted atomically: an app lets its objects go on whatever thread it is, two at once for one of them)
IMP(d3d12, Object_AddRef) { Obj *o = d3d12_state_whole(d3d12_obj(ARG(0))); RET(o ? __atomic_add_fetch(&o->refs, 1, __ATOMIC_RELAXED) : 1); }
// The memory of a PC buffer the CPU sees, once its buffer is gone: the back end may still have lists to read that name it, so
// it is given back when it has passed the record that says so. (Until 2026-12-31 it never was: Unreal Engine makes and
// lets go of upload buffers for all it loads.) The console's is its own allocator's, an app's own memory is the app's
typedef struct Gone { struct Gone *next; u64 at; u32 past; } Gone;
static Gone *gone_first, **gone_last = &gone_first;
static void memory_back(void) {   // (in the order they went: the first that is not passed ends it)
  Gone *l = 0, **e = &l;
  pthread_mutex_lock(&d3d_lock);
  while (gone_first && rt_gpu_settled_past(gone_first->past)) { Gone *g = gone_first; if (!(gone_first = g->next)) gone_last = &gone_first; g->next = 0; *e = g; e = &g->next; }
  pthread_mutex_unlock(&d3d_lock);
  while (l) { Gone *g = l; l = g->next; free((void *)GP(g->at)); free(g); }
}
static void memory_gone(Resource *r) {
  if (!r->o.console && r->dim == 1 && r->backing && r->owns) {
    Gone *g = malloc(sizeof *g); g->next = 0; g->at = r->backing; g->past = rt_gpu_head(); r->backing = 0;
    pthread_mutex_lock(&d3d_lock); *gone_last = g; gone_last = &g->next; pthread_mutex_unlock(&d3d_lock);
  }
  memory_back();
}
IMP(d3d12, Object_Release) {
  Obj *o = d3d12_state_whole(d3d12_obj(ARG(0))); if (!o) { RET(0); return; }
  s32 r = __atomic_sub_fetch(&o->refs, 1, __ATOMIC_ACQ_REL);
  if (r == 0) { rt_privates_gone(o); rt_private_release(c); }
  if (r == 0 && o->cls == C_RESOURCE) { listed((Resource *)o, 0); u32 w = o->id; rec_words(GPU_R_DESTROY, &w, 1); memory_gone((Resource *)o); }
  RET(r < 0 ? 0 : r);
}
// (rt/private_data.c; an interface kept so is counted by its own AddRef and Release, ours or the app's)
IMP(d3d12, Object_GetPrivateData) { rt_private_get(c, 0); }
IMP(d3d12, Object_SetPrivateData) { rt_private_set(c, 0, 0); }
IMP(d3d12, Object_SetPrivateDataInterface) { rt_private_set(c, 1, 0); }
IMP(d3d12, Object_SetName) { RET(S_OK); }
IMP(d3d12, Object_GetDevice) { Obj *o = d3d12_obj(ARG(0)); Device *d = the_device[o && o->console]; RET(d ? d3d12_give(&d->o, ARG(1), ARG(2)) : E_INVALIDARG); if (d) d->o.refs++; }

// ---- device creation ----
// d3d12.lib imports these two by ordinal
ALIAS(d3d12, "#101", D3D12CreateDevice, -1);
ALIAS(d3d12, "#102", D3D12GetDebugInterface, -1);
Device *d3d12_device(int console) {
  if (!the_device[console]) {
    the_device[console] = obj_new(C_DEVICE, sizeof(Device), console);
    rt_log("d3d12: %s device created", console ? "console (D3D12.X)" : "PC");
  }
  return the_device[console];
}
IMP(d3d12, D3D12CreateDevice) { // (adapter, minimum feature level, riid, ppv): ppv null asks whether it would work
  if (rt_gpu_lost()) { if (ARG(3)) M64(ARG(3)) = 0; RET(0x887A0005u); return; }   // DXGI_ERROR_DEVICE_REMOVED: there is no other
  if (!ARG(3)) { RET(S_FALSE); return; }
  Device *d = d3d12_device(0); d->o.refs++; RET(d3d12_give(&d->o, ARG(2), ARG(3)));
}
IMP(d3d12_xs, D3D12XboxCreateDevice) { // (adapter, D3D12XBOX_CREATE_DEVICE_PARAMETERS*, riid, ppv)
  if (ARG(1)) rt_log("d3d12: D3D12XboxCreateDevice (SDK version 0x%x)", M32(ARG(1)));
  Device *d = d3d12_device(1); d->o.refs++; RET(d3d12_give(&d->o, ARG(2), ARG(3)));
}
IMP(d3d12, D3D12GetDebugInterface) { if (ARG(1)) M64(ARG(1)) = 0; RET(E_NOINTERFACE); }
IMP(d3d12_xs, D3D12GetDebugInterface) { if (ARG(1)) M64(ARG(1)) = 0; RET(E_NOINTERFACE); }
// d3d12_xs.dll's D3D12CreateDevice: the console device, as XCL's d3d12_xs hands it out
IMP(d3d12_xs, D3D12CreateDevice) { if (!ARG(3)) { RET(S_FALSE); return; } Device *d = d3d12_device(1); d->o.refs++; RET(d3d12_give(&d->o, ARG(2), ARG(3))); }

// ---- ID3DBlob ----
typedef struct { u64 vtbl; u32 magic; s32 refs; u64 data, size; } Blob;
#define BMAGIC 0x424C4F42u
static u64 blob_vt;
u64 rt_blob_new(const void *data, u64 size) {
  static const char *const names[] = {"QueryInterface", "AddRef", "Release", "GetBufferPointer", "GetBufferSize"};
  if (!blob_vt) blob_vt = rt_com_vtable("d3d12", "Blob_", names, 5);
  Blob *b = calloc(1, sizeof *b); b->vtbl = blob_vt; b->magic = BMAGIC; b->refs = 1;
  b->data = (uptr)malloc(size ? size : 1); memcpy((void *)GP(b->data), data, size); b->size = size;
  return (uptr)b;
}
IMP(d3d12, Blob_QueryInterface) { Blob *b = (Blob *)GP(ARG(0)); b->refs++; M64(ARG(2)) = ARG(0); RET(S_OK); }
IMP(d3d12, Blob_AddRef) { Blob *b = (Blob *)GP(ARG(0)); RET(++b->refs); }
IMP(d3d12, Blob_Release) { Blob *b = (Blob *)GP(ARG(0)); s32 r = --b->refs; if (!r) { free((void *)GP(b->data)); b->magic = 0; free(b); } RET(r < 0 ? 0 : r); }
IMP(d3d12, Blob_GetBufferPointer) { RET(((Blob *)GP(ARG(0)))->data); }
IMP(d3d12, Blob_GetBufferSize) { RET(((Blob *)GP(ARG(0)))->size); }

// D3D12SerializeRootSignature(desc, version, &blob, &errors) and D3D12SerializeVersionedRootSignature({version, desc},
// &blob, &errors): the description as RTS0 bytes. Version 2 (1.1) has flags in its tables' ranges, before the offset, and
// in its root descriptors; version 3 (1.2) has them in its static samplers too
static void put32(u8 **p, u32 v) { memcpy(*p, &v, 4); *p += 4; }
static void serialize_root(Cpu *c, u32 version, u64 d, u64 blob, u64 errors) {
  if (errors) M64(errors) = 0;
  if (version < 1 || version > 3) { rt_log("d3d12: a root signature of version %u is not known", version); if (blob) M64(blob) = 0; RET(E_INVALIDARG); return; }
  u32 np = M32(d), ns = M32(d + 16), range = version == 1 ? 20 : 24, desc = version == 1 ? 8 : 12, sampler = version == 3 ? 56 : 52; u64 params = M64(d + 8), samplers = M64(d + 24);
  size_t cap = 24 + 12 * np + (size_t)sampler * ns; for (u32 i = 0; i < np; i++) cap += 8 + 12 + (u64)range * (M32(params + 32 * i) == 0 ? M32(params + 32 * i + 8) : 0);
  u8 *buf = calloc(1, cap), *p = buf;
  put32(&p, version); put32(&p, np); put32(&p, 24); put32(&p, ns); put32(&p, 0); put32(&p, M32(d + 32));
  u32 data = 24 + 12 * np;
  for (u32 i = 0; i < np; i++) { // the parameters, their data after them
    u64 q = params + 32 * i; u32 type = M32(q), n = type == 0 ? 8 + range * M32(q + 8) : type == 1 ? 12 : desc;
    put32(&p, type); put32(&p, M32(q + 24)); put32(&p, data);
    u8 *e = buf + data;
    if (type == 0) { u32 k = M32(q + 8); put32(&e, k); put32(&e, data + 8); memcpy(e, (void *)GP(M64(q + 16)), (size_t)range * k); }
    else memcpy(e, (void *)GP(q + 8), n);
    data += n;
  }
  u32 *hdr = (u32 *)buf; hdr[4] = data;
  if (ns) memcpy(buf + data, (void *)GP(samplers), (size_t)sampler * ns);
  data += sampler * ns;
  if (blob) M64(blob) = rt_blob_new(buf, data);
  free(buf);
  RET(S_OK);
}
IMP(d3d12, D3D12SerializeRootSignature) { serialize_root(c, 1, ARG(0), ARG(2), ARG(3)); }
IMP(d3d12_xs, D3D12SerializeRootSignature) { serialize_root(c, 1, ARG(0), ARG(2), ARG(3)); }
IMP(d3d12, D3D12SerializeVersionedRootSignature) { serialize_root(c, M32(ARG(0)), ARG(0) + 8, ARG(1), ARG(2)); }
IMP(d3d12, D3D12EnableExperimentalFeatures) { RET(E_NOINTERFACE); }

// ---- device ----
IMP(d3d12, Device_GetNodeCount) { RET(1); }
IMP(d3d12, Device_CreateCommandQueue) { // (desc, riid, ppv)
  Obj *d = d3d12_obj(ARG(0)); Queue *q = obj_new(C_QUEUE, sizeof(Queue), d->console); q->type = M32(ARG(1));
  RET(d3d12_give(&q->o, ARG(2), ARG(3)));
}
IMP(d3d12, Device_CreateCommandAllocator) { Obj *d = d3d12_obj(ARG(0)); Simple *a = obj_new(C_ALLOCATOR, sizeof(Simple), d->console); RET(d3d12_give(&a->o, ARG(2), ARG(3))); }
IMP(d3d12, Device_CreateCommandList) { // (node mask, type, allocator, initial PSO, riid, ppv)
  Obj *d = d3d12_obj(ARG(0)); List *l = obj_new(C_LIST, sizeof(List), d->console); l->type = (u32)ARG(2);
  if (ARG(4)) { u32 w[2] = {GPU_L_PSO | 1u << 16, d3d12_id_of(ARG(4))}; l->cap = 64; l->w = malloc(4 * l->cap); memcpy(l->w, w, 8); l->n = 2; }
  RET(d3d12_give(&l->o, ARG(5), ARG(6)));
}
// console: CreateCommandQueueX #48 (desc: type first, riid, ppv), CreateCommandListX #73 (desc: type first,
// allocator, PSO, riid, ppv; a DMA list, type 0x10 or its own IID, has the short copy-list vtable)
IMP(d3d12, Device_CreateCommandQueueX) { imp_d3d12_Device_CreateCommandQueue(c); }
IMP(d3d12, Device_CreateCommandListX) {
  Obj *d = d3d12_obj(ARG(0)); u32 type = M32(ARG(1));
  int dma = type == 0x10 || iid_is(ARG(4), "30bc77b9-8379-4b25-95de-b8588c42275d");
  List *l = obj_new(C_LIST, sizeof(List), dma ? 2 : d->console ? 1 : 0); l->type = type;
  if (ARG(3)) { u32 w[2] = {GPU_L_PSO | 1u << 16, d3d12_id_of(ARG(3))}; l->cap = 64; l->w = malloc(4 * l->cap); memcpy(l->w, w, 8); l->n = 2; }
  RET(d3d12_give(&l->o, dma ? 0 : ARG(4), ARG(5)));
}
IMP(d3d12, Device_CreateCommandList1) { // (node mask, type, flags, riid, ppv): created closed
  Obj *d = d3d12_obj(ARG(0)); List *l = obj_new(C_LIST, sizeof(List), d->console); l->type = (u32)ARG(2);
  RET(d3d12_give(&l->o, ARG(4), ARG(5)));
}
static int rays_for(Obj *d) { return d && !d->console && rt_gpu_can(GPU_FEATURE_RAYS); }
// (waves, and 64-bit integers with atomics: what shader model 6.6 asks for)
static int wide_for(Obj *d) { return d && !d->console && rt_gpu_can(GPU_FEATURE_INT64) && rt_gpu_can(GPU_FEATURE_WAVES); }
IMP(d3d12, Device_CheckFeatureSupport) { // (feature, data, size)
  u32 f = (u32)ARG(1); u64 p = ARG(2), n = ARG(3); if (rt_trace) rt_log("d3d12: CheckFeatureSupport(%u), %u bytes, asked of %x; the back end has %x", f, (u32)n, n >= 4 ? M32(p) : 0, d3d12_obj(ARG(0))->console ? 0 : rt_gpu_features());
  switch (f) {
  // D3D12_OPTIONS {double ops, logic op, min precision (+8), tiled tier (+12), binding tier (+16), ..., GPU VA bits
  // per resource (+36), ..., resource heap tier (+56)}: binding tier 3, heap tier 1 (a heap holds one kind of
  // resource: buffers, targets or other textures); tiled resources on the console only
  case 0: if (n >= 60) { Obj *d = d3d12_obj(ARG(0)); memset((void *)GP(p), 0, n); M32(p + 8) = 3; M32(p + 12) = d && d->console ? 1 : 0; M32(p + 16) = 3; M32(p + 36) = 40; M32(p + 56) = 1; } RET(S_OK); return;
  case 2: if (n >= 24) { u32 cnt = M32(p), best = 0; for (u32 i = 0; i < cnt; i++) { u32 lv = M32(M64(p + 8) + 4 * i); if (lv <= 0xc100 && lv > best) best = lv; } M32(p + 16) = best; } RET(S_OK); return; // feature levels {how many, (+8) the list, (+16) the highest there is}
  case 3: if (n >= 12) { M32(p + 4) = 0xFFFFFFFF; M32(p + 8) = 0xFFFFFFFF; } RET(S_OK); return; // format support: everything
  case 7: if (n >= 4) { Obj *d = d3d12_obj(ARG(0)); u32 most = wide_for(d) ? 0x66 : rays_for(d) ? 0x65 : 0x60; if (!M32(p) || M32(p) > most) M32(p) = most; } RET(S_OK); return; // shader model 6.0; 6.5, the first with ray queries, on a device that has them; 6.6, the first with 64-bit atomics, on one that has those and waves (whether it has ray queries is another answer: 27)
  case 8: { memset((void *)GP(p), 0, n); u32 has = rt_gpu_features(), least = has >> GPU_FEATURE_WAVE_LEAST_SHIFT & 15, most = has >> GPU_FEATURE_WAVE_MOST_SHIFT & 15; if (n >= 24 && wide_for(d3d12_obj(ARG(0)))) { M32(p) = 1; M32(p + 4) = 1u << least; M32(p + 8) = 1u << most; M32(p + 12) = 128u << most; M32(p + 20) = 1; } RET(S_OK); return; } // D3D12_OPTIONS1 {waves, lanes in one at least, at most, in all, compute resource states, 64-bit integers}
  case 37: { memset((void *)GP(p), 0, n); if (n >= 16 && wide_for(d3d12_obj(ARG(0)))) { M32(p + 8) = 1; M32(p + 12) = 1; } RET(S_OK); return; } // D3D12_OPTIONS9 {mesh shaders' two, 64-bit atomics on typed resources, on shared memory, ...}
  // D3D12_OPTIONS11 {64-bit atomics on what a descriptor table binds}: Unreal Engine draws without Nanite on a device that says no
  case 40: memset((void *)GP(p), 0, n); if (n >= 4) M32(p) = wide_for(d3d12_obj(ARG(0))); RET(S_OK); return;
  case 1: if (n >= 16) { Obj *d = d3d12_obj(ARG(0)); int uma = d && d->console; M32(p + 4) = 0; M32(p + 8) = uma; M32(p + 12) = uma; } RET(S_OK); return; // architecture {node, tile-based, UMA, cache-coherent UMA}: UMA on the console
  case 4: if (n >= 16) { M32(p + 12) = 1; } RET(S_OK); return; // multisample quality levels
  case 27: memset((void *)GP(p), 0, n); if (n >= 12 && rays_for(d3d12_obj(ARG(0)))) M32(p + 8) = 11; RET(S_OK); return; // D3D12_OPTIONS5: no render passes tier; raytracing tier 1.1 on a device with ray queries (d3d12_rays.c)
  case 5: if (n >= 8) M8(p + 4) = 1; RET(S_OK); return; // format info: one plane
  case 23: { Obj *d = d3d12_obj(ARG(0)); memset((void *)GP(p), 0, n); if (n >= 12) M32(p + 8) = d && !d->console && rt_gpu_can(GPU_FEATURE_16BIT); RET(S_OK); return; } // D3D12_OPTIONS4 {64 KiB multisampled, shared resources' tier, 16-bit shader operations}
  case 6: if (n >= 8) { M32(p) = 40; M32(p + 4) = 40; } RET(S_OK); return; // GPU virtual address bits per resource / process
  case 12: if (n >= 4) { if (M32(p) > 2) M32(p) = 2; } RET(S_OK); return; // root signature: up to version 1.1
  case 16: { Obj *d = d3d12_obj(ARG(0)); int uma = d && d->console; memset((void *)GP(p + 4), 0, n > 4 ? n - 4 : 0); if (n >= 16) { M32(p + 8) = uma; M32(p + 12) = uma; } RET(S_OK); return; } // architecture1 {node, tile-based, UMA, cache-coherent UMA, isolated MMU}: UMA on the console
  case 19: if (n >= 4) M32(p) = 0; RET(S_OK); return; // shader cache: none
  case 20: if (n >= 12) M32(p + 8) = M32(p + 4) == 0; RET(S_OK); return; // command queue priority: normal only
  default: { // an options structure we do not know: all zero (nothing optional supported)
    static u32 told[4]; if (f < 128 && !(told[f / 32] >> (f % 32) & 1)) { told[f / 32] |= 1u << (f % 32); rt_log("d3d12: CheckFeatureSupport(%u): answered with zeros", f); }
    memset((void *)GP(p), 0, n); RET(S_OK);
  }
  }
}
IMP(d3d12, Device_CreateDescriptorHeap) { // ({type, count, flags, node}, riid, ppv)
  Obj *d = d3d12_obj(ARG(0)); DescHeap *h = obj_new(C_HEAP, sizeof(DescHeap), d->console);
  h->type = M32(ARG(1)); h->count = M32(ARG(1) + 4); h->flags = M32(ARG(1) + 8);
  u64 bytes = (u64)(h->count ? h->count : 1) * GPU_DESC_BYTES;
  if (d->console) h->storage = rt_gfx_alloc(bytes, 65536, 0); // in the GPU-visible region's window 0, as on the console
  else { h->storage = (uptr)aligned_alloc(64, (size_t)bytes); memset((void *)GP(h->storage), 0, (size_t)bytes); }
  RET(d3d12_give(&h->o, ARG(2), ARG(3)));
}
IMP(d3d12, Device_GetDescriptorHandleIncrementSize) { RET(GPU_DESC_BYTES); }
IMP(d3d12, Device_CreateRootSignature) { // (node, blob, size, riid, ppv)
  Obj *d = d3d12_obj(ARG(0)); Simple *r = obj_new(C_ROOTSIG, sizeof(Simple), d->console);
  u32 n = (u32)ARG(3); u8 *p = rec_begin(GPU_R_ROOTSIG, 8 + n);
  ((u32 *)p)[0] = r->o.id; ((u32 *)p)[1] = n; memcpy(p + 8, (void *)GP(ARG(2)), n); rec_end();
  RET(d3d12_give(&r->o, ARG(4), ARG(5)));
}
// views: 8 words into the descriptor at `handle`
static Resource *res(u64 p) { Obj *o = d3d12_obj(p); return o && o->cls == C_RESOURCE ? (Resource *)o : 0; }
static void put_view(u64 handle, u32 kind, u64 resource, u32 format, u32 dim, u32 mip, u32 mips, u32 slice, u32 slices) {
  Resource *r = res(resource);
  u32 *w = (u32 *)GP(handle);
  w[0] = kind; w[1] = r ? r->o.id : 0; w[2] = format ? format : r ? r->format : 0; w[3] = dim; w[4] = mip; w[5] = mips; w[6] = slice; w[7] = slices;
}
// a view made without a description: the resource's own dimension and format, the first mip (a shader's: all of them) and
// every slice; a buffer's from its first word to its last. (The depth views' dimensions are one less than the others')
static void put_whole(u64 handle, u32 kind, u64 resource) {
  Resource *r = res(resource); u32 n = r ? r->depth : 1;
  if (r && r->dim == 1) { put_view(handle, kind, resource, 0, 1, 0, (u32)(r->width / 4), 0, 0); return; }
  u32 dim = !r ? 4 : r->dim == 4 ? 8 : r->dim == 2 ? (n > 1 ? 3 : 2) : r->samples > 1 ? (n > 1 ? 7 : 6) : n > 1 ? 5 : 4;
  put_view(handle, kind, resource, 0, kind == GPU_D_DSV ? dim - 1 : dim, 0, kind == GPU_D_SRV && r ? r->mips : 1, 0, n);
}
// a target's view reads the fields its dimension has (u: the desc's union; those it does not have are what the app's
// stack had): slices for the arrays and a 3D texture (first, count after the mip), slices alone for multisampled arrays
static void put_target(u64 handle, u32 kind, u64 resource, u32 format, u32 dim, u64 u, int slices, int ms, int ms_array) {
  if (ms || ms_array) put_view(handle, kind, resource, format, dim, 0, 1, ms_array ? M32(u) : 0, ms_array ? M32(u + 4) : 1);
  else put_view(handle, kind, resource, format, dim, M32(u), 1, slices ? M32(u + 4) : 0, slices ? M32(u + 8) : 1);
}
IMP(d3d12, Device_CreateRenderTargetView) { // (resource, desc, handle)
  u64 d = ARG(2); u32 dim = d ? M32(d + 4) : 0;
  if (d) put_target(ARG(3), GPU_D_RTV, ARG(1), M32(d), dim, d + 8, dim == 3 || dim == 5 || dim == 8, dim == 6, dim == 7);
  else put_whole(ARG(3), GPU_D_RTV, ARG(1));
}
IMP(d3d12, Device_CreateDepthStencilView) { // desc: format, dim, flags, then the union
  u64 d = ARG(2); u32 dim = d ? M32(d + 4) : 0;
  if (d) put_target(ARG(3), GPU_D_DSV, ARG(1), M32(d), dim, d + 12, dim == 2 || dim == 4, dim == 5, dim == 6);
  else put_whole(ARG(3), GPU_D_DSV, ARG(1));
}
IMP(d3d12, Device_CreateShaderResourceView) { // desc: format, dim, 4-component mapping, then the union at 16
  u64 d = ARG(2);
  if (d && M32(d + 4) == 11) { // a raytracing acceleration structure, by its address; the console's BVH descriptor
    u64 va = M64(d + 16); u32 *w = (u32 *)GP(ARG(3)); memset(w, 0, GPU_DESC_BYTES); Obj *dev = d3d12_obj(ARG(0));
    if (!dev || !dev->console) { w[0] = GPU_D_RAYS; w[2] = (u32)va; w[3] = (u32)(va >> 32); return; }
    w[0] = (u32)(va >> 8); w[1] = ((u32)(va >> 40) & 0xFF) | 1u << 31; w[2] = 0xFFFFFFFFu; return;
  }
  if (!d) { put_whole(ARG(3), GPU_D_SRV, ARG(1)); return; }
  u32 dim = M32(d + 4);
  if (dim == 1) { put_view(ARG(3), GPU_D_SRV, ARG(1), M32(d), dim, (u32)M64(d + 16), M32(d + 24), M32(d + 28), M32(d + 32) & 0xFF); return; } // buffer: first, count, stride, flags (above them: GPU_VIEW_REST_SHIFT)
  u32 mip = M32(d + 16), mips = M32(d + 20), slice = 0, slices = 1;
  if (dim == 6 || dim == 7) { if (dim == 7) { slice = mip; slices = mips; } mip = 0; mips = 1; } // multisampled: no mip; its arrays have the slices there
  if (dim == 3 || dim == 5) { slice = M32(d + 24); slices = M32(d + 28); } // 1D and 2D arrays
  if (dim == 10) { u32 n = M32(d + 28); slice = M32(d + 24); slices = n == ~0u ? n : 6 * n; } // cubes: the first face, how many cubes
  if (dim == 9) slices = 6;
  put_view(ARG(3), GPU_D_SRV, ARG(1), M32(d), dim, mip, mips, slice, slices);
}
IMP(d3d12, Device_CreateUnorderedAccessView) { // (resource, counter, desc, handle)
  u64 d = ARG(3);
  if (!d) { put_whole(ARG(4), GPU_D_UAV, ARG(1)); return; }
  u32 dim = M32(d + 4);
  if (dim == 1) put_view(ARG(4), GPU_D_UAV, ARG(1), M32(d), dim, (u32)M64(d + 8), M32(d + 16), M32(d + 20), M32(d + 32) & 0xFF); // buffer: first, count, stride, flags (after the counter's offset, 8 bytes)
  else put_target(ARG(4), GPU_D_UAV, ARG(1), M32(d), dim, d + 8, dim == 3 || dim == 5 || dim == 8, 0, 0);
}
IMP(d3d12, Device_CreateConstantBufferView) { // ({va, size}, handle)
  u32 *w = (u32 *)GP(ARG(2)); u64 d = ARG(1);
  memset(w, 0, GPU_DESC_BYTES); w[0] = GPU_D_CBV;
  if (d) { u64 va = M64(d); w[2] = (u32)va; w[3] = (u32)(va >> 32); w[4] = M32(d + 8); }
}
IMP(d3d12, Device_CreateSampler) { // D3D12_SAMPLER_DESC: filter, u, v, w, bias, aniso, comparison, border[4], min lod, max lod
  u64 d = ARG(1); u32 *w = (u32 *)GP(ARG(2));
  w[0] = GPU_D_SAMPLER; w[1] = M32(d); w[2] = M32(d + 4); w[3] = M32(d + 8); w[4] = M32(d + 12); w[5] = M32(d + 20); w[6] = M32(d + 24); w[7] = M32(d + 48);
}
IMP(d3d12, Device_CopyDescriptorsSimple) { memmove((void *)GP(ARG(2)), (void *)GP(ARG(3)), (size_t)(u32)ARG(1) * GPU_DESC_BYTES); }
IMP(d3d12, Device_CopyDescriptors) { // (dst ranges count, dst starts, dst sizes, src ranges count, src starts, src sizes, type)
  u32 nd = (u32)ARG(1), ns = (u32)ARG(4); u64 ds = ARG(2), dz = ARG(3), ss = ARG(5), sz = ARG(6);
  u32 di = 0, doff = 0, si = 0, soff = 0;
  while (di < nd && si < ns) {
    u32 dn = dz ? M32(dz + 4 * di) : 1, sn = sz ? M32(sz + 4 * si) : 1;
    memmove((void *)GP(M64(ds + 8 * di) + doff * GPU_DESC_BYTES), (void *)GP(M64(ss + 8 * si) + soff * GPU_DESC_BYTES), GPU_DESC_BYTES);
    if (++doff >= dn) { di++; doff = 0; }
    if (++soff >= sn) { si++; soff = 0; }
  }
}

// formats: bytes per element (per 4x4 block for the compressed ones)
static u32 fmt_bytes(u32 f, u32 *block) {
  *block = 1;
  switch (f) {
  case 2: case 1: return 16;                                     // R32G32B32A32
  case 6: case 5: return 12;                                     // R32G32B32
  case 10: case 11: case 12: case 13: case 14: case 9: case 16: case 15: case 17: case 18: case 19: case 20: case 21: case 22: return 8; // 16x4, 32x2
  case 70: case 71: case 72: case 79: case 80: case 81: *block = 4; return 8;   // BC1, BC4
  case 73: case 74: case 75: case 76: case 77: case 78: case 82: case 83: case 84: case 94: case 95: case 96: case 97: case 98: case 99: *block = 4; return 16; // BC2 3 5 6H 7
  case 48: case 49: case 50: case 51: case 52: case 53: case 54: case 55: case 56: case 57: case 58: case 59: case 85: case 86: case 115: return 2; // 8x2, 16, B5G6R5
  case 60: case 61: case 62: case 63: case 64: case 65: return 1; // R8
  default: return 4;
  }
}
// the levels of a texture whose description asks for 0: all, down to one texel (a 3D one's depth counts too)
static u32 desc_mips(const u8 *desc) {
  u32 n = *(u16 *)(desc + 30), dim = *(u32 *)desc; if (n || dim == 1) return n ? n : 1;
  u64 m = *(u64 *)(desc + 16); u32 h = *(u32 *)(desc + 24), d = *(u16 *)(desc + 28);
  if (h > m) m = h;
  if (dim == 4 && d > m) m = d;
  for (n = 1; m > 1; m >>= 1) n++;
  return n;
}
// Where each subresource lies in a buffer. A compressed one is whole 4x4 blocks, its smallest mips too: an app copies
// height / 4 rows, and 0 rows of a mip told as 1 texel high left what was in the buffer (Metro Exodus' sky, whose last mip
// is its ambient light, was blue or red). The offsets are aligned from `base`, not from 0, and the total ends with the last
// row's bytes, not with its pitch (fixtures/d3d12/objects.c, on Windows)
void d3d12_footprints(const u8 *desc, u32 first, u32 num, u64 base, u64 layouts, u64 rows, u64 sizes, u64 total) {
  u32 dim = *(u32 *)desc; u64 width = *(u64 *)(desc + 16); u32 height = *(u32 *)(desc + 24); u16 da = *(u16 *)(desc + 28); u32 mips = desc_mips(desc), fmt = *(u32 *)(desc + 32);
  u64 off = 0, end = 0;
  for (u32 i = 0; i < num; i++) {
    u32 sub = first + i, mip = sub % mips;
    u32 block, bpe = fmt_bytes(fmt, &block);
    u64 w = width >> mip; if (!w) w = 1;
    u32 h = height >> mip; if (!h) h = 1;
    u32 d = dim == 4 ? (da >> mip ? da >> mip : 1) : 1;
    u64 row, nrows, pitch;
    if (dim == 1) { row = width; nrows = 1; pitch = (width + 255) & ~255ull; h = 1; d = 1; w = width; fmt = 0; }
    else { u64 bw = (w + block - 1) / block; nrows = (h + block - 1) / block; row = bw * bpe; pitch = (row + 255) & ~255ull; w = bw * block; h = (u32)nrows * block; }
    off = (off + 511) & ~511ull;
    if (layouts) { u64 l = layouts + 32ull * i; M64(l) = base + off; M32(l + 8) = fmt; M32(l + 12) = (u32)w; M32(l + 16) = h; M32(l + 20) = d; M32(l + 24) = (u32)pitch; }
    if (rows) M32(rows + 4ull * i) = (u32)nrows;
    if (sizes) M64(sizes + 8ull * i) = row;
    end = off + pitch * (nrows * d - 1) + row; off += pitch * nrows * d;
  }
  if (total) M64(total) = end;
}
IMP(d3d12, Device_GetCopyableFootprints) { d3d12_footprints((u8 *)GP(ARG(1)), (u32)ARG(2), (u32)ARG(3), ARG(4), ARG(5), ARG(6), ARG(7), ARG(8)); }
// every subresource: a 3D texture's depth is not slices
u64 d3d12_alloc_info(const u8 *desc) { u64 t = 0; d3d12_footprints(desc, 0, (*(u32 *)desc == 4 ? 1 : *(u16 *)(desc + 28)) * desc_mips(desc), 0, 0, 0, 0, (uptr)&t); return (t + 65535) & ~65535ull; }
IMP(d3d12, Device_GetResourceAllocationInfo) { // hidden return pointer (PC), then (visible mask, count, descs)
  u64 ret = ARG(1); u64 n = ARG(3), descs = ARG(4), size = 0;
  for (u64 i = 0; i < n; i++) size += d3d12_alloc_info((u8 *)GP(descs + 56 * i));
  M64(ret) = size; M64(ret + 8) = 65536; RET(ret);
}
// GPU addresses of PC buffers without guest backing: above every guest address (wasm32's 4 GiB and the console's tagged
// ones below 32 GiB; wasm64's up to 16 GiB, the JS API's cap, so there from 1 TiB: web/gpu/backend.js isGuest)
static u64 va_next = sizeof(uptr) == 8 ? 1ull << 40 : 0x200000000ull;
// heap: D3D12_HEAP_TYPE (4 custom: cpu_page says whether the CPU sees it); at: where its memory is (a placed
// resource: app memory or a heap's), else 0.
// PC device: upload / readback buffers have guest backing, the others live on the GPU only.
// Console device (UMA): every buffer is guest memory in the GPU-visible region, its GPU address its CPU one;
// upload and readback buffers up to 64 MiB go to the coherent window 3 (XCL's rule), the rest to window 0.
// A texture placed at app memory (CreatePlacedResourceX) has its texels there.
u32 d3d12_create_resource(Obj *dev, u32 heap, u32 cpu_page, u64 desc, u64 at, u64 riid, u64 ppv) {
  if (M32(desc) != 1 && M32(desc + 36) > 1 && desc_mips((u8 *)GP(desc)) > 1) return E_INVALIDARG;   // (several samples: one level)
  Resource *r = obj_new(C_RESOURCE, sizeof(Resource), dev->console);
  // (GetDesc tells the levels and the alignment it got, not the 0 it asked for: Metro Exodus draws each level of its
  // terrain's mask, as many as GetDesc says, and had none but the first)
  memcpy(r->desc, (void *)GP(desc), 56); *(u16 *)(r->desc + 30) = (u16)desc_mips((u8 *)GP(desc));
  if (!*(u64 *)(r->desc + 8)) *(u64 *)(r->desc + 8) = M32(desc) != 1 && M32(desc + 36) > 1 ? 4194304 : 65536;
  r->dim = M32(desc); r->width = M64(desc + 16); r->height = M32(desc + 24); r->depth = M16(desc + 28); r->mips = *(u16 *)(r->desc + 30);
  r->format = M32(desc + 32); r->samples = M32(desc + 36); r->flags = M32(desc + 48);
  r->heap = heap ? heap : 1;
  if (!r->depth) r->depth = 1;
  listed(r, 1);
  u32 cpu = r->heap == 2 || r->heap == 3 || (r->heap == 4 && cpu_page >= 2);
  if (dev->console) {
    if (at) { r->va = at; r->backing = (uptr)at; }  // (uptr: GP's reading, the low 32 bits in wasm32)
    else if (r->dim == 1) {
      r->va = rt_gfx_alloc(r->width, 65536, (r->heap == 2 || r->heap == 3) && r->width <= (64ull << 20) ? 3 : 0);
      if (!r->va) return E_OUTOFMEMORY;
      r->backing = (uptr)r->va;
    }
  } else if (r->dim == 1) {
    if (cpu) { r->backing = (uptr)aligned_alloc(256, (size_t)((r->width + 255) & ~255ull)); if (!r->backing) return E_OUTOFMEMORY; memset((void *)GP(r->backing), 0, (size_t)r->width); r->va = r->backing; r->owns = 1; }
    else { pthread_mutex_lock(&d3d_lock); r->va = va_next; va_next += (r->width + 65535) & ~65535ull; pthread_mutex_unlock(&d3d_lock); }
  }
  if (rt_trace) rt_log("d3d12: resource %u dim %u %llux%u format %u heap %u backing 0x%llx va 0x%llx", r->o.id, r->dim, r->width, r->height, r->format, r->heap, r->backing, r->va);
  u32 w[15] = {r->o.id, r->dim == 1 ? 0 : r->dim - 1, r->format, (u32)r->width, (u32)(r->width >> 32), r->height, r->depth, r->mips, r->samples ? r->samples : 1, r->flags | (r->dim == 1 ? GPU_RESOURCE_CBV_TAIL : 0) | (r->dim == 1 && r->heap == 3 && !dev->console ? GPU_RESOURCE_READ_LATE : 0) | (r->dim == 1 && r->heap == 2 && !dev->console ? GPU_RESOURCE_UPLOAD : 0), r->heap, (u32)r->backing, (u32)r->va, (u32)(r->va >> 32), (u32)(r->backing >> 32)};
  rec_words(GPU_R_RESOURCE, w, 15);
  if (!ppv) return S_FALSE;
  return d3d12_give(&r->o, riid, ppv);
}
IMP(d3d12, Device_CreateCommittedResource) { // (heap properties, heap flags, desc, state, clear value, riid, ppv)
  u64 hp = ARG(1); RET(d3d12_create_resource(d3d12_obj(ARG(0)), hp ? M32(hp) : 1, hp ? M32(hp + 4) : 0, ARG(3), 0, ARG(6), ARG(7)));
}
IMP(d3d12, Device_CreatePlacedResource) { // (heap, offset, desc, state, clear, riid, ppv)
  Obj *ho = d3d12_obj(ARG(1)); HeapObj *h = ho && ho->cls == C_HEAPOBJ ? (HeapObj *)ho : 0;
  // console: a buffer placed in a heap is the heap's memory at that offset (aliasing included); textures stay
  // the GPU's own. PC: a resource of its own.
  u64 at = h && h->va && M32(ARG(3)) == 1 ? h->va + ARG(2) : 0;
  RET(d3d12_create_resource(d3d12_obj(ARG(0)), h ? h->type : 1, h ? h->cpu_page : 0, ARG(3), at, ARG(6), ARG(7)));
}
IMP(d3d12, Device_CreatePlacedResourceX) { // #44 (app address, desc, state, clear, riid, ppv): the resource is that memory
  RET(d3d12_create_resource(d3d12_obj(ARG(0)), 1, 0, ARG(2), ARG(1), ARG(5), ARG(6)));
}
IMP(d3d12, Device_CreateHeap) { // ({size, properties {type, cpu page, pool, ...}, alignment, flags}, riid, ppv)
  Obj *d = d3d12_obj(ARG(0)); HeapObj *h = obj_new(C_HEAPOBJ, sizeof(HeapObj), d->console); u64 desc = ARG(1);
  h->size = M64(desc); h->type = M32(desc + 8); h->cpu_page = M32(desc + 12); memcpy(h->desc, (void *)GP(desc), 48);
  if (d->console) { h->va = rt_gfx_alloc(h->size, 65536, (h->type == 2 || h->type == 3) && h->size <= (64ull << 20) ? 3 : 0); if (!h->va) { RET(E_OUTOFMEMORY); return; } }
  RET(d3d12_give(&h->o, ARG(2), ARG(3)));
}
// The newer creation methods (ID3D12Device4 to 10; D3D12 Memory Allocator calls them when the device has them):
// a D3D12_RESOURCE_DESC1 starts with the 56 bytes of a D3D12_RESOURCE_DESC (then a sampler-feedback mip region:
// 72 bytes in an array), a protected session is never given, and a layout instead of a state changes nothing here.
IMP(d3d12, Device_CreateCommittedResource1) { // (heap properties, heap flags, desc, state, clear, session, riid, ppv)
  u64 hp = ARG(1); RET(d3d12_create_resource(d3d12_obj(ARG(0)), hp ? M32(hp) : 1, hp ? M32(hp + 4) : 0, ARG(3), 0, ARG(7), ARG(8)));
}
IMP(d3d12, Device_CreateCommittedResource2) { imp_d3d12_Device_CreateCommittedResource1(c); } // (..., desc1, state, clear, session, riid, ppv)
IMP(d3d12, Device_CreateCommittedResource3) { // (heap properties, heap flags, desc1, layout, clear, session, castable count, castable formats, riid, ppv)
  u64 hp = ARG(1); RET(d3d12_create_resource(d3d12_obj(ARG(0)), hp ? M32(hp) : 1, hp ? M32(hp + 4) : 0, ARG(3), 0, ARG(9), ARG(10)));
}
IMP(d3d12, Device_CreateHeap1) { // (desc, session, riid, ppv)
  Obj *d = d3d12_obj(ARG(0)); HeapObj *h = obj_new(C_HEAPOBJ, sizeof(HeapObj), d->console); u64 desc = ARG(1);
  h->size = M64(desc); h->type = M32(desc + 8); h->cpu_page = M32(desc + 12); memcpy(h->desc, (void *)GP(desc), 48);
  if (d->console) { h->va = rt_gfx_alloc(h->size, 65536, (h->type == 2 || h->type == 3) && h->size <= (64ull << 20) ? 3 : 0); if (!h->va) { RET(E_OUTOFMEMORY); return; } }
  RET(d3d12_give(&h->o, ARG(3), ARG(4)));
}
IMP(d3d12, Device_CreatePlacedResource1) { imp_d3d12_Device_CreatePlacedResource(c); } // (heap, offset, desc1, state, clear, riid, ppv)
IMP(d3d12, Device_CreatePlacedResource2) { // (heap, offset, desc1, layout, clear, castable count, castable formats, riid, ppv)
  Obj *ho = d3d12_obj(ARG(1)); HeapObj *h = ho && ho->cls == C_HEAPOBJ ? (HeapObj *)ho : 0;
  u64 at = h && h->va && M32(ARG(3)) == 1 ? h->va + ARG(2) : 0;
  RET(d3d12_create_resource(d3d12_obj(ARG(0)), h ? h->type : 1, h ? h->cpu_page : 0, ARG(3), at, ARG(8), ARG(9)));
}
// (hidden return, visible mask, count, descs, [info1 per resource: offset, alignment, size]): resources one after
// the other at 64 KiB
static void alloc_info(u64 ret, u64 n, u64 descs, u64 stride, u64 info1) {
  u64 size = 0;
  for (u64 i = 0; i < n; i++) {
    u64 s = d3d12_alloc_info((u8 *)GP(descs + stride * i));
    if (info1) { M64(info1 + 24 * i) = size; M64(info1 + 24 * i + 8) = 65536; M64(info1 + 24 * i + 16) = s; }
    size += s;
  }
  M64(ret) = size; M64(ret + 8) = 65536;
}
IMP(d3d12, Device_GetResourceAllocationInfo1) { alloc_info(ARG(1), ARG(3), ARG(4), 56, ARG(5)); RET(ARG(1)); }
IMP(d3d12, Device_GetResourceAllocationInfo2) { alloc_info(ARG(1), ARG(3), ARG(4), 72, ARG(5)); RET(ARG(1)); }
IMP(d3d12, Device_GetResourceAllocationInfo3) { alloc_info(ARG(1), ARG(3), ARG(4), 72, ARG(7)); RET(ARG(1)); } // (..., descs1, castable counts, castable formats, info1)
IMP(d3d12, Device_CreateQueryHeap) { // ({type, count, node}, riid, ppv)
  Obj *d = d3d12_obj(ARG(0)); QueryHeap *q = obj_new(C_QUERYHEAP, sizeof(QueryHeap), d->console);
  q->type = M32(ARG(1)); q->count = M32(ARG(1) + 4); RET(d3d12_give(&q->o, ARG(2), ARG(3)));
}
// (desc {bytes a command, argument count, arguments (16 bytes each, the kind first), node}, root signature, riid, ppv):
// one argument, a draw, an indexed draw or a dispatch (kinds 0, 1, 2). A signature that also sets root arguments or
// buffers has no word in a list
IMP(d3d12, Device_CreateCommandSignature) {
  Obj *d = d3d12_obj(ARG(0)); u64 desc = ARG(1); u32 stride = M32(desc), n = M32(desc + 4), kind = n ? M32(M64(desc + 8)) : ~0u;
  static const u32 least[4] = {16, 20, 12, 104};
  if (kind == 9 && rays_for(d)) kind = 3;   // (DispatchRays: made, and none of its commands runs)
  if (n != 1 || kind > 3) { unanswered("CreateCommandSignature with %u arguments, the first of kind %u", n, kind); if (ARG(4)) M64(ARG(4)) = 0; RET(E_NOTIMPL); return; }
  if (stride < least[kind]) { if (ARG(4)) M64(ARG(4)) = 0; RET(E_INVALIDARG); return; }
  CmdSig *s = obj_new(C_CMDSIG, sizeof(CmdSig), d->console); s->kind = kind; s->stride = stride;
  RET(d3d12_give(&s->o, ARG(3), ARG(4)));
}
IMP(d3d12, Device_SetDebugFlagsX) { RET(S_OK); }
IMP(d3d12, Device_SerializePipelineStateX) { RET(0x80070005u); } // E_ACCESSDENIED: no console pipeline cache here
// page pools (#74 RegisterPagePoolX(address, pages, &id), #75 UnregisterPagePoolX(id)): memory is already the GPU's
static u64 pools[64];
IMP(d3d12, Device_RegisterPagePoolX) {
  pthread_mutex_lock(&d3d_lock); int i = 0; while (i < 64 && pools[i]) i++; if (i < 64) pools[i] = ARG(1) ? ARG(1) : 1; pthread_mutex_unlock(&d3d_lock);
  if (i == 64) { RET(E_OUTOFMEMORY); return; }
  if (ARG(3)) M32(ARG(3)) = (u32)i; RET(S_OK);
}
IMP(d3d12, Device_UnregisterPagePoolX) { u64 i = ARG(1); if (i >= 64 || !pools[i]) { RET(E_INVALIDARG); return; } pools[i] = 0; RET(S_OK); }
IMP(d3d12, Device_CreateFence) { // (initial value, flags, riid, ppv)
  Obj *d = d3d12_obj(ARG(0)); Fence *f = obj_new(C_FENCE, sizeof(Fence), d->console); f->completed = ARG(1);
  RET(d3d12_give(&f->o, ARG(3), ARG(4)));
}
IMP(d3d12, Device_GetDeviceRemovedReason) { RET(rt_gpu_lost() ? 0x887A0005u : S_OK); }   // DXGI_ERROR_DEVICE_REMOVED
IMP(d3d12, Device_MakeResident) { RET(S_OK); }
IMP(d3d12, Device_Evict) { RET(S_OK); }
IMP(d3d12, Device_SetResidencyPriority) { RET(S_OK); }   // (count, objects, priorities): which to keep on the card first, when it is full
IMP(d3d12, Device_SetStablePowerState) { RET(S_OK); }
IMP(d3d12, Device_GetAdapterLuid) { u64 ret = ARG(1); M64(ret) = 0x5357; RET(ret); }
IMP(d3d12, Device_GetCustomHeapProperties) { u64 ret = ARG(1); M32(ret) = 4; M32(ret + 4) = M32(ret + 8) = 0; M32(ret + 12) = 1; M32(ret + 16) = 1; u32 t = (u32)ARG(3); if (t == 2 || t == 3) { M32(ret + 4) = t == 2 ? 2 : 3; M32(ret + 8) = 1; } else { M32(ret + 4) = 1; M32(ret + 8) = 1; } RET(ret); }

// pipeline states: the desc goes into the record with its pointers turned into offsets in the record
static u32 blob_put(u8 *rec, u32 *at, u64 ptr, u64 size) { u32 o = *at; if (ptr && size) { memcpy(rec + o, (void *)GP(ptr), (size_t)size); *at += ((u32)size + 7) & ~7u; } return ptr && size ? o : 0; }
static void pso_keep(Pso *p, const u8 *rec, u32 bytes) { p->rec = malloc(bytes); memcpy(p->rec, rec, bytes); p->bytes = bytes; }
static u32 graphics_pso(Obj *d, u64 desc, u64 riid, u64 ppv) {
  Pso *p = obj_new(C_PSO, sizeof(Pso), d->console);
  u32 ne = M32(desc + 560); u64 elems = M64(desc + 552);
  u64 bytes = 16 + 656 + 32ull * ne;
  for (int s = 0; s < 5; s++) bytes += (M64(desc + 16 + 16 * s) + 7) & ~7ull;
  for (u32 i = 0; i < ne; i++) bytes += strlen(GSTR(M64(elems + 32 * i))) + 8;
  u8 *rec = rec_begin(GPU_R_PSO, (u32)bytes);
  u32 *h = (u32 *)rec; h[0] = p->o.id; h[1] = d3d12_id_of(M64(desc)); h[2] = 0; h[3] = ne;
  u8 *dd = rec + 16; memcpy(dd, (void *)GP(desc), 656);
  u32 at = 16 + 656 + 32 * ne;
  for (int s = 0; s < 5; s++) { u64 *bc = (u64 *)(dd + 8 + 16 * s); bc[0] = blob_put(rec, &at, bc[0], bc[1]); }
  for (u32 i = 0; i < ne; i++) {
    u8 *e = rec + 16 + 656 + 32 * i; memcpy(e, (void *)GP(elems + 32 * i), 32);
    const char *nm = GSTR(M64(elems + 32 * i)); size_t l = strlen(nm) + 1; memcpy(rec + at, nm, l); *(u64 *)e = at; at += ((u32)l + 7) & ~7u;
  }
  *(u64 *)(dd + 552) = 16 + 656;
  *(u64 *)dd = 0; *(u64 *)(dd + 88) = 0; *(u64 *)(dd + 104) = 0; *(u64 *)(dd + 632) = 0; // root signature, stream output, cached PSO
  if (d->console) pso_keep(p, rec, (u32)bytes);   // (only the console's derived states ask for it again)
  rec_end();
  return d3d12_give(&p->o, riid, ppv);
}
IMP(d3d12, Device_CreateGraphicsPipelineState) { RET(graphics_pso(d3d12_obj(ARG(0)), ARG(1), ARG(2), ARG(3))); } // (desc, riid, ppv)
IMP(d3d12, Device_CreateGraphicsPipelineStateX) { RET(graphics_pso(d3d12_obj(ARG(0)), ARG(1), ARG(4), ARG(5))); } // #60 (desc, flags, ?, riid, ppv)
// #55 CreateDerivedPipelineStateX(base, count, patches, riid, ppv): the base's description with parts replaced.
// A patch is {u32 part; payload} every 0x14C bytes; parts (XCL's findings): 0 depth-stencil, 1 rasterizer,
// 2 blend, 3 sample mask; 5 is seen on retail apps and not understood (ignored); others fail.
IMP(d3d12, Device_CreateDerivedPipelineStateX) {
  Obj *d = d3d12_obj(ARG(0)), *bo = d3d12_obj(ARG(1)); u32 n = (u32)ARG(2); u64 patches = ARG(3);
  Pso *base = bo && bo->cls == C_PSO ? (Pso *)bo : 0;
  if (!base || !base->rec || ((u32 *)base->rec)[2] != 0) { RET(E_INVALIDARG); return; }
  u8 *rec = malloc(base->bytes); memcpy(rec, base->rec, base->bytes);
  for (u32 i = 0; i < n; i++) {
    u64 q = patches + 0x14Cull * i; u32 part = M32(q), at, len;
    switch (part) { case 0: at = 0x1F0; len = 0x34; break; case 1: at = 0x1C4; len = 0x2C; break; case 2: at = 0x78; len = 0x148; break; case 3: at = 0x1C0; len = 4; break;
      case 5: continue; default: free(rec); rt_log("d3d12: CreateDerivedPipelineStateX: unknown patch part %u", part); RET(E_INVALIDARG); return; }
    memcpy(rec + 16 + at, (void *)GP(q + 4), len);
  }
  Pso *p = obj_new(C_PSO, sizeof(Pso), d->console);
  ((u32 *)rec)[0] = p->o.id;
  u8 *r = rec_begin(GPU_R_PSO, base->bytes); memcpy(r, rec, base->bytes); rec_end();
  p->rec = rec; p->bytes = base->bytes;
  RET(d3d12_give(&p->o, ARG(4), ARG(5)));
}
static u32 compute_pso(Obj *d, u64 desc, u64 riid, u64 ppv) { // ({root signature, CS {ptr, size}, node, cached, flags}, riid, ppv)
  Pso *p = obj_new(C_PSO, sizeof(Pso), d->console);
  u64 n = M64(desc + 16);
  u8 *rec = rec_begin(GPU_R_PSO, (u32)(16 + 56 + ((n + 7) & ~7ull)));
  u32 *h = (u32 *)rec; h[0] = p->o.id; h[1] = d3d12_id_of(M64(desc)); h[2] = 1; h[3] = 0;
  memcpy(rec + 16, (void *)GP(desc), 56);
  u32 at = 16 + 56; *(u64 *)(rec + 16 + 8) = blob_put(rec, &at, M64(desc + 8), n); *(u64 *)(rec + 16) = 0;
  rec_end();
  return d3d12_give(&p->o, riid, ppv);
}
IMP(d3d12, Device_CreateComputePipelineState) { RET(compute_pso(d3d12_obj(ARG(0)), ARG(1), ARG(2), ARG(3))); }
#define tell(bit, ...) do { static u32 told; if (!(__atomic_fetch_or(&told, bit, __ATOMIC_RELAXED) & (bit))) rt_log(__VA_ARGS__); } while (0)
// ID3D12Device2's CreatePipelineState({bytes, stream}, riid, ppv): the parts of a description one after another, each a type
// and what it holds, at multiples of 8. They are put where the older descriptions have them; what is absent is Direct3D's default
IMP(d3d12, Device_CreatePipelineState) {
  static const struct { u16 at, bytes, to; } part[] = { // where the part has its data, how much, and its place in D3D12_GRAPHICS_PIPELINE_STATE_DESC
    {8, 8, 0}, {8, 16, 8}, {8, 16, 24}, {8, 16, 40}, {8, 16, 56}, {8, 16, 72}, {8, 16, 0 /* the compute shader */}, {8, 32, 88}, {4, 328, 120}, {4, 4, 448}, {4, 44, 452}, {4, 52, 496}, {8, 16, 552}, {4, 4, 568}, {4, 4, 572},
    {4, 36, 0 /* the targets' formats */}, {4, 4, 612}, {4, 8, 616}, {4, 4, 624}, {8, 16, 632}, {4, 4, 648}, {4, 56, 496 /* with a test of bounds */}, {8, 24, 0 /* views at once */} };
  Obj *d = d3d12_obj(ARG(0)); u64 at = M64(ARG(1) + 8), end = at + M64(ARG(1)), cs[7] = {0}; _Alignas(8) u8 g[656] = {0};
  *(u32 *)(g + 448) = ~0u; *(u32 *)(g + 616) = 1; { u32 *k = (u32 *)(g + 452); k[0] = 3; k[1] = 3; k[6] = 1; }   // every sample, one of them; solid, no back faces, clipped by depth
  { u32 *k = (u32 *)(g + 496); k[0] = 1; k[1] = 1; k[2] = 2; }   // depth tested and written, less
  for (int i = 0; i < 8; i++) { u32 *k = (u32 *)(g + 128 + 40 * i); k[2] = 2; k[3] = 1; k[4] = 1; k[5] = 2; k[6] = 1; k[7] = 1; k[8] = 4; g[128 + 40 * i + 36] = 15; }   // no blending, every channel
  while (at + 8 <= end) {
    u32 t = M32(at); if (t >= sizeof part / sizeof *part) { rt_log("d3d12: CreatePipelineState: a part of type %u is not here", t); RET(E_INVALIDARG); return; }
    u32 bytes = part[t].bytes; const u8 *from = (u8 *)GP(at + part[t].at);
    if (t == 6) memcpy(cs + 1, from, 16);
    else if (t == 15) { memcpy(g + 580, from, 32); memcpy(g + 576, from + 32, 4); }
    else if (t == 21) { memcpy(g + 496, from, 52); if (*(u32 *)(from + 52)) tell(128, "d3d12: CreatePipelineState: a test of depth bounds is not made"); }
    else if (t == 22) { if (*(u32 *)from) tell(256, "d3d12: CreatePipelineState: several views at once are not drawn"); }
    else memcpy(g + part[t].to, from, bytes);
    at = (at + part[t].at + bytes + 7) & ~7ull;
  }
  if (cs[1]) { cs[0] = *(u64 *)g; RET(compute_pso(d, (u64)(uptr)cs, ARG(2), ARG(3))); return; }
  RET(graphics_pso(d, (u64)(uptr)g, ARG(2), ARG(3)));
}

// ---- queue ----
// a list's words go out whole; those a KickoffX already ran come first under a REPLAY word (state only)
void d3d12_execute_words(u32 queue, List *l) {
  u32 extra = l->kick ? 2 : 0;
  u8 *p = rec_begin(GPU_R_EXECUTE, 4 + 4 * (extra + l->n));
  *(u32 *)p = queue;
  if (extra) { ((u32 *)(p + 4))[0] = GPU_L_REPLAY | 1u << 16; ((u32 *)(p + 4))[1] = l->kick; }
  memcpy(p + 4 + 4 * extra, l->w, 4ull * l->n);
  rec_end();
}
static void execute(Queue *q, List *l) { d3d12_execute_words(q->o.id, l); }
IMP(d3d12, CommandQueue_ExecuteCommandLists) { // (count, lists)
  THIS(Queue);
  for (u32 i = 0; i < (u32)ARG(1); i++) { Obj *o = d3d12_obj(M64(ARG(2) + 8 * i)); if (o && o->cls == C_LIST) execute(self, (List *)o); }
  __atomic_fetch_add(&ring[GPU_H_SUBMITTED], 1, __ATOMIC_RELAXED);
}
static void signal_rec(u32 op, u64 fence, u64 value) { u64 f = (uptr)fence; u32 w[4] = {(u32)f, (u32)value, (u32)(value >> 32), (u32)(f >> 32)}; rec_words(op, w, 4); }
IMP(d3d12, CommandQueue_Signal) { Obj *f = d3d12_obj(ARG(1)); if (!f || f->cls != C_FENCE) { RET(E_INVALIDARG); return; } signal_rec(GPU_R_SIGNAL, ARG(1), ARG(2)); RET(S_OK); }
IMP(d3d12, CommandQueue_SignalX) { imp_d3d12_CommandQueue_Signal(c); }
IMP(d3d12, CommandQueue_Wait) { Obj *f = d3d12_obj(ARG(1)); if (!f || f->cls != C_FENCE) { RET(E_INVALIDARG); return; } signal_rec(GPU_R_WAIT, ARG(1), ARG(2)); RET(S_OK); }
IMP(d3d12, CommandQueue_GetTimestampFrequency) { M64(ARG(1)) = 1000000; RET(S_OK); }
IMP(d3d12, CommandQueue_GetClockCalibration) { u64 t = (u64)host_now_us(); if (ARG(1)) M64(ARG(1)) = t; if (ARG(2)) M64(ARG(2)) = t; RET(S_OK); }
IMP(d3d12, CommandQueue_GetDesc) { u64 ret = ARG(1); THIS(Queue); M32(ret) = self->type; M32(ret + 4) = 0; M32(ret + 8) = 0; M32(ret + 12) = 0; RET(ret); }
IMP(d3d12, CommandQueue_SetMarker) {}
IMP(d3d12, CommandQueue_BeginEvent) {}
IMP(d3d12, CommandQueue_EndEvent) {}
IMP(d3d12, CommandQueue_PresentX) { // (plane count, planes, parameters); a plane: token, resource count, resources, ...
  u64 planes = ARG(2);
  if (!ARG(1) || !planes || !M32(planes + 8)) { RET(S_OK); return; }
  rt_gpu_present(d3d12_id_of(M64(M64(planes + 0x10))), M64(planes), 1);
  // as DXGI's Present (rt/windows/dxgi_swapchain.c): a session plays on (rt/input.c); on a virtual clock
  // (SW_CLOCK) a frame is its time
  static u32 presents;
  input_poll();
  session_frame(++presents);
  if (rt_clock_virtual()) rt_clock_advance_frame();
  RET(S_OK);
}

// ---- allocator, fence, resource, descriptor heap ----
IMP(d3d12, CommandAllocator_Reset) { RET(S_OK); }
IMP(d3d12, Fence_GetCompletedValue) { THIS(Fence); RET(fence_value(self)); }
IMP(d3d12, Fence_SetEventOnCompletion) { // (value, event): no event = wait here
  THIS(Fence); u64 v = ARG(1), ev = ARG(2);
  if (!ev) { fence_wait(self, v); RET(S_OK); return; }
  if (fence_value(self) >= v) { set_event(ev); RET(S_OK); return; }
  Waiter *w = calloc(1, sizeof *w); w->f = self; w->value = v; w->event = ev;
  rt_clock_host_pending(1);   // a virtual clock does not move for a thread that waits on the GPU (process.c)
  pthread_mutex_lock(&waiter_lock); w->next = waiters; waiters = w;
  if (!waiter_thread) { waiter_thread = 1; pthread_t t; pthread_create(&t, 0, waiter_main, 0); pthread_detach(t); }
  pthread_mutex_unlock(&waiter_lock);
  epoch_bump(); // the helper looks at the list again
  RET(S_OK);
}
void rt_fence_signal_cpu(u64 fence, u64 value) { Obj *o = d3d12_obj(fence); if (!o || o->cls != C_FENCE) return; __atomic_store_n(&((Fence *)o)->completed, value, __ATOMIC_RELEASE); epoch_bump(); } // DirectStorage
IMP(d3d12, Fence_Signal) { THIS(Fence); __atomic_store_n(&self->completed, ARG(1), __ATOMIC_RELEASE); epoch_bump(); RET(S_OK); }
IMP(d3d12, Fence_GetCreationFlags) { RET(0); }
IMP(d3d12, Resource_Map) { // (subresource, read range, &data): the memory (what the GPU wrote is there once its fence is)
  THIS(Resource);
  if (!self->backing) { if (ARG(3)) M64(ARG(3)) = 0; RET(E_INVALIDARG); return; }
  if (ARG(3)) M64(ARG(3)) = self->o.console ? self->va : self->backing;
  RET(S_OK);
}
IMP(d3d12, Resource_Unmap) {}
IMP(d3d12, Resource_GetGPUVirtualAddress) { THIS(Resource); RET(self->va); }
IMP(d3d12, Resource_GetDesc) { THIS(Resource); u64 ret = ARG(1); memcpy((void *)GP(ret), self->desc, 56); RET(ret); }
IMP(d3d12, Resource_GetHeapProperties) { THIS(Resource); if (ARG(1)) { memset((void *)GP(ARG(1)), 0, 20); M32(ARG(1)) = self->heap; M32(ARG(1) + 12) = 1; M32(ARG(1) + 16) = 1; } if (ARG(2)) M32(ARG(2)) = 0; RET(S_OK); }
IMP(d3d12, Resource_WriteToSubresource) { RET(E_NOTIMPL); }
IMP(d3d12, Resource_ReadFromSubresource) { RET(E_NOTIMPL); }
IMP(d3d12, Resource_GetDesc1) { THIS(Resource); u64 ret = ARG(1); memset((void *)GP(ret), 0, 72); memcpy((void *)GP(ret), self->desc, 56); RET(ret); }   // (and no region of sampler feedback)
IMP(d3d12, Heap_GetDesc) { THIS(HeapObj); u64 ret = ARG(1); memcpy((void *)GP(ret), self->desc, 48); if (!M64(ret + 32)) M64(ret + 32) = 65536; RET(ret); }   // (alignment 0 means 64 KiB)
IMP(d3d12, DescriptorHeap_GetDesc) { THIS(DescHeap); u64 ret = ARG(1); M32(ret) = self->type; M32(ret + 4) = self->count; M32(ret + 8) = self->flags; M32(ret + 12) = 0; RET(ret); }
// PC: a hidden pointer to the returned handle; console: the handle in RAX
IMP(d3d12, DescriptorHeap_GetCPUDescriptorHandleForHeapStart) { THIS(DescHeap); if (self->o.console) { RET(self->storage); return; } M64(ARG(1)) = self->storage; RET(ARG(1)); }
IMP(d3d12, DescriptorHeap_GetGPUDescriptorHandleForHeapStart) { THIS(DescHeap); u64 v = self->flags & 1 ? self->storage : 0; if (self->o.console) { RET(v); return; } M64(ARG(1)) = v; RET(ARG(1)); }

// ---- command lists: words ----
u32 *d3d12_emit(List *l, u32 op, u32 n) {
  if (l->n + n + 1 > l->cap) { l->cap = (l->n + n + 1) * 2 + 64; l->w = realloc(l->w, 4ull * l->cap); }
  u32 *p = l->w + l->n; p[0] = op | n << 16; l->n += n + 1;
  return p + 1;
}
IMP(d3d12, CommandList_GetType) { LIST; RET(self->type); }
IMP(d3d12, CommandList_Close) { RET(S_OK); }
IMP(d3d12, CommandList_Reset) { LIST; self->n = 0; self->kick = 0; self->up = self->up_base; if (ARG(2)) d3d12_emit(self, GPU_L_PSO, 1)[0] = d3d12_id_of(ARG(2)); RET(S_OK); }
IMP(d3d12, CommandList_ClearState) { LIST; if (ARG(1)) d3d12_emit(self, GPU_L_PSO, 1)[0] = d3d12_id_of(ARG(1)); }
IMP(d3d12, CommandList_DrawInstanced) { LIST; u32 *p = d3d12_emit(self, GPU_L_DRAW, 4); p[0] = (u32)ARG(1); p[1] = (u32)ARG(2); p[2] = (u32)ARG(3); p[3] = (u32)ARG(4); }
IMP(d3d12, CommandList_DrawIndexedInstanced) { LIST; u32 *p = d3d12_emit(self, GPU_L_DRAW_INDEXED, 5); p[0] = (u32)ARG(1); p[1] = (u32)ARG(2); p[2] = (u32)ARG(3); p[3] = (u32)ARG(4); p[4] = (u32)ARG(5); }
IMP(d3d12, CommandList_Dispatch) { LIST; u32 *p = d3d12_emit(self, GPU_L_DISPATCH, 3); p[0] = (u32)ARG(1); p[1] = (u32)ARG(2); p[2] = (u32)ARG(3); }
IMP(d3d12, CommandList_CopyBufferRegion) { // (dst, dst offset, src, src offset, bytes)
  LIST; u32 *p = d3d12_emit(self, GPU_L_COPY_BUFFER, 8); u64 a = ARG(2), b = ARG(4), n = ARG(5);
  p[0] = d3d12_id_of(ARG(1)); p[1] = (u32)a; p[2] = (u32)(a >> 32); p[3] = d3d12_id_of(ARG(3)); p[4] = (u32)b; p[5] = (u32)(b >> 32); p[6] = (u32)n; p[7] = (u32)(n >> 32);
}
static void put_location(u32 *p, u64 loc) { // resource id, type, subresource, footprint offset lo hi, format, width, height, depth, row pitch
  p[0] = d3d12_id_of(M64(loc)); p[1] = M32(loc + 8);
  if (p[1] == 0) { p[2] = M32(loc + 16); return; }
  u64 off = M64(loc + 16); p[3] = (u32)off; p[4] = (u32)(off >> 32);
  for (int i = 0; i < 5; i++) p[5 + i] = M32(loc + 24 + 4 * i);
}
IMP(d3d12, CommandList_CopyTextureRegion) { // (dst location, x, y, z, src location, box)
  LIST; u32 *p = d3d12_emit(self, GPU_L_COPY_TEXTURE, 30); memset(p, 0, 4 * 30); // (a list's words are not zeroed: no box must say so)
  put_location(p, ARG(1)); p[10] = (u32)ARG(2); p[11] = (u32)ARG(3); p[12] = (u32)ARG(4);
  put_location(p + 13, ARG(5));
  u64 box = ARG(6);
  if (box) { p[23] = 1; for (int i = 0; i < 6; i++) p[24 + i] = M32(box + 4 * i); }
}
IMP(d3d12, CommandList_CopyResource) { LIST; u32 *p = d3d12_emit(self, GPU_L_COPY_RESOURCE, 2); p[0] = d3d12_id_of(ARG(1)); p[1] = d3d12_id_of(ARG(2)); }
IMP(d3d12, CommandList_ResolveSubresource) { LIST; u32 *p = d3d12_emit(self, GPU_L_RESOLVE, 5); p[0] = d3d12_id_of(ARG(1)); p[1] = (u32)ARG(2); p[2] = d3d12_id_of(ARG(3)); p[3] = (u32)ARG(4); p[4] = (u32)ARG(5); } // (dst, sub, src, sub, format)
IMP(d3d12, CommandList_IASetPrimitiveTopology) { LIST; d3d12_emit(self, GPU_L_TOPOLOGY, 1)[0] = (u32)ARG(1); }
IMP(d3d12, CommandList_RSSetViewports) { LIST; u32 n = (u32)ARG(1); u32 *p = d3d12_emit(self, GPU_L_VIEWPORTS, 1 + 6 * n); p[0] = n; memcpy(p + 1, (void *)GP(ARG(2)), 24ull * n); }
IMP(d3d12, CommandList_RSSetScissorRects) { LIST; u32 n = (u32)ARG(1); u32 *p = d3d12_emit(self, GPU_L_SCISSORS, 1 + 4 * n); p[0] = n; memcpy(p + 1, (void *)GP(ARG(2)), 16ull * n); }
IMP(d3d12, CommandList_OMSetBlendFactor) { LIST; u32 *p = d3d12_emit(self, GPU_L_BLEND_FACTOR, 4); if (ARG(1)) memcpy(p, (void *)GP(ARG(1)), 16); else { float one = 1; for (int i = 0; i < 4; i++) memcpy(p + i, &one, 4); } }
IMP(d3d12, CommandList_OMSetStencilRef) { LIST; d3d12_emit(self, GPU_L_STENCIL_REF, 1)[0] = (u32)ARG(1); }
IMP(d3d12, CommandList_SetPipelineState) { LIST; d3d12_emit(self, GPU_L_PSO, 1)[0] = d3d12_id_of(ARG(1)); }
// (the host keeps track of what each resource is used for: only the order of writes from shaders is not to be seen there)
IMP(d3d12, CommandList_ResourceBarrier) {
  LIST; u32 n = (u32)ARG(1); const u32 *b = (const u32 *)GP(ARG(2));   // (D3D12_RESOURCE_BARRIER, 32 bytes: type, flags; of a transition the resource, subresource, state before, after)
  for (u32 i = 0; i < n; i++, b += 8) if (b[0] || (b[5] | b[6]) & 8) { d3d12_emit(self, GPU_L_BARRIER, 0); return; }
}
IMP(d3d12, CommandList_SetDescriptorHeaps) {} // descriptor tables are addresses in the heaps' storage
static void root_sig(Cpu *c, u32 bp) { LIST; u32 *p = d3d12_emit(self, GPU_L_ROOTSIG, 2); p[0] = bp; p[1] = d3d12_id_of(ARG(1)); }
static void table(Cpu *c, u32 bp) { LIST; u32 *p = d3d12_emit(self, GPU_L_TABLE, 4); u64 h = ARG(2); p[0] = bp; p[1] = (u32)ARG(1); p[2] = (u32)h; p[3] = (u32)(h >> 32); }
static void constants(Cpu *c, u32 bp, u32 n, u64 data, u32 offset) { LIST; u32 *p = d3d12_emit(self, GPU_L_CONSTANTS, 4 + n); p[0] = bp; p[1] = (u32)ARG(1); p[2] = offset; p[3] = n; if (data) memcpy(p + 4, (void *)GP(data), 4ull * n); }
static void root_view(Cpu *c, u32 bp, u32 kind) { LIST; u32 *p = d3d12_emit(self, GPU_L_ROOT_VIEW, 5); u64 va = ARG(2); p[0] = bp; p[1] = (u32)ARG(1); p[2] = kind; p[3] = (u32)va; p[4] = (u32)(va >> 32); }
IMP(d3d12, CommandList_SetComputeRootSignature) { root_sig(c, 1); }
IMP(d3d12, CommandList_SetGraphicsRootSignature) { root_sig(c, 0); }
IMP(d3d12, CommandList_SetComputeRootDescriptorTable) { table(c, 1); }
IMP(d3d12, CommandList_SetGraphicsRootDescriptorTable) { table(c, 0); }
IMP(d3d12, CommandList_SetComputeRoot32BitConstant) { u32 v = (u32)ARG(2); constants(c, 1, 1, (uptr)&v, (u32)ARG(3)); }
IMP(d3d12, CommandList_SetGraphicsRoot32BitConstant) { u32 v = (u32)ARG(2); constants(c, 0, 1, (uptr)&v, (u32)ARG(3)); }
IMP(d3d12, CommandList_SetComputeRoot32BitConstants) { constants(c, 1, (u32)ARG(2), ARG(3), (u32)ARG(4)); }
IMP(d3d12, CommandList_SetGraphicsRoot32BitConstants) { constants(c, 0, (u32)ARG(2), ARG(3), (u32)ARG(4)); }
IMP(d3d12, CommandList_SetComputeRootConstantBufferView) { root_view(c, 1, GPU_D_CBV); }
IMP(d3d12, CommandList_SetGraphicsRootConstantBufferView) { root_view(c, 0, GPU_D_CBV); }
IMP(d3d12, CommandList_SetComputeRootShaderResourceView) { root_view(c, 1, GPU_D_SRV); }
IMP(d3d12, CommandList_SetGraphicsRootShaderResourceView) { root_view(c, 0, GPU_D_SRV); }
IMP(d3d12, CommandList_SetComputeRootUnorderedAccessView) { root_view(c, 1, GPU_D_UAV); }
IMP(d3d12, CommandList_SetGraphicsRootUnorderedAccessView) { root_view(c, 0, GPU_D_UAV); }
IMP(d3d12, CommandList_IASetIndexBuffer) { // ({va, size, format})
  LIST; u32 *p = d3d12_emit(self, GPU_L_IB, 4); u64 v = ARG(1);
  if (v) { u64 va = M64(v); p[0] = (u32)va; p[1] = (u32)(va >> 32); p[2] = M32(v + 8); p[3] = M32(v + 12); } else memset(p, 0, 16);
}
IMP(d3d12, CommandList_IASetVertexBuffers) { // (start, count, views {va, size, stride})
  LIST; u32 n = (u32)ARG(2); u32 *p = d3d12_emit(self, GPU_L_VB, 2 + 4 * n); p[0] = (u32)ARG(1); p[1] = n;
  for (u32 i = 0; i < n; i++) { u64 v = ARG(3) + 16ull * i; if (ARG(3)) { u64 va = M64(v); p[2 + 4 * i] = (u32)va; p[3 + 4 * i] = (u32)(va >> 32); p[4 + 4 * i] = M32(v + 8); p[5 + 4 * i] = M32(v + 12); } }
}
// render targets and clears carry copies of their descriptors: the heap may change before the GPU runs
static void copy_desc(u32 *dst, u64 handle) { if (handle) memcpy(dst, (void *)GP(handle), GPU_DESC_BYTES); else memset(dst, 0, GPU_DESC_BYTES); }
IMP(d3d12, CommandList_OMSetRenderTargets) { // (count, handles, single range, dsv handle*)
  LIST; u32 n = (u32)ARG(1); u64 hs = ARG(2); int single = (int)(u32)ARG(3); u64 dsv = ARG(4);
  u32 *p = d3d12_emit(self, GPU_L_SET_RTS, 1 + 8 * (n + 1)); p[0] = n;
  for (u32 i = 0; i < n; i++) copy_desc(p + 1 + 8 * i, single ? M64(hs) + GPU_DESC_BYTES * i : M64(hs + 8 * i));
  copy_desc(p + 1 + 8 * n, dsv ? M64(dsv) : 0);
}
// Rectangles of a clear, one of which covers the view, are a clear of all of it; others go after the clear's words (an
// unordered access view's have no words: it is left as it was). view: its descriptor's words
static int only_parts(const u32 *view, u32 n, u64 rects) {
  Resource *r = n && rects ? resource_of(view[1]) : 0; if (!r) return 0;
  u64 w = r->dim == 1 ? view[5] : r->width >> view[4], h = r->dim == 1 ? 1 : r->height >> view[4];   // (a buffer's: its elements in a row)
  for (u32 i = 0; i < n; i++) { u64 q = rects + 16ull * i; if ((s32)M32(q) <= 0 && (s32)M32(q + 4) <= 0 && (s32)M32(q + 8) >= (s64)(w ? w : 1) && (s32)M32(q + 12) >= (s64)(h ? h : 1)) return 0; }
  return 1;
}
// (a command's length is 16 bits: at most CLEAR_RECTS rectangles in one, the others in more of the same clear)
enum { CLEAR_RECTS = 16380 };
static u32 *clear_part(List *l, u32 op, u32 words, const u32 *view, u32 *left, u64 *rects) {
  u32 n = *left < CLEAR_RECTS ? *left : CLEAR_RECTS, *p = d3d12_emit(l, op, words + 4 * n); memcpy(p, view, 32);
  if (n) memcpy(p + words, (void *)GP(*rects), 16ull * n);
  *left -= n; *rects += 16ull * n; return p;
}
IMP(d3d12, CommandList_ClearRenderTargetView) { // (handle, color[4], rect count, rects)
  LIST; u32 view[8]; copy_desc(view, ARG(1)); u64 rects = ARG(4); u32 left = only_parts(view, (u32)ARG(3), rects) ? (u32)ARG(3) : 0;
  do memcpy(clear_part(self, GPU_L_CLEAR_RTV, 12, view, &left, &rects) + 8, (void *)GP(ARG(2)), 16); while (left);
}
IMP(d3d12, CommandList_ClearDepthStencilView) { // (handle, flags, depth (xmm3), stencil, rect count, rects)
  LIST; u32 view[8]; copy_desc(view, ARG(1)); u64 rects = ARG(6); u32 left = only_parts(view, (u32)ARG(5), rects) ? (u32)ARG(5) : 0; float dz = X[3].ps[0];
  do { u32 *p = clear_part(self, GPU_L_CLEAR_DSV, 11, view, &left, &rects); p[8] = (u32)ARG(2); memcpy(p + 9, &dz, 4); p[10] = (u8)ARG(4); } while (left);
}
// (GPU handle, CPU handle, resource, values[4], rect count, rects): the whole view (web/gpu: a texture's in passes that
// clear it, a buffer's filled). The descriptor is copied now, as a render target's: the heap may change
static void clear_uav(Cpu *c, u32 is_float) {
  LIST; u32 view[8]; copy_desc(view, ARG(2)); if (only_parts(view, (u32)ARG(5), ARG(6))) { unanswered("ClearUnorderedAccessView of %u rectangles, parts of the view: nothing is cleared", (u32)ARG(5)); return; }
  u32 *p = d3d12_emit(self, GPU_L_CLEAR_UAV, 13); copy_desc(p, ARG(2)); memcpy(p + 8, (void *)GP(ARG(4)), 16); p[12] = is_float;
}
IMP(d3d12, CommandList_ClearUnorderedAccessViewUint) { clear_uav(c, 0); }
IMP(d3d12, CommandList_ClearUnorderedAccessViewFloat) { clear_uav(c, 1); }
// (signature, most commands, arguments, offset, count buffer, its offset): the arguments stay on the GPU
IMP(d3d12, CommandList_ExecuteIndirect) {
  LIST; Obj *so = d3d12_obj(ARG(1)); CmdSig *s = so && so->cls == C_CMDSIG ? (CmdSig *)so : 0; if (!s) return;
  { Obj *s = d3d12_obj(ARG(1)); if (s && s->cls == C_CMDSIG && ((CmdSig *)s)->kind == 3) { unanswered("ExecuteIndirect of DispatchRays: none of its commands runs"); return; } }
  if (ARG(5)) { unanswered("ExecuteIndirect with a count buffer: none of its commands runs"); return; }
  static const u32 op[3] = {GPU_L_DRAW_INDIRECT, GPU_L_DRAW_INDEXED_INDIRECT, GPU_L_DISPATCH_INDIRECT};
  u64 at = ARG(4); u32 id = d3d12_id_of(ARG(3));
  for (u32 i = 0; i < (u32)ARG(2); i++, at += s->stride) { u32 *p = d3d12_emit(self, op[s->kind], 3); p[0] = id; p[1] = (u32)at; p[2] = (u32)(at >> 32); }
}
IMP(d3d12, CommandList_DiscardResource) {}
IMP(d3d12, CommandList_SetMarker) {}
IMP(d3d12, CommandList_BeginEvent) {}
IMP(d3d12, CommandList_EndEvent) {}
static void query(Cpu *c, u32 op) { LIST; u32 *p = d3d12_emit(self, op, 3); p[0] = d3d12_id_of(ARG(1)); p[1] = (u32)ARG(2); p[2] = (u32)ARG(3); }
IMP(d3d12, CommandList_BeginQuery) { query(c, GPU_L_QUERY_BEGIN); } // (heap, type, index)
IMP(d3d12, CommandList_EndQuery) { query(c, GPU_L_QUERY_END); }
IMP(d3d12, CommandList_ResolveQueryData) { // (heap, type, first, count, destination, offset)
  LIST; u32 *p = d3d12_emit(self, GPU_L_QUERY_RESOLVE, 7); u64 off = ARG(6);
  p[0] = d3d12_id_of(ARG(1)); p[1] = (u32)ARG(2); p[2] = (u32)ARG(3); p[3] = (u32)ARG(4); p[4] = d3d12_id_of(ARG(5)); p[5] = (u32)off; p[6] = (u32)(off >> 32);
}

int d3d12_pace_off(void) { static int off = -1; if (off < 0) { const char *e = getenv("SW_PACE"); off = e && !strcmp(e, "off"); } return off; }
