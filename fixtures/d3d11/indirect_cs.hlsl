// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11/indirect: one thread writes the arguments of two of the three draws into the buffer they are drawn from
RWByteAddressBuffer args : register(u0);
[numthreads(1, 1, 1)]
void main() {
  args.Store4(0, uint4(4, 4, 4, 2));    // DrawInstancedIndirect: 4 vertices (a strip), 4 instances, first vertex 4 (row 1), first instance 2
  args.Store4(36, uint4(6, 5, 0, 12));  // DrawIndexedInstancedIndirect at 36: 6 indices, 5 instances, first index 0, base vertex 12 (row 3)
  args.Store(52, 0);                    // and its first instance
}
