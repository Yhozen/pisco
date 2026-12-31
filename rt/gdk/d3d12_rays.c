// SPDX-License-Identifier: GPL-2.0-or-later
// d3d12.dll's acceleration structures (ID3D12Device5, ID3D12GraphicsCommandList4), for shaders with ray queries (inline
// raytracing, DXR 1.1), offered where the back end's device has ray queries (docs/native-host.md).
// - A structure is the back end's own, known by its address, which is how Direct3D 12 names one anyway. So the sizes
//   asked for are small, nothing is written there, and the scratch memory of a build is not used.
// - A build is GPU_L_RAYS_BUILD: the geometry's descriptions are read when it is recorded, its triangles and instances when
//   it runs. A copy or a compaction gives the structure a second address (GPU_L_RAYS_COPY).
// - A raytracing pipeline (a state object, DispatchRays: DXR 1.0) goes to the back end as its parts (GPU_R_RAYS_PIPELINE),
//   which makes a compute shader with ray queries of it (web/gpu/rays-pipeline.js).
// - Not here: serialization, geometry of boxes, collections, callable shaders.
#include <stdarg.h>
#include "d3d12.h"

#define ROOM 256   // (Direct3D 12's alignment of a structure's place)
static int said;
#define once(bit, ...) do { if (!(__atomic_fetch_or(&said, bit, __ATOMIC_RELAXED) & (bit))) rt_log("d3d12: " __VA_ARGS__); } while (0)

