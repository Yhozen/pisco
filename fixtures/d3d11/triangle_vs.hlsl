// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11/triangle: a position and a colour per vertex, passed on
struct In { float2 pos : POSITION; float3 col : COLOR; };
struct Out { float4 pos : SV_Position; float3 col : COLOR; };
Out main(In i) { Out o; o.pos = float4(i.pos, 0, 1); o.col = i.col; return o; }
