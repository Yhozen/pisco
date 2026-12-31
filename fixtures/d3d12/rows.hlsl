// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d12/rows.hlsl: the shaders of rows.c. rows.h has them compiled by Windows' d3dcompiler_47.dll (vs_5_0, ps_5_0,
// optimized, without debug data): the tests need no shader compiler.
cbuffer A : register(b0) { uint4 at[4]; };        // (the row each of the 16 columns reads)
cbuffer B : register(b1) { float4 few[13]; };     // (compiled as cb1[13], dynamicIndexed; the buffers bound are larger)
struct V { float4 pos : SV_Position; nointerpolation float4 read : COLOR; nointerpolation uint row : ROW; };
V vs(uint i : SV_VertexID, uint n : SV_InstanceID) {
  V o; o.pos = float4((n + (i & 1)) / 8.0 - 1, 1 - 2.0 * (i >> 1), 0.5, 1); o.row = at[n >> 2][n & 3]; o.read = few[o.row]; return o;
}
float4 ps(V v) : SV_Target { return (uint(v.pos.y) & 8) ? few[v.row] : v.read; }
