// SPDX-License-Identifier: GPL-2.0-or-later
// vs_ps: a vertex shader and a pixel shader that link by their signatures (entry points vs and ps), with what a stage
// interface can hold: packed registers, an integer passed flat, centroid and noperspective, the vertex and instance
// ids, front faces, the depth written, discard, comparison sampling, cube and array textures and multisampled loads.
cbuffer Frame : register(b0) { float4x4 mvp; float4 tint; uint4 mode; }
cbuffer Object : register(b2) { float4 offsets[8]; }
struct VsIn { float3 pos : POSITION; float2 uv : TEXCOORD0; float3 normal : NORMAL; uint id : BLENDINDICES; };
struct Varyings {
  float4 pos : SV_Position;
  float2 uv : TEXCOORD0;
  float fog : TEXCOORD1;
  centroid float3 normal : NORMAL;
  nointerpolation uint id : TEXCOORD2;
  noperspective float2 screen : TEXCOORD3;
};
Varyings vs(VsIn i, uint vid : SV_VertexID, uint iid : SV_InstanceID) {
  Varyings o;
  float3 p = i.pos + offsets[(vid + iid) & 7].xyz;
  o.pos = mul(mvp, float4(p, 1));
  o.uv = i.uv;
  o.fog = saturate(o.pos.z / o.pos.w);
  o.normal = normalize(i.normal);
  o.id = i.id ^ iid;
  o.screen = o.pos.xy / o.pos.w;
  return o;
}

Texture2D<float4> albedo : register(t0);
Texture2DArray<float4> layers : register(t1);
TextureCube<float4> sky : register(t2);
Texture2D<float> shadow : register(t3);
Texture2DMS<float4> msaa : register(t4);
Texture2D<uint> ids : register(t5);
SamplerState linear_ : register(s0);
SamplerComparisonState cmp : register(s1);
struct PsOut { float4 color : SV_Target0; uint id : SV_Target1; float depth : SV_Depth; };
PsOut ps(Varyings i, bool front : SV_IsFrontFace) {
  float4 c = albedo.Sample(linear_, i.uv) * tint;
  c += layers.SampleBias(linear_, float3(i.uv, i.id & 3), -1.0, int2(1, 0));
  c += sky.SampleLevel(linear_, i.normal, 2.0);
  c += albedo.SampleGrad(linear_, i.uv, ddx(i.uv) * 2, ddy_fine(i.uv));
  c *= shadow.SampleCmp(cmp, i.uv, i.fog);
  c += shadow.GatherCmpRed(cmp, i.uv, 0.5);
  c += msaa.Load(int2(i.pos.xy), 1) + ids.Load(int3(i.pos.xy, 0)).xxxx;
  if (c.a < 0.01) discard;
  clip(c.r - 0.001);
  PsOut o;
  o.color = front ? c : c.bgra;
  o.id = i.id * 2 + mode.x;
  o.depth = i.pos.z * 0.5;
  return o;
}
