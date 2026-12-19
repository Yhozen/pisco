// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/a64ic: calls whose callee ends in a br to mA or mB, for the lifter's inline caches (LIFTER_A64_IC), which
// copy a callee into the call site up to that br (tests/a64ic/run.sh). work(k):
//   k = 0: fcd's fcmp of 1.0 with 2.0 decides the br; the flags say equal before the call: mB's 77 (mA's is 5)
//   k = 1: atom adds 1 to a counter with ldadd before its br: the counter, 1
//   k = 2: simd adds d1 to d0 (1.0 each) before its br: d0, 2
// The test predicts mA at every call: at k = 0 the copy must take fcmp's flags, and at k = 1 and 2, where the br goes
// to mB, a copy that ran must not leave its writes behind for the call to do again
	.arch	armv8.1-a
	.text
	.globl	work
work:
	stp	x29, x30, [sp, #-16]!
	cbz	x0, 1f
	cmp	x0, #1
	b.eq	2f
	fmov	d0, #1.0
	fmov	d1, #1.0
	bl	simd
	fcvtzs	x0, d0
	b	9f
1:	fmov	d0, #1.0
	fmov	d1, #2.0
	cmp	x0, x0
	bl	fcd
	b	9f
2:	adrp	x9, counter
	add	x9, x9, :lo12:counter
	str	wzr, [x9]
	bl	atom
	adrp	x9, counter
	add	x9, x9, :lo12:counter
	ldr	w0, [x9]
9:	ldp	x29, x30, [sp], #16
	ret
fcd:
	adr	x16, mA
	fcmp	d0, d1
	b.eq	1f
	adr	x16, mB
1:	br	x16
atom:
	adrp	x9, counter
	add	x9, x9, :lo12:counter
	mov	w10, #1
	ldadd	w10, w11, [x9]
	adr	x16, mB
	br	x16
simd:
	fadd	d0, d0, d1
	adr	x16, mB
	br	x16
mA:
	mov	x0, #5
	ret
mB:
	mov	x0, #77
	ret
	.data
	.p2align 2
counter:
	.word	0
