// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11/textures: a quad with three texture coordinates (u, v, and a slice, a cube face or a level)
struct In { float2 pos : POSITION; float3 uvw : TEXCOORD0; };
struct Out { float4 pos : SV_Position; float3 uvw : TEXCOORD0; };
Out main(In i) { Out o; o.pos = float4(i.pos, 0, 1); o.uvw = i.uvw; return o; }
