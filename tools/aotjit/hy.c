// SPDX-License-Identifier: GPL-2.0-or-later
// the lifted half of tools/aotjit/hybrid.sh's mix: a_jit (where the lifted code hands over the code it has no
// translation for) goes through a function pointer that tools/aotjit/hyb.mjs sets to the JIT module's jit export (a
// slot in this module's table), so the lifted code calls the JIT's code wasm to wasm, with no JavaScript between
#include "linux-a64/a64.h"
typedef u64 (*a_jit_t)(u64);
a_jit_t a_jit_fn;
u64 a_jit(u64 pc) { return a_jit_fn(pc); }
