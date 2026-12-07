// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11/rtt: the render target, sampled with point filtering (its registers are not the first: t2, s1)
Texture2D tex : register(t2);
SamplerState smp : register(s1);
float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target { return tex.Sample(smp, uv); }
