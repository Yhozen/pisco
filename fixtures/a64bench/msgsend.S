// SPDX-License-Identifier: GPL-2.0-or-later
// objc_msgSend's shape (objc4's arm64 CacheLookup, simplified: no PAC, no preoptimized caches), reached through a
// dyld stub (adrp; ldr; br x16) as every cross-image call on iOS is
	.text
	.globl msg
	.p2align 2
msg:	adrp x16, msg_ptr
	ldr x16, [x16, :lo12:msg_ptr]
	br x16
	.p2align 2
objc_msgSend:
	ldr x16, [x0]              // isa
	ldr x10, [x16, #16]        // buckets
	ldr w11, [x16, #24]        // mask
	and w13, w1, w11
	add x12, x10, x13, lsl #4
1:	ldp x9, x17, [x12]
	cmp x9, x1
	b.ne 2f
	br x17                     // a hit: the method, as a tail call
2:	cbz x9, 3f
	add w13, w13, #1
	and w13, w13, w11
	add x12, x10, x13, lsl #4
	b 1b
3:	brk #0
	.data
	.p2align 3
msg_ptr: .quad objc_msgSend
	.text
	.globl _start
_start:	// x0: the workload; returns its checksum in x0 to the caller's x30 (the harness's sentinel)
	stp x29, x30, [sp, #-16]!
	bl work
	ldp x29, x30, [sp], #16
	ret
