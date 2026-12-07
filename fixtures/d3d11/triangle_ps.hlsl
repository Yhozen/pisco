// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11/triangle: the interpolated colour
struct In { float4 pos : SV_Position; float3 col : COLOR; };
float4 main(In i) : SV_Target { return float4(i.col, 1); }
