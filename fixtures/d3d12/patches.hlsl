// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d12/patches.hlsl: the shaders of patches.c. patches.h has them compiled by Windows' d3dcompiler_47.dll (vs_5_0,
// hs_5_0, ds_5_0, ps_5_0, optimized, without debug data): the tests need no shader compiler.
struct V { float4 pos : SV_Position; float3 col : COLOR; };
struct C { float e[3] : SV_TessFactor; float i : SV_InsideTessFactor; };
// drawn without its hull and domain shader: a position, and all that the pixel shader reads
V vs(uint i : SV_VertexID) {
  float2 p[6] = { {-1, 1}, {0.5, 1}, {-1, -0.5}, {0.5, 1}, {0.5, -0.5}, {-1, -0.5} };
  V o; o.pos = float4(p[i % 6], 0.5, 1); o.col = float3(i < 3 ? 1 : 0, i < 3 ? 0 : 1, 0.2); return o;
}
C factors(InputPatch<V, 3> p) { C c; c.e[0] = c.e[1] = c.e[2] = c.i = 1; return c; }
[domain("tri")][partitioning("integer")][outputtopology("triangle_cw")][outputcontrolpoints(3)][patchconstantfunc("factors")]
V hs(InputPatch<V, 3> p, uint i : SV_OutputControlPointID) { return p[i]; }
[domain("tri")] V ds(C c, float3 b : SV_DomainLocation, const OutputPatch<V, 3> p) {
  V o; o.pos = p[0].pos * b.x + p[1].pos * b.y + p[2].pos * b.z; o.col = p[0].col * b.x + p[1].col * b.y + p[2].col * b.z; return o;
}
float4 ps(V v) : SV_Target { return float4(v.col, 1); }
