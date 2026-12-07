// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11/textures: a face of a cube map, the direction made from the quad's coordinates and the face's number
TextureCube tex : register(t1);
SamplerState smp : register(s0);
float4 main(float4 pos : SV_Position, float3 uvw : TEXCOORD0) : SV_Target {
  float u = uvw.x * 2 - 1, v = uvw.y * 2 - 1; int f = (int)uvw.z;
  float3 d = f == 0 ? float3(1, -v, -u) : f == 1 ? float3(-1, -v, u) : f == 2 ? float3(u, 1, v) : f == 3 ? float3(u, -1, -v) : f == 4 ? float3(u, -v, 1) : float3(-u, -v, -1);
  return tex.Sample(smp, d);
}
