// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11/triangle: a geometry shader that passes a triangle on. The program makes it, binds it, reads it back
// and takes it off before it draws: WebGPU has no geometry stage, so ours draws nothing with one bound.
struct V { float4 pos : SV_Position; float3 col : COLOR; };
[maxvertexcount(3)] void main(triangle V v[3], inout TriangleStream<V> o) { for (int i = 0; i < 3; i++) o.Append(v[i]); }
