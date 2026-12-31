// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d12/sm6.hlsl: the shaders of sm6.c, in shader model 6. sm6.h has them compiled by Microsoft's dxc 1.9
// (tools/setup-toolchain.sh dxc-linux; fixtures/d3d12/sm6.sh says how): the tests need no compiler.
cbuffer Push : register(b0) { uint n, first, slices; };
RWByteAddressBuffer sums : register(u0);
RWBuffer<uint> small : register(u1);          // (its view: R16_UINT)
RWTexture2D<uint> tiles : register(u2);       // (72x64: 64 tiles of 8x8, and one more beside the first)
uint2 tile(uint t) { return t < 64 ? uint2(t & 7, t >> 3) * 8 : uint2(64, 0); }

// one dispatch a tile, all side by side; and all of them into the last tile, where the largest stays
[numthreads(8, 8, 1)] void cs_fill(uint3 at : SV_DispatchThreadID, uint i : SV_GroupIndex) { tiles[tile(n) + at.xy] = n * 64 + i; InterlockedMax(tiles[tile(64) + at.xy], n * 64 + i + 1); }
// a tile another dispatch wrote: right only when it waited for that one
[numthreads(1, 1, 1)] void cs_sum() { uint s = 0; for (uint i = 0; i < 64; i++) s = s * 31 + tiles[tile(64 - n) + uint2(i & 7, i >> 3)]; sums.Store(4 * (first + 64 - n), s); }
[numthreads(8, 8, 1)] void cs_twice(uint3 at : SV_DispatchThreadID) { tiles[tile(n) + at.xy] = tiles[tile(n) + at.xy] * 2 + 1; }

// elements of 16 bits, each pixel its own: two pixels write into one word
float4 vs_all(uint i : SV_VertexID) : SV_Position { return float4(i == 1 ? 3 : -1, i == 2 ? 3 : -1, 0.5, 1); }
float4 ps_small(float4 p : SV_Position) : SV_Target { uint2 at = uint2(p.xy); small[at.y * 32 + at.x] = at.x * 1000 + at.y; return float4(at / 255.0, 0, 1); }

// a geometry shader that works its triangles out: each one it gets becomes a quad in each slice, smaller from one to the next
struct G { float4 pos : SV_Position; float4 colour : COLOR; };
struct L { float4 pos : SV_Position; float4 colour : COLOR; uint slice : SV_RenderTargetArrayIndex; };
G vs_corner(uint i : SV_VertexID) { G o; o.pos = float4(i % 3, i / 3, 0, 1); o.colour = float4(i / 3 + 1, i % 3 + 1, 1, 255) / 255.0; return o; }
[maxvertexcount(16)] void gs_slices(triangle G t[3], uint id : SV_PrimitiveID, inout TriangleStream<L> o) {
  for (uint s = 0; s < slices; s++) {
    float2 lo = float2(2 * t[0].pos.y, id + s), hi = float2(16 - s - id, 16 - id);
    for (uint k = 0; k < 4; k++) {
      float2 at = float2(k & 1 ? hi.x : lo.x, k & 2 ? hi.y : lo.y); L l; l.pos = float4(at.x / 8 - 1, 1 - at.y / 8, 0.5, 1);
      l.colour = t[0].colour + t[1].colour * s; l.slice = s; o.Append(l);
    }
    o.RestartStrip();
  }
}
float4 ps_colour(L l) : SV_Target { return l.colour; }
