// SPDX-License-Identifier: GPL-2.0-or-later
// rt/pad.c: the host's first gamepad, for the Windows and the console runtimes.
#pragma once
#include "rt.h"
u32 *rt_pad_block(void);             // the host's input block, opened at the first call (32 words: rt/pad.c)
int rt_pad_opened(void);             // whether it has been
void rt_pad_snapshot(u32 snap[32]);  // its words, whole
