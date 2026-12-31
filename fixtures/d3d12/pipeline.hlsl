// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d12/pipeline.hlsl: the library of pipeline.c, a raytracing pipeline (DXR 1.0: ray generation, miss, any-hit and closest
// hit shaders). pipeline.h has it compiled by Microsoft's dxc 1.9 (tools/setup-toolchain.sh dxc-linux; -T lib_6_3 -O3 -Qstrip_debug
// -Qstrip_reflect): the tests need no compiler.
struct Cell { uint what, tri, t, place, u, v, seen, shade; };
struct Look { uint what, tri, t, place, u, v, seen; };
struct Shade { uint lit; };
struct Where { float2 at; };
cbuffer Push : register(b0) { uint mask, first; };
cbuffer Own : register(b1) { float reach; };
RWStructuredBuffer<Cell> cells : register(u0);
RaytracingAccelerationStructure scene : register(t0);
uint fixed8(float x) { return uint(int(floor(x * 256 + 0.5))); }
[shader("raygeneration")] void begin() {
  uint3 at = DispatchRaysIndex(), n = DispatchRaysDimensions();
  RayDesc r; r.Origin = float3(at.x + 0.37, at.y + 0.41, -10); r.Direction = float3(0, 0, 1); r.TMin = 0.001; r.TMax = reach;
  Look l = (Look)0; l.seen = 0; TraceRay(scene, RAY_FLAG_NONE, mask, 0, 2, first, r, l);
  Shade s; s.lit = 0; r.Origin += float3(3, 1, 0); TraceRay(scene, RAY_FLAG_SKIP_CLOSEST_HIT_SHADER | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH, mask, 1, 2, 2, r, s);
  Cell c; c.what = l.what; c.tri = l.tri; c.t = l.t; c.place = l.place; c.u = l.u; c.v = l.v; c.seen = l.seen; c.shade = s.lit; cells[at.y * n.x + at.x] = c;
}
[shader("miss")] void nothing(inout Look l) { l.what = 0x100; l.t = fixed8(RayTCurrent()); }
[shader("miss")] void elsewhere(inout Look l) { l.what = 0x200; l.t = fixed8(WorldRayDirection().z * 3 + WorldRayOrigin().z); }
[shader("miss")] void lit(inout Shade s) { s.lit = 1; }
void told(inout Look l, float2 b, uint by) {
  float3x4 m = ObjectToWorld3x4(); l.what = by << 12 | InstanceID() | InstanceIndex() << 16 | (HitKind() == HIT_KIND_TRIANGLE_FRONT_FACE ? 1u << 24 : 0u);
  l.tri = PrimitiveIndex(); l.t = fixed8(RayTCurrent()); l.place = fixed8(m[0][3]); l.u = fixed8(b.x); l.v = fixed8(b.y);
}
[shader("closesthit")] void plain(inout Look l, in BuiltInTriangleIntersectionAttributes b) { told(l, b.barycentrics, 1); l.seen += fixed8(ObjectRayOrigin().z) << 8; }
// (a ray of its own, onward from where this one met something: the pipeline's second level)
[shader("closesthit")] void through(inout Look l, in Where b) {
  told(l, b.at, 2); RayDesc r; r.Origin = WorldRayOrigin() + WorldRayDirection() * (RayTCurrent() + 0.01); r.Direction = WorldRayDirection(); r.TMin = 0; r.TMax = 50;
  Look o = (Look)0; TraceRay(scene, RAY_FLAG_NONE, 0xFF, 0, 2, 0, r, o); l.seen += (o.what & 0xF0F) << 8; l.t += RayTCurrent() > 0 ? 0 : 1;
}
[shader("anyhit")] void odd(inout Look l, in BuiltInTriangleIntersectionAttributes b) { l.seen++; if (PrimitiveIndex() & 1) IgnoreHit(); }
[shader("anyhit")] void lower(inout Look l, in BuiltInTriangleIntersectionAttributes b) { l.seen += 16; if (b.barycentrics.y > 0.5) IgnoreHit(); if (b.barycentrics.x > 0.5) AcceptHitAndEndSearch(); }
[shader("anyhit")] void shade(inout Shade s, in BuiltInTriangleIntersectionAttributes b) { if (PrimitiveIndex() & 1) IgnoreHit(); }
