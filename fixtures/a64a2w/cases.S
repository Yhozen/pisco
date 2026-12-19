// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/a64a2w: forms tools/aotjit/a2w.py once translated wrongly (tests/a64a2w/run.sh). work(k):
//   k = 0: ldp x0, x1, [x0] from a pair 1, 2: x0 * 16 + x1, 0x12 (x1 is loaded from the base before x0's load)
//   k = 1: mov d0, v1.d[1] with v1 = 3, 7: d0 plus v0's high lane shifted by 8, 7 (the high lane, the rest of v0 zero)
//   k = 2: movi v0.4s, #0x12, msl #8: lanes of 0x12ff (msl shifts ones in): the low 8 bytes, 0x000012ff000012ff
	.text
	.globl	work
work:
	adrp	x9, pair
	add	x9, x9, :lo12:pair
	cbz	x0, 1f
	cmp	x0, #1
	b.eq	2f
	movi	v0.4s, #0x12, msl #8
	str	q0, [x9, #16]
	ldr	x0, [x9, #16]
	ret
1:	mov	x0, x9
	ldp	x0, x1, [x0]
	add	x0, x1, x0, lsl #4
	ret
2:	ldr	q1, [x9, #32]
	mov	d0, v1.d[1]
	str	q0, [x9, #16]
	ldr	x0, [x9, #16]
	ldr	x1, [x9, #24]
	add	x0, x0, x1, lsl #8
	ret
	.data
	.p2align 4
pair:
	.quad	1, 2
	.quad	0, 0
	.quad	3, 7
