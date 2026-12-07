// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11/cube: the vertex shader's constant buffer is b0 (the pixel shader has another buffer at b0)
cbuffer Frame : register(b0) { float4x4 mvp; };
struct In { float3 pos : POSITION; float2 uv : TEXCOORD0; float shade : TEXCOORD1; };
struct Out { float4 pos : SV_Position; float2 uv : TEXCOORD0; float shade : TEXCOORD1; };
Out main(In i) { Out o; o.pos = mul(mvp, float4(i.pos, 1)); o.uv = i.uv; o.shade = i.shade; return o; }
