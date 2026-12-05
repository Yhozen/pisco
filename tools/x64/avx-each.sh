#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# avx-each.sh <out.c>: fixtures/avx/avx.c with each check under sigsetjmp, so that an instruction an emulator lacks
# prints "SIGILL" on its line and the next check still runs (the fixture stops at the first). Same lines otherwise.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
{
  cat <<'C'
#include <setjmp.h>
#include <signal.h>
static sigjmp_buf each_;
static void each_ill_(int s) { (void)s; siglongjmp(each_, 1); }
static void each_init_(void) { struct sigaction a = { 0 }; a.sa_handler = each_ill_; a.sa_flags = SA_NODEFER; sigaction(SIGILL, &a, 0); }
#define EACH_(name, stmt) do { if (sigsetjmp(each_, 1) == 0) { stmt; } else { printf("%-14s SIGILL\n", name); n++; } } while (0)
C
  sed -E \
    -e 's/^#define (P[0-9A-Z]*)\(name, v\) do \{ (.*) \} while \(0\)$/#define \1(name, v) EACH_(name, \2)/' \
    -e 's/^int main\(void\) \{/int main(void) { each_init_();/' \
    "$root/fixtures/avx/avx.c"
} > "$1"
