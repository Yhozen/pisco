// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d12/rays.hlsl: the shaders of rays.c: those of ../vulkan/rays.comp and skin.comp, as Direct3D 12 has ray
// queries (inline raytracing, shader model 6.5). rays.h has them compiled by Microsoft's dxc 1.9
// (tools/setup-toolchain.sh dxc-linux; -T cs_6_5 -E rays or skin, -O3 -Qstrip_debug -Qstrip_reflect): the tests need no compiler.
struct Cell { uint what, tri, t, place, u, v, origin, met; };
cbuffer Push : register(b0) { uint w, h, mask; };
RWStructuredBuffer<Cell> cells : register(u0);
RaytracingAccelerationStructure scene : register(t0);
uint fixed8(float x) { return uint(int(floor(x * 256 + 0.5))); }
[numthreads(8, 8, 1)] void rays(uint3 at : SV_DispatchThreadID) {
  if (at.x >= w || at.y >= h) return;
  RayDesc r; r.Origin = float3(at.x + 0.37, at.y + 0.41, -10); r.Direction = float3(0, 0, 1); r.TMin = 0.001; r.TMax = 100;
  RayQuery<RAY_FLAG_NONE> q; q.TraceRayInline(scene, RAY_FLAG_NONE, mask, r);
  while (q.Proceed()) if (q.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE && (q.CandidatePrimitiveIndex() & 1) == 0) q.CommitNonOpaqueTriangleHit();
  Cell c = (Cell)0;
  if (q.CommittedStatus() == COMMITTED_TRIANGLE_HIT) {
    float2 b = q.CommittedTriangleBarycentrics(); float3x4 m = q.CommittedObjectToWorld3x4();
    c.what = q.CommittedInstanceID() | q.CommittedInstanceIndex() << 16 | (q.CommittedTriangleFrontFace() ? 1u << 24 : 0u);
    c.tri = q.CommittedPrimitiveIndex() | q.CommittedGeometryIndex() << 16;
    c.t = fixed8(q.CommittedRayT()); c.place = fixed8(m[0][3]); c.u = fixed8(b.x); c.v = fixed8(b.y);
    c.origin = fixed8(q.WorldRayOrigin().z + q.WorldRayDirection().z);
  }
  RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_SKIP_CLOSEST_HIT_SHADER> near;   // (one query, started again for each of 4 rays)
  for (uint k = 0; k < 4; k++) {
    RayDesc n = r; n.Origin += float3(k * 3, k, 0); n.TMin = 0; n.TMax = 12.5;
    near.TraceRayInline(scene, RAY_FLAG_NONE, mask, n); near.Proceed(); if (near.CommittedStatus() != COMMITTED_NOTHING) c.met |= 1u << k;
  }
  cells[at.y * w + at.x] = c;
}
cbuffer Skin : register(b0) { float raise; uint count; };
ByteAddressBuffer from : register(t0);
RWByteAddressBuffer to : register(u0);
[numthreads(4, 1, 1)] void skin(uint i : SV_DispatchThreadID) {
  if (i >= count) return;
  float3 p = asfloat(from.Load3(28 * (i + 1))); p.z += raise; to.Store3(256 + 12 * i, asuint(p));
}
