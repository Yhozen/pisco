// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/slots/slots.c: thread-local slots (TlsAlloc, FlsAlloc), as a 32-bit and a 64-bit Windows program of our own
// (tests/run.sh slots). How many there are, what a slot holds after it was freed and allocated again, in this thread and
// in one that lives meanwhile, where the thread's block (TEB) has them, and when FlsFree calls a slot's callback.
// Each line is what Microsoft's documentation says, and Wine's source where that says nothing (the FLS slots' number since
// Windows 10 1903; their slot 0, which nobody is given; the errors). The C runtime takes some slots too: no line depends on how many.
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <intrin.h>
#include <stdio.h>

#ifdef _WIN64
static void *teb(DWORD at64, DWORD at32) { (void)at32; return (void *)__readgsqword(at64); }
#else
static void *teb(DWORD at64, DWORD at32) { (void)at64; return (void *)__readfsdword(at32); }
#endif
#define P(n) ((void *)(ULONG_PTR)(n))
#define N(p) ((unsigned)(ULONG_PTR)(p))
static const char *yes(int ok) { return ok ? "yes" : "NO"; }

// a thread that lives through what the main one does: it does `job` each time it is asked
static HANDLE ask, done; static void (*volatile job)(void);
static DWORD WINAPI other(void *p) { (void)p; for (;;) { WaitForSingleObject(ask, INFINITE); if (!job) return 0; job(); SetEvent(done); } }
static void there(void (*f)(void)) { job = f; SetEvent(ask); if (f) WaitForSingleObject(done, INFINITE); }

static DWORD low, high, fls, flsfar; static void *a, *b; static BOOL ok;
static void set_tls(void) { ok = TlsSetValue(low, P(0x1111)) && TlsSetValue(high, P(0x2222)); }
static void get_tls(void) { a = TlsGetValue(low); b = TlsGetValue(high); }
static void set_fls(void) { ok = FlsSetValue(fls, P(30)) && FlsSetValue(flsfar, P(300)); }
static void get_fls(void) { a = FlsGetValue(fls); b = FlsGetValue(flsfar); }

static DWORD tls[1100], ntls, all[4100], nall;
static int calls, sum; static DWORD called_on;
static void WINAPI back(void *v) { calls++; sum += (int)N(v); called_on = GetCurrentThreadId(); HANDLE e = CreateEventA(0, 1, 0, 0); SetEvent(e); WaitForSingleObject(e, INFINITE); CloseHandle(e); }

