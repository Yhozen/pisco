// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11/compute: each thread reads one number of a structured buffer and writes an item of another
struct Item { uint index; uint value; float half_; int signed_; };
StructuredBuffer<uint> input : register(t0);
RWStructuredBuffer<Item> items : register(u0);
cbuffer Params : register(b0) { uint scale; uint offset; uint2 pad; };
[numthreads(16, 1, 1)]
void main(uint3 id : SV_DispatchThreadID) {
  Item it;
  it.index = id.x;
  it.value = input[id.x] * scale + offset;
  it.half_ = id.x * 0.5;
  it.signed_ = (int)id.x - 32;
  items[id.x] = it;
}
