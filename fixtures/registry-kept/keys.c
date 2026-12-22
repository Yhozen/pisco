// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/registry-kept: a Windows program that keeps its settings in the registry, as many do, for
// tests/registry-kept.sh (docs/spec/platforms/windows.md#the-registry). It counts its runs under
// HKEY_CURRENT_USER\Software\PISCO\kept, says what it finds there, then changes it:
//   run 1  writes over a value it was given, deletes another and a whole key, makes an empty key, writes a text with a
//          tab, a line end and a backslash in it, one by the W functions, a value under HKEY_LOCAL_MACHINE and one of
//          type REG_BINARY (neither is kept), asks for all of it to be kept (RegFlushKey), and writes one value more
//   run 2  writes the first value back to what it was given, and deletes what it wrote by the W functions
// Any later run changes nothing but its count.
//   keys.exe            one run
//   keys.exe wait       writes 60 values in a row, says so, then waits for ever: the test ends it from outside
//   keys.exe steps <n>  the same 60, then <n> times Sleep(100), and its end
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HOME "Software\\PISCO\\kept"
static void show_text(const char *t) { for (; *t; t++) if (*t == '\t') printf("\\t"); else if (*t == '\n') printf("\\n"); else putchar(*t); }
static void show(HKEY k, const char *name) {
  BYTE b[256]; DWORD type = 0, n = sizeof b; LONG e = RegQueryValueExA(k, name, 0, &type, b, &n);
  printf("keys: %s ", name);
  if (e) printf("is not there (%ld)\n", e);
  else if (type == REG_DWORD) printf("= %lu\n", *(DWORD *)b);
  else { printf("= \""); show_text((char *)b); printf("\" (%lu bytes)\n", n); }
}
static void show_key(HKEY k, const char *name) {
  HKEY s; LONG e = RegOpenKeyExA(k, name, 0, KEY_READ, &s);
  if (e) printf("keys: the key %s is not there (%ld)\n", name, e); else { printf("keys: the key %s is there\n", name); RegCloseKey(s); }
}
static void number(HKEY k, const char *name, DWORD v) { LONG e = RegSetValueExA(k, name, 0, REG_DWORD, (BYTE *)&v, 4); if (e) printf("keys: RegSetValueExA %s: %ld\n", name, e); }
static void text(HKEY k, const char *name, const char *t) { LONG e = RegSetValueExA(k, name, 0, REG_SZ, (const BYTE *)t, (DWORD)strlen(t) + 1); if (e) printf("keys: RegSetValueExA %s: %ld\n", name, e); }

int main(int argc, char **argv) {
  HKEY k, m; DWORD made, runs = 0, n = 4;
  setvbuf(stdout, 0, _IONBF, 0);
  if (RegCreateKeyExA(HKEY_CURRENT_USER, HOME, 0, 0, 0, KEY_ALL_ACCESS, 0, &k, &made)) { printf("keys: no key\n"); return 1; }
  if (argc > 1) {
    for (int i = 0; i < 60; i++) { char name[16]; sprintf(name, "Many%02d", i); number(k, name, (DWORD)i); }
    printf("keys: 60 values written\n");
    if (!strcmp(argv[1], "wait")) for (;;) Sleep(100);
    for (int i = argc > 2 ? atoi(argv[2]) : 0; i > 0; i--) Sleep(100);
    printf("keys: the end\n"); return 0;
  }
  RegQueryValueExA(k, "Runs", 0, 0, (BYTE *)&runs, &n); runs++;
  printf("keys: run %lu, its key was %s\n", runs, made == REG_CREATED_NEW_KEY ? "made" : "there");
  show(k, "Given"); show(k, "Text"); show(k, "Gone"); show(k, "Left"); show(k, "Odd"); show(k, "Wide"); show(k, "Last"); show(k, "Bin"); show(k, "Many59");
  show_key(k, "Old"); show_key(k, "Empty");
  if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, HOME, 0, KEY_READ, &m)) printf("keys: nothing under HKEY_LOCAL_MACHINE\n"); else { show(m, "Machine"); RegCloseKey(m); }
  number(k, "Runs", runs);
  if (runs == 1) {
    HKEY e;
    number(k, "Given", 2); text(k, "Text", "written"); text(k, "Odd", "a tab\t, a line end\n, C:\\Games\\x");
    LONG a = RegDeleteValueA(k, "Gone"), b = RegDeleteValueA(k, "gone");
    printf("keys: delete Gone: %ld, again: %ld\n", a, b);
    LONG x = RegDeleteKeyA(k, "Old"), y = RegDeleteKeyA(k, "Old\\Inner"), z = RegDeleteKeyA(k, "Old");
    printf("keys: delete the key Old with one in it: %ld, that one: %ld, then Old: %ld\n", x, y, z);
    RegCreateKeyExW(k, L"Empty", 0, 0, 0, KEY_ALL_ACCESS, 0, &e, 0); RegCloseKey(e);
    RegSetValueExW(k, L"Wide", 0, REG_SZ, (const BYTE *)L"wide", 10);
    RegSetValueExA(k, "Bin", 0, REG_BINARY, (const BYTE *)"\1\2\3", 3);
    RegCreateKeyExA(HKEY_LOCAL_MACHINE, HOME, 0, 0, 0, KEY_ALL_ACCESS, 0, &m, 0); number(m, "Machine", 1); RegCloseKey(m);
    printf("keys: RegFlushKey: %ld\n", RegFlushKey(k));
    number(k, "Last", 7);
  }
  if (runs == 2) { number(k, "Given", 1); printf("keys: delete Wide: %ld\n", RegDeleteValueW(k, L"Wide")); }
  RegCloseKey(k);
  return 0;
}
