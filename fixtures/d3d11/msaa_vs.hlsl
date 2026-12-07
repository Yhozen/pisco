// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11/msaa: triangles of one colour at a depth
struct In { float3 pos : POSITION; float4 col : COLOR; };
struct Out { float4 pos : SV_Position; float4 col : COLOR; };
Out main(In i) { Out o; o.pos = float4(i.pos, 1); o.col = i.col; return o; }
