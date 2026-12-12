---
title: A lock op on an operand that is not aligned no longer stops the app
---
`xchg` with memory, `xadd`, `cmpxchg` and the `lock` forms are wasm atomics in the lifted C, and a wasm atomic on an
address that is not a multiple of its size traps: the app stopped where the CPU goes on. Now an operand that is not
aligned goes to a slow path out of line. Inside an aligned 8-byte word it is a compare-exchange of the word, atomic
as on the CPU; across 8 bytes it is a plain read and write (wasm has nothing atomic that covers it). The six forms
are gone from `tools/proofs/x86/known32.txt`.

- **Tests**: five more forms on an operand at any byte (`lock_sub32_mu`, `lock_and32_mu`, `lock_xor32_mu`,
  `lock_xadd16_mu`, `cmpxchg16_mu`) reach the slow path's other arms; a fault planted in its sub, and and xor arms
  passed the six old forms and fails the new ones.
- **The speed gate**: the 16- and 32-bit atomic forms grow by an alignment test and the slow path's call (the
  cost table's 32 lines, and the five new forms); the games' hot code has no atomics. Against `main` on
  2026-12-12: `perf32` within its limits, Narbacular Drop's level +0.6 % (noise 1.7 %) and tutorial 0.0 %, both
  traces as recorded. `bench`'s code did not change (its wasm is the same instruction for instruction); its
  `bytes` read +4.2 %, which an A/A run with the same wasm on both sides also gives on this machine.
- Held from 2026-12-09 to 12-12 because Tag's trace moved with it; the cause was where Tag's heap began (#294).
