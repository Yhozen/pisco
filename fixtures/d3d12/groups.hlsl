// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d12/groups.hlsl: the shaders of groups.c, in shader model 6. groups.h has them compiled by Microsoft's dxc 1.9
// (tools/setup-toolchain.sh dxc-linux; fixtures/d3d12/groups.sh says how): the tests need no compiler.
cbuffer Push : register(b0) { uint3 groups; uint at; };
RWByteAddressBuffer words : register(u0);

// the arguments of a dispatch, written by the GPU: nobody else knows how many groups it has
[numthreads(1, 1, 1)] void cs_args() { words.Store3(at, groups); }
// what a dispatch ran: its threads, a sum of their numbers, the groups whose threads are not its own, and its last group
[numthreads(4, 2, 1)] void cs_count(uint3 t : SV_DispatchThreadID, uint3 g : SV_GroupID, uint3 i : SV_GroupThreadID) {
  words.InterlockedAdd(at, 1); words.InterlockedAdd(at + 4, t.x * 31 + t.y * 1009 + t.z * 65537 + 1);
  if (any(t != g * uint3(4, 2, 1) + i)) words.InterlockedAdd(at + 8, 1);
  words.InterlockedMax(at + 12, g.x); words.InterlockedMax(at + 16, g.y); words.InterlockedMax(at + 20, g.z);
}
