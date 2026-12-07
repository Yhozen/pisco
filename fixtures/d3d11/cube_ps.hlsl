// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11/cube: the texture times a tint (the pixel shader's own b0) and the face's shade
cbuffer Tint : register(b0) { float4 tint; float4 bias; };
Texture2D tex : register(t0);
SamplerState smp : register(s0);
float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0, float shade : TEXCOORD1) : SV_Target {
  return tex.Sample(smp, uv) * tint * shade + bias;
}
