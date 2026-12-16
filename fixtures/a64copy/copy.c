// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/a64copy: big copies and fills through routines written the way libsystem_platform's memmove and memset
// are for big blocks (copy.S: 64 bytes a turn with ldp/stp of q registers), freestanding for aarch64 Linux. The
// checksum is an FNV-1a hash of both buffers. tests/a64hle lifts it with and without LIFTER_A64_HLE
typedef unsigned char u8; typedef unsigned long long u64; typedef unsigned u32;
void *cpy(void *d, const void *s, u64 n);
void *fill(void *d, int c, u64 n);
static u8 a[1 << 20], b[1 << 20];
static u64 fnv(const u8 *p, u32 n, u64 h) { for (u32 i = 0; i < n; i++) { h ^= p[i]; h *= 0x100000001b3ull; } return h; }
u64 work(u64 rounds) {
  for (u32 i = 0; i < sizeof a; i++) a[i] = (u8)(i * 7);
  for (u32 r = 0; r < rounds; r++) {
    cpy(b + (r & 15), a, sizeof a - 64 - (r & 63));
    fill(a + (r & 31), (int)r, 4096 + (r & 127));
    cpy(a + 4096 + 512, b + 64 + (r & 7), sizeof a - 8192);
  }
  return fnv(b, sizeof b, fnv(a, sizeof a, 0xcbf29ce484222325ull));
}
