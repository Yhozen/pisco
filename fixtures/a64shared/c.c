// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/a64shared/c.c: a program whose frames spend their time in a framework's message sends: fixtures/a64mega
// (its sends through fixtures/a64bench's objc_msgSend, 64 classes), which tools/aotjit/shared.sh (FW=mega) links as
// the framework at the same addresses in c and d
typedef unsigned long long u64; typedef unsigned int u32;
u64 sends(u32 n, u32 w);
u64 work(u64 k) { u64 r = sends(200000, 64); for (int i = 0; i < 1000; i++) r = r * 31 + i; return r; }
