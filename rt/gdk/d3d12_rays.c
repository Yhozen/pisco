// SPDX-License-Identifier: GPL-2.0-or-later
// d3d12.dll's acceleration structures (ID3D12Device5, ID3D12GraphicsCommandList4), for shaders with ray queries (inline
// raytracing, DXR 1.1), offered where the back end's device has ray queries (docs/native-host.md).
// - A structure is the back end's own, known by its address, which is how Direct3D 12 names one anyway. So the sizes
//   asked for are small, nothing is written there, and the scratch memory of a build is not used.
// - A build is GPU_L_RAYS_BUILD: the geometry's descriptions are read when it is recorded, its triangles and instances when
//   it runs. A copy or a compaction gives the structure a second address (GPU_L_RAYS_COPY).
// - Not here: raytracing pipelines (state objects, DispatchRays: DXR 1.0), serialization, and geometry of boxes. A device
//   cannot say that it has the queries only: tier 1.1 is said, and an app that makes a state object is refused it.
#include "d3d12.h"

#define ROOM 256   // (Direct3D 12's alignment of a structure's place)
static int said;
#define once(bit, ...) do { if (!(__atomic_fetch_or(&said, bit, __ATOMIC_RELAXED) & (bit))) rt_log("d3d12: " __VA_ARGS__); } while (0)

IMP(d3d12, Device_GetRaytracingAccelerationStructurePrebuildInfo) { u64 p = ARG(2); M64(p) = ROOM; M64(p + 8) = ROOM; M64(p + 16) = ROOM; } // (inputs, {result, scratch, update scratch: bytes})
IMP(d3d12, Device_CreateStateObject) { // (desc, riid, ppv)
  once(1, "CreateStateObject: raytracing pipelines are not here (shaders with ray queries are)"); if (ARG(3)) M64(ARG(3)) = 0; RET(E_NOTIMPL);
}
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
