// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/a64flags: a function whose flags run on into another one's code, which the lifter's chunks split
// (tests/a64flags/run.sh). work(k) returns, over x = k down to 1, the count of x below 5 plus one when some x is 5:
// split compares x with 5 and falls through into tail, which tail's own callers (never) make a function start, so
// with LIFTER_A64_FLAGS=abi the compare's flags must reach tail's chunk through the globals
	.text
	.globl	work
work:
	stp	x29, x30, [sp, #-32]!
	stp	x19, x20, [sp, #16]
	mov	x19, x0
	mov	x20, #0
	cbz	x19, 2f
1:	mov	x0, x19
	mov	x1, #5
	bl	split
	add	x20, x20, x0
	subs	x19, x19, #1
	b.ne	1b
2:	mov	x0, x20
	ldp	x19, x20, [sp, #16]
	ldp	x29, x30, [sp], #32
	ret
split:
	cmp	x0, x1
tail:
	cset	x0, lt
	cinc	x0, x0, eq
	ret
never:
	stp	x29, x30, [sp, #-16]!
	bl	tail
	ldp	x29, x30, [sp], #16
	ret
