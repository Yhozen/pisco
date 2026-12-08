// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11/indirect: a square's corner from the vertex id, its row from the vertex id / 4 (so the first vertex or
// the base vertex picks the row); its place and colour from a buffer stepped per instance (so the first instance
// picks them). SV_InstanceID is not read: Direct3D 11's leaves the first instance out, WebGPU's counts it
struct In { uint vid : SV_VertexID; float4 place : PLACE; float4 col : COLOR; };
struct Out { float4 pos : SV_Position; float4 col : COLOR; };
Out main(In i) {
  uint c = i.vid & 3, row = i.vid >> 2;
  Out o;
  o.pos = float4(i.place.x + 0.18 * (c & 1), 0.75 - 0.45 * row - 0.3 * (c >> 1), 0.5, 1);
  o.col = i.col;
  return o;
}
