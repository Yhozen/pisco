// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11/textures: one level of a texture
Texture2D tex : register(t2);
SamplerState smp : register(s0);
float4 main(float4 pos : SV_Position, float3 uvw : TEXCOORD0) : SV_Target { return tex.SampleLevel(smp, uvw.xy, uvw.z); }
