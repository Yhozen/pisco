// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11/rtt: a quad that shows the texture drawn into
struct In { float2 pos : POSITION; float2 uv : TEXCOORD0; };
struct Out { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
Out main(In i) { Out o; o.pos = float4(i.pos, 0, 1); o.uv = i.uv; return o; }
