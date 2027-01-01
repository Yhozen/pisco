// SPDX-License-Identifier: GPL-2.0-or-later
#include <windows.h>
static void say(const char *k, unsigned v) { char b[64]; int n = 0; while (k[n]) b[n] = k[n], n++; char d[12]; int m = 11; d[m] = 0; do d[--m] = (char)('0' + v % 10); while (v /= 10); while (d[m]) b[n++] = d[m++]; b[n++] = '\n'; DWORD w; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), b, n, &w, 0); }
void start(void) {
  HMODULE h = LoadLibraryA("maze.dll");
  unsigned (*tw)(unsigned) = (void *)GetProcAddress(h, "twisty"), (*be)(unsigned) = (void *)GetProcAddress(h, "bench");
  say("twisty ", tw(100000));
  DWORD t = GetTickCount(); say("bench ", be(30000000)); say("ms ", GetTickCount() - t);
  ExitProcess(0);
}
