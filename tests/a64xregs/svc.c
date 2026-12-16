// SPDX-License-Identifier: GPL-2.0-or-later
// tests/a64xregs/svc.c: the SVC80 fixtures/a64xregs calls, for tests/a64xregs/run.sh (tools/perf/a64/aotrt.c's own
// stops the program): the platform call sets X0 to X0 * 3 + X3, any other number stops it
#include "linux-a64/a64.h"
void SVC80(u64 pc) { if ((u32)X[16] != 0x80000000u) trap(pc, "svc #0x80: not the platform call"); X[0] = X[0] * 3 + X[3]; }
