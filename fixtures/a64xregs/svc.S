// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/a64xregs: a Darwin platform call (svc #0x80, X16 0x80000000) between register writes and reads
// (tests/a64xregs/run.sh, whose runtime's SVC80 sets X0 to X0 * 3 + X3): with LIFTER_A64_XREGS=scalar the lifted code
// must hand x0, x3 and x16 to the runtime's X before the call and take x0 back after it. work(k) is k * 3 + 6
	.text
	.globl	work
work:
	mov	x3, #5
	movz	x16, #0x8000, lsl #16
	svc	#0x80
	add	x0, x0, #1
	ret
