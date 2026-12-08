// SPDX-License-Identifier: GPL-2.0-or-later
// cs_ops: shader model 5.0 operations a translator gets wrong easily, each result one word of Out. The inputs come
// from buffers, so the compiler cannot fold them. tests/dxbc.sh runs it on WebGPU (Chrome) and compares Out with what
// Direct3D 11 under Wine wrote (cs_ops.expected, made by tools/dxbc-wgsl/record.sh).
//   In[0] = (asuint(1.5), 7, asuint(-7), 0x80000000)   In[1] = (0x12345678, 3, asuint(pi), asuint(+inf))
//   In[2] = (asuint(-2.5), 0xffffffff, 33, 0x00f0)     In[3] = (asuint(0.3), 0x3c00, asuint(2.0), a quiet NaN)
//   T: a 4x4 texture array of 2 layers, rgba32float, texel (x, y, layer, 1) at mip 0; S: point sampling, clamp
StructuredBuffer<uint4> In : register(t0);
Texture2DArray<float4> T : register(t1);
SamplerState S : register(s0);
RWStructuredBuffer<uint> Out : register(u0);
RWByteAddressBuffer Raw : register(u1);
cbuffer K : register(b0) { uint4 k; float4 kf; }  // k = (0, 1, 2, 3), kf = (0.25, 0.5, 0.75, 1)

groupshared uint gs[64];

[numthreads(64, 1, 1)]
void main(uint3 tid : SV_DispatchThreadID, uint gi : SV_GroupIndex) {
  uint4 a = In[0], b = In[1], c = In[2], d = In[3];
  float fa = asfloat(a.x), pi = asfloat(b.z), fm = asfloat(c.x), f3 = asfloat(d.x);
  int ia = (int)a.z, imin = (int)a.w;
  gs[gi] = gi * 3;
  GroupMemoryBarrierWithGroupSync();
  InterlockedAdd(gs[0], 1);
  InterlockedAdd(Out[200], gi + 1);
  GroupMemoryBarrierWithGroupSync();
  if (gi != 0) return;
  uint o = 0;
  // float arithmetic
  Out[o++] = asuint(fa * pi + 1.0);
  Out[o++] = asuint(fa / pi);
  Out[o++] = asuint(rsqrt(fa));
  Out[o++] = asuint(sqrt(pi));
  Out[o++] = asuint(rcp(fm));
  Out[o++] = asuint(exp2(fa));
  Out[o++] = asuint(log2(pi));
  Out[o++] = asuint(frac(fm));
  Out[o++] = asuint(round(fm));
  Out[o++] = asuint(floor(fm));
  Out[o++] = asuint(ceil(fm));
  Out[o++] = asuint(trunc(fm));
  Out[o++] = asuint(saturate(fm));
  Out[o++] = asuint(saturate(f3 * 4.0));
  Out[o++] = asuint(abs(fm) + -fa);
  Out[o++] = asuint(min(fa, pi) + max(fm, f3));
  Out[o++] = asuint(dot(float3(fa, pi, fm), float3(f3, fa, pi)));
  Out[o++] = asuint(dot(float4(fa, pi, fm, 1), float4(f3, fa, pi, 2)));
  float s, co; sincos(pi * 0.25, s, co);
  Out[o++] = asuint(s); Out[o++] = asuint(co);
  Out[o++] = asuint(asfloat(d.w) == asfloat(d.w + k.x) ? 1.0 : 2.0);       // a NaN is unequal to itself
  Out[o++] = asuint(asfloat(d.w) < 1.0 || asfloat(d.w) >= 1.0 ? 1.0 : 2.0);
  Out[o++] = asuint(1.0 / (fa - fa));                                        // +inf
  // conversions
  Out[o++] = (uint)(int)fm;
  Out[o++] = (uint)(fa * 3.0);
  Out[o++] = asuint((float)ia);
  Out[o++] = asuint((float)c.y);
  Out[o++] = f32tof16(fa);
  Out[o++] = asuint(f16tof32(d.y));
  Out[o++] = f32tof16(f3) | (f32tof16(fm) << 16);
  Out[o++] = (uint)(int)asfloat(b.w);   // out of range
  // integers
  Out[o++] = a.y * b.y + c.y;
  Out[o++] = (uint)(ia * (int)b.y);
  Out[o++] = b.x / a.y;
  Out[o++] = b.x % a.y;
  Out[o++] = b.x / (k.x);              // by zero: all ones
  Out[o++] = (uint)(-ia);
  Out[o++] = (uint)min(ia, (int)a.y) ^ max(a.y, b.y);
  Out[o++] = (uint)max(ia, imin);
  Out[o++] = b.x << c.z;                // the shift is taken modulo 32
  Out[o++] = (uint)(ia >> 1);
  Out[o++] = b.x >> 4;
  Out[o++] = (b.x & 0xff00ff00) | (c.w ^ a.y);
  Out[o++] = ~b.x;
  Out[o++] = countbits(b.x);
  Out[o++] = firstbithigh(c.w);
  Out[o++] = firstbitlow(c.w);
  Out[o++] = (uint)firstbithigh(ia);
  Out[o++] = firstbithigh(k.x);         // none: all ones
  Out[o++] = (b.x >> 8) & 0xfff;        // ubfe
  Out[o++] = (uint)(((int)b.x << 4) >> 20);   // ibfe
  Out[o++] = (b.x & ~0x0ff0u) | ((a.y << 4) & 0x0ff0u);   // bfi
  Out[o++] = reversebits(b.x);
  Out[o++] = (ia < (int)a.y) ? 11 : 12;
  Out[o++] = (a.z < a.y) ? 11 : 12;     // unsigned
  Out[o++] = (fm >= f3) ? 11 : 12;
  // flow control
  uint acc = 0;
  for (uint i = 0; i < 20; i++) { if (i == k.w) continue; if (i > a.y + 3) break; acc += i * i; }
  Out[o++] = acc;
  uint sw = 0;
  [loop] for (uint j = 0; j < 4; j++) {
    switch (k[j]) { case 0: sw += 1; break; case 1: case 2: sw += 10; break; default: sw += 100; break; }
  }
  Out[o++] = sw;
  // thread group memory and atomics
  Out[o++] = gs[0];
  Out[o++] = gs[63];
  // raw buffers
  Raw.Store2(8, uint2(b.x, a.y));
  Out[o++] = Raw.Load(8) + Raw.Load(12);
  // textures: load, sample, offsets, gather, size
  float4 t = T.Load(int4(1, 2, 1, 0));
  Out[o++] = asuint(t.x + 10 * t.y + 100 * t.z);
  t = T.SampleLevel(S, float3(kf.y + 0.125, kf.x + 0.125, 1.0), 0);
  Out[o++] = asuint(t.x + 10 * t.y + 100 * t.z);
  t = T.SampleLevel(S, float3(kf.x + 0.125, kf.x + 0.125, 0.0), 0, int2(1, -1));
  Out[o++] = asuint(t.x + 10 * t.y + 100 * t.z);
  t = T.GatherGreen(S, float3(kf.y, kf.y, 1.0));
  Out[o++] = asuint(t.x + 10 * t.y + 100 * t.z + 1000 * t.w);
  uint w, h, n, m;
  T.GetDimensions(0, w, h, n, m);
  Out[o++] = w + 10 * h + 100 * n + 1000 * m;
  Out[o++] = o;
}
