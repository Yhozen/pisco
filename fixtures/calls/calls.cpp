// SPDX-License-Identifier: GPL-2.0-or-later
// Indirect calls: 3,000 functions called by address, in an order that changes, from four threads at once (the runtime
// keeps the targets found last in a table of 1,024 that the threads share, rt/rt.h rt_call_found), and with an
// argument one call that must not arrive: a pointer that is wrong, after the right one was called many times.
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <utility>
extern "C" __declspec(dllimport) void *__stdcall GetStdHandle(unsigned long);
extern "C" __declspec(dllimport) int __stdcall WriteFile(void *, const void *, unsigned long, unsigned long *, void *);
extern "C" __declspec(dllimport) void *__stdcall CreateThread(void *, size_t, unsigned long(__stdcall *)(void *), void *, unsigned long, unsigned long *);
extern "C" __declspec(dllimport) unsigned long __stdcall WaitForSingleObject(void *, unsigned long);
static void out(const char *s) { unsigned long w; WriteFile(GetStdHandle((unsigned long)-11), s, (unsigned long)strlen(s), &w, nullptr); }
static int fails;
static void check(const char *name, bool ok) { out(ok ? "[PASS] " : "[FAIL] "); out(name); out("\n"); fails += !ok; }

typedef unsigned Fn(unsigned);
template <unsigned N> __attribute__((noinline)) unsigned numbered(unsigned x) { return x * (2 * N + 1) + N; }
constexpr unsigned COUNT = 3000;
template <size_t... I> constexpr auto table(std::index_sequence<I...>) { struct T { Fn *f[sizeof...(I)]; }; return T{{numbered<I>...}}; }
static const auto all = table(std::make_index_sequence<COUNT>());
static Fn *volatile one;

// each call's answer says which function ran
static unsigned long __stdcall worker(void *seed) {
  unsigned r = (unsigned)(uintptr_t)seed, wrong = 0;
  for (unsigned i = 0; i < 2000000; i++) {
    r = r * 1664525 + 1013904223;
    unsigned n = (r >> 8) % (i & 1 ? COUNT : 40);   // (half of them among a few, so that entries are found, and replaced)
    wrong += all.f[n](i) != i * (2 * n + 1) + n;
  }
  return wrong;
}
int main(int argc, char **argv) {
  const char *bad = argc > 1 ? argv[1] : "";
  unsigned sum = 0; one = all.f[7];
  for (unsigned i = 0; i < 1000; i++) sum += one(i);
  check("a function called by its address 1,000 times", sum == 499500 * 15 + 7000);
  if (*bad) {
    uintptr_t at = (uintptr_t)one;   // (read back, so that the program holds no such address for the lifter to find)
    if (!strcmp(bad, "null")) at = 0;
    else if (!strcmp(bad, "inside")) at += 1;                     // not where the function starts
    else if (!strcmp(bad, "data")) at = (uintptr_t)&all;          // no code at all
    else if (!strcmp(bad, "high")) at = (uintptr_t)(at + (1ull << 32));   // (a 64-bit program) 4 GiB above it: the same low half
    one = (Fn *)at;
    out("calling a wrong pointer\n"); one(1); out("[FAIL] the call came back\n"); return 1;
  }
  void *t[4]; static unsigned long wrong[4];
  unsigned long bad_answers = worker((void *)99);
  for (int i = 0; i < 4; i++) t[i] = CreateThread(nullptr, 0, [](void *p) __stdcall -> unsigned long { return wrong[(uintptr_t)p] = worker((void *)((uintptr_t)p * 77 + 5)); }, (void *)(uintptr_t)i, 0, nullptr);
  for (int i = 0; i < 4; i++) { WaitForSingleObject(t[i], 0xFFFFFFFF); bad_answers += wrong[i]; }
  check("10 million calls to 3,000 functions, 8 million of them from four threads at once, each to the right one", bad_answers == 0);
  return fails;
}
