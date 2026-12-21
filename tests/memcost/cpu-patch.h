// SPDX-License-Identifier: GPL-2.0-or-later
// tests/memcost: what replaces rt/cpu.h's GP() and M*() in the lifted code of a measured build.
//   MC_TABLE=<shift>   every access adds rt_delta[address >> shift] (a page table of deltas; all zero here)
//   MC_CROSS           with MC_TABLE: an access of 2 bytes or more checks that it stays in its page
//   MC_DIRTY=<shift>   every store sets rt_dirty[address >> shift] (one byte a page)
//   MC_COND            with MC_DIRTY: a store reads the byte first and writes it only if it is clear (what threads
//                      that share the table need, or each store takes the cache line from the other cores)
//   MC_NOPUSH          with MC_DIRTY: a push does not mark
#ifdef MC_TABLE
extern u32 rt_delta[]; void rt_cross(uptr a, u32 n);
#ifdef MC_CROSS
#define GPN(a, n) ({ uptr gp_ = (uptr)(a); if ((n) > 1 && __builtin_expect((gp_ & ((1u << MC_TABLE) - 1)) > (1u << MC_TABLE) - (n), 0)) rt_cross(gp_, n); gp_ + rt_delta[gp_ >> MC_TABLE]; })
#else
#define GPN(a, n) ({ uptr gp_ = (uptr)(a); gp_ + rt_delta[gp_ >> MC_TABLE]; })
#endif
#else
#define GPN(a, n) ((uptr)(a))
#endif
#ifdef MC_DIRTY
extern u8 rt_dirty[];
#ifdef MC_COND
#define SGPN(a, n) ({ uptr sp_ = GPN(a, n); if (!rt_dirty[sp_ >> MC_DIRTY]) rt_dirty[sp_ >> MC_DIRTY] = 1; sp_; })
#else
#define SGPN(a, n) ({ uptr sp_ = GPN(a, n); rt_dirty[sp_ >> MC_DIRTY] = 1; sp_; })
#endif
#else
#define SGPN(a, n) GPN(a, n)
#endif
#define GP(a) GPN(a, 1)
#define M8(a)  (*(u8a *)GPN(a, 1))
#define M16(a) (*(u16a *)GPN(a, 2))
#define M32(a) (*(u32a *)GPN(a, 4))
#define M64(a) (*(u64a *)GPN(a, 8))
#define MF32(a) (*(f32a *)GPN(a, 4))
#define MF64(a) (*(f64a *)GPN(a, 8))
#define MV(a)  (*(Va *)GPN(a, 16))
#define S8(a)  (*(u8a *)SGPN(a, 1))
#define S16(a) (*(u16a *)SGPN(a, 2))
#define S32(a) (*(u32a *)SGPN(a, 4))
#define S64(a) (*(u64a *)SGPN(a, 8))
#define SF32(a) (*(f32a *)SGPN(a, 4))
#define SF64(a) (*(f64a *)SGPN(a, 8))
#define SV(a)  (*(Va *)SGPN(a, 16))
#ifdef MC_NOPUSH
#define PUSHM64 M64
#else
#define PUSHM64 S64
#endif