int main(void) {
  ask = CreateEventA(0, 0, 0, 0); done = CreateEventA(0, 0, 0, 0);
  HANDLE t = CreateThread(0, 0, other, 0, 0, 0);

  // ---- TLS ----
  while (ntls < 1100 && (tls[ntls] = TlsAlloc()) != TLS_OUT_OF_INDEXES) ntls++;
  DWORD last = tls[ntls - 1], again = TlsAlloc();
  printf("TlsAlloc: more than 1,000 slots: %s; the last one is %lu; then %s\n", yes(ntls > 1000), last, again == TLS_OUT_OF_INDEXES ? "refused" : "given");
  low = 0; for (DWORD i = 0; i < ntls && tls[i] < 64; i++) low = tls[i];
  high = last;
  get_tls(); printf("two new slots, one of the first 64 and the last: %x %x\n", N(a), N(b));
  TlsSetValue(low, P(0xAAAA)); TlsSetValue(high, P(0xBBBB)); get_tls();
  printf("set here: %x %x, ", N(a), N(b)); there(get_tls); printf("in the other thread: %x %x\n", N(a), N(b));
  there(set_tls); printf("set there: %s, ", yes(ok)); there(get_tls); printf("%x %x, ", N(a), N(b)); get_tls(); printf("and here still: %x %x\n", N(a), N(b));
  void **more = teb(0x1780, 0xF94);
  printf("in the thread's block: slot by slot %s, the others' block %s\n", yes(teb(0x1480 + 8 * low, 0xE10 + 4 * low) == P(0xAAAA)), yes(more && more[high - 64] == P(0xBBBB)));
  ok = TlsFree(low) && TlsFree(high); DWORD l = TlsAlloc(), h = TlsAlloc();
  printf("both freed: %s, and allocated again: the same ones %s\n", yes(ok), yes(l == low && h == high));
  get_tls(); printf("here they are: %x %x, ", N(a), N(b)); there(get_tls); printf("in the other thread: %x %x\n", N(a), N(b));
  SetLastError(0); ok = TlsSetValue(1088, P(1)); printf("a slot that cannot be: TlsSetValue %d, error %lu, ", ok, GetLastError());
  SetLastError(0); a = TlsGetValue(1088); printf("TlsGetValue %x, error %lu, ", N(a), GetLastError());
  SetLastError(0); ok = TlsFree(1088); printf("TlsFree %d, error %lu\n", ok, GetLastError());
  TlsFree(high); SetLastError(0); ok = TlsFree(high); printf("a slot freed twice: %d, error %lu\n", ok, GetLastError());
  for (DWORD i = 0; i < ntls; i++) if (tls[i] != high) TlsFree(tls[i]);
  int n = 0; for (int i = 0; i < 3000; i++) { DWORD s = TlsAlloc(); n += s != TLS_OUT_OF_INDEXES && TlsGetValue(s) == 0 && TlsSetValue(s, P(i + 1)) && TlsFree(s); }
  printf("allocated, set and freed 3,000 times: 0 at first %d times\n", n);

  // ---- FLS ----
  while (nall < 4100 && (all[nall] = FlsAlloc(nall & 1 ? back : 0)) != FLS_OUT_OF_INDEXES) nall++;
  again = FlsAlloc(0); int zero = 0; for (DWORD i = 0; i < nall; i++) zero |= !all[i];
  printf("FlsAlloc: more than 4,000 slots: %s; the last one is %lu, none is 0 %s; then %s\n", yes(nall > 4000), all[nall - 1], yes(!zero), again == FLS_OUT_OF_INDEXES ? "refused" : "given");
  fls = all[1]; flsfar = all[nall & 1 ? nall - 2 : nall - 1];   // (both with the callback)
  get_fls(); printf("two new slots: %x %x\n", N(a), N(b));
  FlsSetValue(fls, P(12)); FlsSetValue(flsfar, P(100)); there(set_fls); get_fls(); printf("set here: %u %u, ", N(a), N(b)); there(get_fls); printf("in the other thread: %u %u\n", N(a), N(b));
  ok = FlsFree(fls); printf("the first freed: %s, its callback called %d times, the values' sum %d, on the thread that freed %s\n", yes(ok), calls, sum, yes(called_on == GetCurrentThreadId()));
  calls = sum = 0; ok = FlsFree(flsfar); printf("the second: %s, %d times, %d\n", yes(ok), calls, sum);
  calls = 0; l = FlsAlloc(back); h = FlsAlloc(back); get_fls();
  printf("allocated again: the same ones %s; here: %x %x, ", yes(l == fls && h == flsfar), N(a), N(b)); there(get_fls); printf("in the other thread: %x %x\n", N(a), N(b));
  FlsSetValue(fls, P(5)); FlsSetValue(fls, 0); ok = FlsFree(fls); printf("freed with 0 in it: %s, its callback called %d times\n", yes(ok), calls);
  DWORD plain = all[2]; FlsSetValue(plain, P(7)); ok = FlsFree(plain); printf("one without a callback freed: %s, %d calls\n", yes(ok), calls);
  SetLastError(0); ok = FlsFree(plain); printf("a slot freed twice: %d, error %lu; ", ok, GetLastError());
  SetLastError(0); ok = FlsSetValue(0, P(1)); printf("slot 0: FlsSetValue %d, error %lu, ", ok, GetLastError());
  SetLastError(0); a = FlsGetValue(4080); printf("slot 4080: FlsGetValue %x, error %lu\n", N(a), GetLastError());
  there(0); WaitForSingleObject(t, INFINITE);
  return 0;
}