IMP(d3d12, Device_GetRaytracingAccelerationStructurePrebuildInfo) { u64 p = ARG(2); M64(p) = ROOM; M64(p + 8) = ROOM; M64(p + 16) = ROOM; } // (inputs, {result, scratch, update scratch: bytes})
// ---- raytracing pipelines (DXR 1.0's state objects) ----
// The parts of a state object as the text GPU_R_RAYS_PIPELINE has, then its libraries. A name may stand for a part that
// comes later (a hit group's shaders, an association's exports), so the names are gathered first, then the parts
typedef struct { char *s; size_t n, cap; } Text;
static void put(Text *t, const char *fmt, ...) {
  va_list a; va_start(a, fmt); char line[1024]; int k = vsnprintf(line, sizeof line, fmt, a); va_end(a); if (k < 0) return; if (k >= (int)sizeof line) k = sizeof line - 1;
  if (t->n + k + 1 > t->cap) { t->cap = 2 * (t->n + k + 1); t->s = realloc(t->s, t->cap); }
  memcpy(t->s + t->n, line, k + 1); t->n += k;
}
// a UTF-16 name as ASCII; "-" for none. (an export "\x01?name@@YAXXZ" is asked for as "name" or as it is: the back end goes by the first)
static const char *named(u64 p, char *to) { u32 i = 0; for (; p && i < 127 && M16(p + 2 * i); i++) to[i] = (char)M16(p + 2 * i); to[i] = 0; return i ? to : strcpy(to, "-"); }
static u32 index_of(StateObj *o, const char *name) { for (u32 i = 0; i < o->n; i++) if (!strcmp(o->names[i], name)) return i; return ~0u; }
static u32 name_new(StateObj *o, const char *name) {
  o->names = realloc(o->names, (o->n + 1) * sizeof *o->names); snprintf(o->names[o->n], sizeof *o->names, "%s", name); return o->n++;
}
IMP(d3d12, Device_CreateStateObject) { // ({type, count, parts}, riid, ppv)
  Obj *d = d3d12_obj(ARG(0)); u64 desc = ARG(1), parts = M64(desc + 8); u32 n = M32(desc + 4); char a[128], b[128], h[128], x[128];
  if (M32(desc) != 3) { once(1, "CreateStateObject of type %u: only raytracing pipelines (3) are here", M32(desc)); if (ARG(3)) M64(ARG(3)) = 0; RET(E_NOTIMPL); return; }
  StateObj *o = d3d12_new(C_STATEOBJ, sizeof(StateObj), d->console); Text t = {0}; u32 global = 0, libraries = 0; u64 bytes = 0;
  for (u32 i = 0; i < n; i++) { u64 s = parts + 16ull * i, p = M64(s + 8); if (M32(s) == 5) bytes += (M64(p + 8) + 3) & ~3ull; }
  for (u32 i = 0; i < n; i++) {
    u64 s = parts + 16ull * i, p = M64(s + 8);
    switch (M32(s)) {
    case 1: global = d3d12_id_of(M64(p)); break;
    case 5: { // (a library without a list exports all it has: those names are the back end's to find, and none is asked for here)
      u32 e = M32(p + 16); u64 l = M64(p + 24); put(&t, "library\t%llu\n", (unsigned long long)M64(p + 8));
      if (!e) once(16, "a library of ray tracing shaders without a list of its exports: they have no identifiers");
      for (u32 k = 0; k < e; k++) { named(M64(l + 24ull * k), a); named(M64(l + 24ull * k + 8), b); u32 at = name_new(o, a); put(&t, "shader\t%u\t%s\t%u\t%s\n", at, a, libraries, strcmp(b, "-") ? b : a); }
      libraries++; break;
    }
    case 11: { u32 at = name_new(o, named(M64(p), h)); if (M32(p + 8)) once(32, "a hit group of boxes: left out"); put(&t, "hit\t%u\t%s\t%s\t%s\t%s\n", at, h, named(M64(p + 16), a), named(M64(p + 24), b), named(M64(p + 32), x)); break; }
    case 7: { // an association: only a local root signature's matters here (a payload's size is the shader's own)
      u64 of = M64(p); if (M32(of) != 2) break; u32 root = d3d12_id_of(M64(M64(of + 8)));
      for (u32 k = 0; k < M32(p + 8); k++) put(&t, "local\t%u\t%s\n", root, named(M64(M64(p + 16) + 8ull * k), a));
      break;
    }
    case 6: once(64, "a collection within a state object: left out"); break;
    case 10: case 12: put(&t, "depth\t%u\n", M32(p)); break;
    default: break;   // (its configuration, its shaders', nodes, a local root signature by itself)
    }
  }
  o->ids = calloc(o->n ? o->n : 1, sizeof *o->ids);
  for (u32 i = 0; i < o->n; i++) { o->ids[i][0] = GPU_RAYS_IDENTIFIER; o->ids[i][1] = o->o.id; o->ids[i][2] = i; }
  u32 text = (u32)((t.n + 3) & ~3u); u8 *rec = rec_begin(GPU_R_RAYS_PIPELINE, (u32)(16 + text + bytes)); u32 *w = (u32 *)rec;
  w[0] = o->o.id; w[1] = global; w[2] = (u32)t.n; w[3] = (u32)bytes; memset(rec + 16, 0, text); if (t.n) memcpy(rec + 16, t.s, t.n);
  u8 *to = rec + 16 + text;
  for (u32 i = 0; i < n; i++) { u64 s = parts + 16ull * i, p = M64(s + 8); if (M32(s) == 5) { u64 k = M64(p + 8); memcpy(to, (void *)GP(M64(p)), k); to += (k + 3) & ~3ull; } }
  rec_end(); if (rt_trace) rt_log("d3d12: a raytracing pipeline, %u:\n%s", o->o.id, t.s ? t.s : ""); free(t.s);
  RET(d3d12_give(&o->o, ARG(2), ARG(3)));
}
IMP(d3d12, Device_AddToStateObject) { once(128, "AddToStateObject: not here"); if (ARG(4)) M64(ARG(4)) = 0; RET(E_NOTIMPL); }
// the object's two interfaces have a table of methods each, and one count of references
int d3d12_state_other(Obj *o, u64 riid, u64 ppv) {
  Obj *whole = d3d12_state_whole(o); StateObj *s = (StateObj *)whole; int other = o == whole ? C_STATEPROPS : C_STATEOBJ;
  if (!d3d12_has_iid(other, riid)) return 0;
  if (other == C_STATEPROPS && !s->props.of) { Obj *p = d3d12_new(C_STATEPROPS, sizeof(Obj), (int)whole->console); s->props.o = *p; s->props.of = s; free(p); }
  __atomic_add_fetch(&whole->refs, 1, __ATOMIC_RELAXED); M64(ppv) = other == C_STATEPROPS ? (uptr)&s->props : (uptr)whole; return 1;
}
Obj *d3d12_state_whole(Obj *o) { return o && o->cls == C_STATEPROPS ? &((StateObj *)((u8 *)o - __builtin_offsetof(StateObj, props)))->o : o; }
#define PROPS StateObj *self = (StateObj *)d3d12_state_whole(d3d12_obj(ARG(0)))
IMP(d3d12, StateObjectProperties_GetShaderIdentifier) { PROPS; char a[128]; u32 i = index_of(self, named(ARG(1), a)); RET(i == ~0u ? 0 : (uptr)self->ids[i]); }
IMP(d3d12, StateObjectProperties_GetShaderStackSize) { PROPS; char a[128]; RET(index_of(self, named(ARG(1), a)) == ~0u ? 0xFFFFFFFFull : 32); }   // (no stack is used: a size an app can add up)
IMP(d3d12, StateObjectProperties_GetPipelineStackSize) { PROPS; u64 v = self->stack_lo | (u64)self->stack_hi << 32; RET(v ? v : 1024); }
IMP(d3d12, StateObjectProperties_SetPipelineStackSize) { PROPS; self->stack_lo = (u32)ARG(1); self->stack_hi = (u32)(ARG(1) >> 32); }
IMP(d3d12, CommandList_SetPipelineState1) { LIST; d3d12_emit(self, GPU_L_RAYS_PIPELINE, 1)[0] = d3d12_id_of(ARG(1)); }
IMP(d3d12, CommandList_DispatchRays) { LIST; u32 *w = d3d12_emit(self, GPU_L_RAYS_DISPATCH, 25); memcpy(w, (void *)GP(ARG(1)), 100); }   // (D3D12_DISPATCH_RAYS_DESC: 88 bytes of tables, then width, height, depth)
static void size_of(List *self, u64 at, u32 type) { // where, D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_TYPE: 0 compacted, 3 current
  if (type != 0 && type != 3) { once(2, "a structure's sizes to serialize it: not here"); return; }
  u32 *w = d3d12_emit(self, GPU_L_PUT, 4); w[0] = (u32)at; w[1] = (u32)(at >> 32); w[2] = ROOM; w[3] = 0;
}
// desc: destination, inputs {type, flags, count, layout, instances or descriptions}, source (of an update), scratch; then
// what is asked of it once built: count, {where, type}
IMP(d3d12, CommandList_BuildRaytracingAccelerationStructure) {
  LIST; u64 d = ARG(1), to = M64(d), list = M64(d + 24), from = M64(d + 32);
  u32 bottom = M32(d + 8) == 1, flags = M32(d + 12), n = M32(d + 16), pointers = M32(d + 20) == 1;
  if (bottom && 8 + (u64)GPU_RAYS_WORDS * n > 65535) { once(4, "an acceleration structure of more than 5000 geometries: the rest is left out"); n = (65535 - 8) / GPU_RAYS_WORDS; }
  u32 *w = d3d12_emit(self, GPU_L_RAYS_BUILD, bottom ? 8 + GPU_RAYS_WORDS * n : 11); memset(w, 0, 4ull * (bottom ? 8 + GPU_RAYS_WORDS * n : 11));
  w[0] = (u32)to; w[1] = (u32)(to >> 32); if (flags & 32) { w[2] = (u32)from; w[3] = (u32)(from >> 32); }
  w[4] = bottom; w[5] = flags & 31; w[6] = n;
  if (!bottom) { w[8] = (u32)list; w[9] = (u32)(list >> 32); w[10] = pointers; }
  else for (u32 k = 0; k < n; k++) { // {type, flags, {transform, index format, vertex format, index count, vertex count, indices, vertices, stride}}
    u64 g = pointers ? M64(list + 8ull * k) : list + 56ull * k, t = g + 8; u32 *q = w + 8 + GPU_RAYS_WORDS * k;
    q[0] = M32(g); q[1] = M32(g + 4) & 3; if (q[0]) continue;
    q[2] = M32(t); q[3] = M32(t + 4); q[4] = M32(t + 8); q[5] = M32(t + 12); q[6] = q[4] ? M32(t + 16) : 0; q[7] = M32(t + 20);
    memcpy(q + 8, (void *)GP(t + 24), 16); q[12] = M32(t + 40);
  }
  for (u32 k = 0; k < (u32)ARG(2); k++) size_of(self, M64(ARG(3) + 16ull * k), M32(ARG(3) + 16ull * k + 8));
}
IMP(d3d12, CommandList_EmitRaytracingAccelerationStructurePostbuildInfo) { // ({where, type}, count, structures)
  LIST; u64 at = M64(ARG(1)); for (u32 k = 0; k < (u32)ARG(2); k++) size_of(self, at + 8ull * k, M32(ARG(1) + 8));
}
IMP(d3d12, CommandList_CopyRaytracingAccelerationStructure) { // (to, from, mode: 0 a copy, 1 a smaller one)
  LIST; if ((u32)ARG(3) > 1) { once(8, "CopyRaytracingAccelerationStructure in mode %u (serialization): left out", (u32)ARG(3)); return; }
  u32 *w = d3d12_emit(self, GPU_L_RAYS_COPY, 4); w[0] = (u32)ARG(1); w[1] = (u32)(ARG(1) >> 32); w[2] = (u32)ARG(2); w[3] = (u32)(ARG(2) >> 32);
}
