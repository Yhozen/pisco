// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11/rtt: quads of one colour with alpha
struct In { float2 pos : POSITION; float4 col : COLOR; };
struct Out { float4 pos : SV_Position; float4 col : COLOR; };
Out main(In i) { Out o; o.pos = float4(i.pos, 0, 1); o.col = i.col; return o; }
