// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11/textures: a slice of a 2D texture array
Texture2DArray tex : register(t0);
SamplerState smp : register(s0);
float4 main(float4 pos : SV_Position, float3 uvw : TEXCOORD0) : SV_Target { return tex.Sample(smp, uvw); }
