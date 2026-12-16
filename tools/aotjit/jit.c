// SPDX-License-Identifier: GPL-2.0-or-later
// tools/aotjit/jit.c: Unicorn 2.1.4 (QEMU's TCG, a JIT) running fixtures/a64bench on the same guest memory and
// registers as pisco's lifted code, linked with a lift made with LIFTER_A64_JIT=1. `jit <workload>...` alone;
// `profile <starts> <workload>...`: the JIT alone, each block's instructions counted against the function of the
// starts file it is in ("fn <workload> <start> <instructions> <percent> <entries>" lines on stderr); `targets <workload>...`: the JIT alone,
// the addresses each blr and br goes to ("to <site> <target>..." lines, LIFTER_A64_TARGETS's format);
// `hybrid <entries> <workload>...`: the JIT until it reaches one of the entries (of the functions lifted), then the
// lifted code until that function returns. Lifted code that reaches code it has not got calls a_jit, which runs it
// in the JIT until it returns. tools/aotjit/run.sh builds and runs it.
#include "linux-a64/a64.h"
#include "uc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
typedef struct uc_struct uc_engine; typedef size_t uc_hook;
int uc_open(int, int, uc_engine **); int uc_mem_map_ptr(uc_engine *, u64, size_t, u32, void *);
int uc_reg_write(uc_engine *, int, const void *); int uc_reg_read(uc_engine *, int, void *);
int uc_reg_write_batch(uc_engine *, int *, void *const *, int); int uc_reg_read_batch(uc_engine *, int *, void **, int);
int uc_emu_start(uc_engine *, u64, u64, u64, size_t); int uc_emu_stop(uc_engine *);
int uc_hook_add(uc_engine *, uc_hook *, int, void *, void *, u64, u64, ...); int uc_ctl(uc_engine *, int, ...);
const char *uc_strerror(int);
#define MEM_MB 256
u8 G[(u64)MEM_MB << 20] __attribute__((aligned(4096)));
u64 X[32], SP, TPIDR, TPIDRRO, PSX; u32 N, Z, C, V; u8 VR[32][16];
extern const struct a_seg a_segs[]; extern const int a_nsegs; extern const u64 a_entry;
u64 a_run(u64 pc);
_Noreturn void trap(u64 pc, const char *why) { fprintf(stderr, "trap: %s (pc %#llx)\n", why, (unsigned long long)pc); exit(127); }
u64 SYS(u64 n, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5) { trap(n, "system call"); }
void SVC80(u64 pc) { trap(pc, "svc 0x80"); }
u64 RNDR(void) { return 4; }
static uc_engine *uc; static int ids[70]; static void *ptrs[70]; static u64 nz; static int nregs;
static long n_enter, n_jit;
static void regs_init(void) {
  int k = 0;
  for (int i = 0; i < 29; i++) { ids[k] = UC_X0 + i; ptrs[k++] = &X[i]; }
  ids[k] = UC_X29; ptrs[k++] = &X[29]; ids[k] = UC_X30; ptrs[k++] = &X[30]; ids[k] = UC_SP; ptrs[k++] = &SP;
  ids[k] = UC_NZCV; ptrs[k++] = &nz; ids[k] = UC_TPIDR; ptrs[k++] = &TPIDR;
  for (int i = 0; i < 32; i++) { ids[k] = UC_Q0 + i; ptrs[k++] = VR[i]; }
  nregs = k;
}
static void to_uc(void) { nz = (u64)N << 31 | (u64)Z << 30 | (u64)C << 29 | (u64)V << 28; uc_reg_write_batch(uc, ids, ptrs, nregs); }
static void from_uc(void) { uc_reg_read_batch(uc, ids, ptrs, nregs); N = nz >> 31 & 1; Z = nz >> 30 & 1; C = nz >> 29 & 1; V = nz >> 28 & 1; }
static int stopped; static u64 stop_pc;
// profile: every block the JIT runs, counted against the function (of starts.txt) it is in
static u64 fstart[4096]; static long fcount[4096], fcalls[4096]; static int nf;
static void on_block(uc_engine *u, u64 a, u32 sz, void *d) { int lo = 0, hi = nf; while (hi - lo > 1) { int m = (lo + hi) / 2; if (fstart[m] <= a) lo = m; else hi = m; } fcount[lo] += sz / 4; fcalls[lo] += a == fstart[lo]; }
static void on_entry(uc_engine *u, u64 a, u32 sz, void *d) { stopped = 1; stop_pc = a; uc_emu_stop(u); }
// run the JIT from pc until it returns to ret (x30 when it was entered); a lifted entry on the way runs lifted
static void jit_until(u64 pc, u64 ret, u64 sp0) {
  for (;;) {
    stopped = 0; to_uc();
    int e = uc_emu_start(uc, pc, ret, 0, 0); if (e) { fprintf(stderr, "uc: %s at %#llx after %ld JIT entries\n", uc_strerror(e), (unsigned long long)pc, n_jit); exit(2); }
    from_uc(); u64 cur; uc_reg_read(uc, UC_PC, &cur);
    if (!stopped) { if (cur == ret && SP >= sp0) return; pc = cur; continue; } // until reached in a deeper frame: go on
    n_enter++;
    pc = a_run(stop_pc); // the lifted function and what it calls, to its return
    if (pc == ret && SP >= sp0) return;
  }
}
// targets: at each blr and br the JIT runs, the address it goes to, counted (pisco calls the common ones directly)
#define NT 4096
static u64 t_site[NT], t_to[NT]; static long t_n[NT];
static void on_ind(uc_engine *u, u64 a, u32 sz, void *d) {
  u32 w; memcpy(&w, G + a, 4); int r = (w >> 5) & 31; u64 t;
  uc_reg_read(u, r < 29 ? UC_X0 + r : r == 29 ? UC_X29 : UC_X30, &t);
  unsigned h = (unsigned)((a * 31 + t) >> 2) % NT; while (t_n[h] && (t_site[h] != a || t_to[h] != t)) h = (h + 1) % NT;
  t_site[h] = a; t_to[h] = t; t_n[h]++;
}
static void targets_dump(FILE *f) {
  for (int i = 0; i < NT; i++) if (t_n[i]) { // per site: the targets with at least 1% of its jumps, the commonest first, at most 4
    u64 s = t_site[i]; int printed = 0; for (int j = 0; j < i; j++) if (t_n[j] && t_site[j] == s) printed = 1; if (printed) continue;
    long tot = 0; for (int j = 0; j < NT; j++) if (t_n[j] && t_site[j] == s) tot += t_n[j];
    fprintf(f, "to %llx", (unsigned long long)s); long last = -1;
    for (int k = 0; k < 4; k++) { int b = -1; for (int j = 0; j < NT; j++) if (t_n[j] && t_site[j] == s && (last < 0 || t_n[j] < last || (t_n[j] == last && j > b)) && (b < 0 || t_n[j] > t_n[b])) b = j;
      if (b < 0 || t_n[b] * 100 < tot) break; fprintf(f, " %llx", (unsigned long long)t_to[b]); last = t_n[b]; t_n[b] = -t_n[b]; }
    for (int j = 0; j < NT; j++) if (t_n[j] < 0) t_n[j] = -t_n[j];
    fprintf(f, "\n");
  }
}
// called by lifted code for an address it has not translated: run it in the JIT until the function returns
u64 a_jit(u64 pc) { if (getenv("JDBG") && n_jit < 3000000) fprintf(stderr, "a_jit %llx ret %llx sp %llx x0 %llx\n", (unsigned long long)pc, (unsigned long long)X[30], (unsigned long long)SP, (unsigned long long)X[0]); n_jit++; u64 ret = X[30]; jit_until(pc, ret, SP); return ret | 1; } // bit 0: a return (the lifter's convention)
int main(int argc, char **argv) {
  const char *mode = argv[1]; int withf = !strcmp(mode, "profile") || !strcmp(mode, "hybrid");
  FILE *ef = withf ? fopen(argv[2], "r") : 0; if (withf && !ef) { perror(argv[2]); return 2; }
  regs_init();
  int e = uc_open(UC_ARCH_ARM64_, UC_MODE_ARM_, &uc); if (e) return 2;
  uc_ctl(uc, UC_CTL_CPU_MODEL_W, UC_CPU_A64_MAX);
  if ((e = uc_mem_map_ptr(uc, 0, (u64)MEM_MB << 20, UC_PROT_ALL_, G))) { fprintf(stderr, "map: %s\n", uc_strerror(e)); return 2; }
  for (int i = 0; i < a_nsegs; i++) memcpy(G + a_segs[i].va, a_segs[i].data, a_segs[i].filesz);
  if (!strcmp(mode, "profile")) { char l[64]; while (ef && fgets(l, sizeof l, ef)) fstart[nf++] = strtoull(l, 0, 16); uc_hook h; uc_hook_add(uc, &h, UC_HOOK_BLOCK_, on_block, 0, 1, 0); }
  if (!strcmp(mode, "targets")) for (int i = 0; i < a_nsegs; i++) for (u64 o = 0; o + 4 <= a_segs[i].filesz; o += 4) {
    u32 w; memcpy(&w, (const u8 *)a_segs[i].data + o, 4); if ((w & 0xfffffc1fu) != 0xd63f0000u && (w & 0xfffffc1fu) != 0xd61f0000u) continue; // blr, br
    u64 a = a_segs[i].va + o; uc_hook h; uc_hook_add(uc, &h, UC_HOOK_CODE_, on_ind, 0, a, a); }
  if (!strcmp(mode, "hybrid")) { char l[64]; while (ef && fgets(l, sizeof l, ef)) { u64 a = strtoull(l, 0, 16); uc_hook h; uc_hook_add(uc, &h, UC_HOOK_CODE_, on_entry, 0, a, a); } }
  // the sentinel return address: a page of its own, never run
  for (int a = withf ? 3 : 2; a < argc; a++) {
    u64 k = atoi(argv[a]); memset(X, 0, sizeof X); memset(VR, 0, sizeof VR); N = Z = C = V = 0; SP = ((u64)MEM_MB << 20) - 4096; X[0] = k; X[30] = 0x1000;
    n_enter = n_jit = 0;
    struct timespec t0, t1; clock_gettime(CLOCK_MONOTONIC, &t0);
    jit_until(a_entry, 0x1000, SP);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    if (nf) { long tot = 0; for (int i = 0; i < nf; i++) tot += fcount[i]; for (int i = 0; i < nf; i++) if (fcount[i]) fprintf(stderr, "fn %llu %llx %ld %.2f %ld\n", k, (unsigned long long)fstart[i], fcount[i], 100.0 * fcount[i] / tot, fcalls[i]); memset(fcount, 0, sizeof fcount); memset(fcalls, 0, sizeof fcalls); }
    printf("%llu %016llx %.1f ms (lifted entered %ld, JIT from lifted %ld)\n", k, (unsigned long long)X[0], (t1.tv_sec - t0.tv_sec) * 1e3 + (t1.tv_nsec - t0.tv_nsec) / 1e6, n_enter, n_jit);
  }
  if (!strcmp(mode, "targets")) targets_dump(stderr);
}
