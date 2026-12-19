// SPDX-License-Identifier: GPL-2.0-or-later
// cpy(d, s, n): memcpy (the blocks must not overlap), 64 bytes a turn, then a byte at a time; returns d
// fill(d, c, n): memset, 64 bytes a turn, then a byte at a time; returns d
.globl cpy
cpy: mov x3, x0
  cmp x2, #64
  b.lo 2f
1: ldp q0, q1, [x1]
  ldp q2, q3, [x1, #32]
  add x1, x1, #64
  sub x2, x2, #64
  stp q0, q1, [x3]
  stp q2, q3, [x3, #32]
  add x3, x3, #64
  cmp x2, #64
  b.hs 1b
2: cbz x2, 4f
3: ldrb w4, [x1], #1
  strb w4, [x3], #1
  subs x2, x2, #1
  b.ne 3b
4: ret
.globl fill
fill: mov x3, x0
  dup v0.16b, w1
  cmp x2, #64
  b.lo 2f
1: stp q0, q0, [x3]
  stp q0, q0, [x3, #32]
  add x3, x3, #64
  sub x2, x2, #64
  cmp x2, #64
  b.hs 1b
2: cbz x2, 4f
3: strb w1, [x3], #1
  subs x2, x2, #1
  b.ne 3b
4: ret
