/* SPDX-License-Identifier: GPL-2.0-or-later */
/* what Hermes and llvh call that wasi-libc does not have, forced into every file of the build */
#pragma once
#ifdef __cplusplus
#include <exception>
extern "C" {
#endif
static inline void tzset(void) {}
#ifdef __cplusplus
}
#endif
