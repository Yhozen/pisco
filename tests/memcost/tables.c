// SPDX-License-Identifier: GPL-2.0-or-later
// tests/memcost: the tables of a measured build, in a file of their own so the lifted code cannot see their contents.
unsigned rt_delta[1 << 20];         // all zero: the identity mapping
unsigned char rt_dirty[1 << 20];
void rt_cross(__UINTPTR_TYPE__ a, unsigned n) { (void)a; (void)n; }   // the slow path of an access that crosses a page
