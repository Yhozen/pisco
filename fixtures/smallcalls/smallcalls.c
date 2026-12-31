// SPDX-License-Identifier: GPL-2.0-or-later
// Nine small Windows functions, with what each says of a wrong argument (tests/run.sh smallcalls): DirectInputCreateEx
// (32 bits only), lstrcpynA, CreateCursor, DestroyCursor, GetWindowInfo, OffsetRect, SendInput, SetCaretPos, wsprintfW, wsprintfA.
// One line each; an error is the last error, set to 7777 before the call.
#define DIRECTINPUT_VERSION 0x0700
#define _WIN32_WINNT 0x0600
#define INITGUID
#include <windows.h>
#include <stdio.h>
#ifndef _WIN64
#include <dinput.h>
#endif

// ---- lstrcpynA ----
static void copies(void) {
  static const struct { const char *from; int n; } t[] = {{"viking", 32}, {"viking", 7}, {"viking", 6}, {"viking", 1}, {"viking", 0}, {"", 4}};
  for (int i = 0; i < 6; i++) {
    char b[33]; memset(b, '.', 32); b[32] = 0;
    char *r = lstrcpynA(b, t[i].from, t[i].n);
    printf("lstrcpynA \"%s\", %d: ", t[i].from, t[i].n);
    for (int k = 0; k < 9; k++) putchar(b[k] ? b[k] : '0');
    printf(", %s\n", r == b ? "the buffer" : r ? "another place" : "NULL");
  }
  char b[8] = "before";
  char *r = lstrcpynA(b, NULL, 8); printf("lstrcpynA of NULL: %s, \"%s\"\n", r ? "the buffer" : "NULL", b);
  r = lstrcpynA(NULL, "viking", 8); printf("lstrcpynA to NULL: %s\n", r ? "a pointer" : "NULL");
}

// ---- cursors ----
static void cursors(void) {
  BYTE and[128], xor[128], none[128];
  memset(and, 0xFF, 128); memset(xor, 0, 128); memset(none, 0, 128);
  and[5] = 0x0F; xor[5] = 0x40;
  HINSTANCE me = GetModuleHandleA(0);
  HCURSOR a = CreateCursor(me, 11, 4, 32, 32, and, xor), b = CreateCursor(me, 15, 10, 32, 32, and, xor);
  memset(and, 0xFF, 128);
  HCURSOR blank = CreateCursor(me, 0, 0, 32, 32, and, none);
  printf("CreateCursor: %d %d, one with nothing drawn %d; each its own %d\n", a != 0, b != 0, blank != 0, a != b && b != blank && a != blank);
  // 10 wide: a line is 16 bits, and the 6 after the picture are nobody's
  static const BYTE and10[4] = {0xFF, 0xC0, 0xFF, 0xD5}, xor10[4] = {0x00, 0x3F, 0x00, 0x2A}, drawn10[4] = {0x00, 0x3F, 0x00, 0x40};
  HCURSOR n = CreateCursor(me, 0, 0, 10, 2, and10, xor10), m = CreateCursor(me, 0, 0, 10, 2, and10, drawn10);
  printf("CreateCursor 10 wide: %d, with its last pixel drawn %d\n", n != 0, m != 0); DestroyCursor(n); DestroyCursor(m);
  SetCursor(0);
  printf("SetCursor: the first after none %d, the second after the first %d, the blank one %d, none %d\n", SetCursor(a) == 0, SetCursor(b) == a, SetCursor(blank) == b, SetCursor(0) == blank);
  long long r; DWORD e;
  SetLastError(7777); r = DestroyCursor(a); e = GetLastError(); printf("DestroyCursor: %lld, error %lu\n", r, e);
  SetLastError(7777); r = DestroyCursor(a); e = GetLastError(); printf("DestroyCursor again: %lld, error %lu\n", r, e);
  SetLastError(7777); r = DestroyCursor(0); e = GetLastError(); printf("DestroyCursor of 0: %lld, error %lu\n", r, e);
  SetLastError(7777); r = DestroyCursor(LoadCursorA(0, (LPCSTR)IDC_ARROW)); e = GetLastError(); printf("DestroyCursor of the system's arrow: %lld, error %lu\n", r, e);
  { HCURSOR k = CreateCursor(me, 0, 0, 32, 32, and, xor); int d = DestroyIcon(k) != 0, again = DestroyCursor(k) != 0; printf("DestroyIcon of a made cursor: %d, DestroyCursor after it: %d\n", d, again); }
  // the pointer stays as it is while the cursor that is set is destroyed (seen in the runtime's log: tests/smallcalls.sh)
  SetCursor(b); SetCursor(blank); DestroyCursor(blank); SetCursorPos(100, 100);
  SetLastError(7777); r = SetCursor(blank) != 0; e = GetLastError(); SetCursorPos(101, 100); printf("SetCursor of a destroyed one: %lld, error %lu\n", r, e);
  SetCursor(0); SetCursor(b); SetLastError(7777); r = SetCursor(blank) != 0; e = GetLastError(); printf("  while another is set: %lld, error %lu, and that one stays %d\n", r, e, SetCursor(0) == b);
#ifndef _WIN64
  { HCURSOR k = CreateCursor(me, 0, 0, 32, 32, and, xor); HBITMAP mask = CreateBitmap(32, 64, 1, 1, NULL); ICONINFO icon = {TRUE, 0, 0, mask, NULL}; int bad = 0;
    for (int i = 0; i < 33000; i++) { HICON o = CreateIconIndirect(&icon); if (!o || !DestroyIcon(o)) bad++; }
    HCURSOR o = CreateCursor(me, 0, 0, 32, 32, and, none), p = CopyImage(o, IMAGE_CURSOR, 0, 0, 0), q = CopyImage(o, IMAGE_CURSOR, 0, 0, LR_COPYRETURNORG), d = CopyImage(p, IMAGE_CURSOR, 0, 0, LR_COPYDELETEORG);
    printf("CopyImage of a made cursor: another handle %d, itself when that will do %d, in its place %d\n", p && p != o, q == o, d && d != p);
    printf("  destroyed: the copy that was replaced %d, its copy %d, the first %d\n", DestroyCursor(p) != 0, DestroyCursor(d) != 0, DestroyCursor(o) != 0);
    SetLastError(7777); r = CopyImage(o, IMAGE_CURSOR, 0, 0, 0) != 0; e = GetLastError(); printf("CopyImage of a destroyed cursor: %lld, error %lu\n", r, e);
    printf("33000 icons, made and destroyed in turn: %d failed; a cursor made before them is there still %d\n", bad, DestroyCursor(k) != 0); DeleteObject(mask); }
#endif
  DestroyCursor(b);
  { int w = GetSystemMetrics(SM_CXCURSOR), h = GetSystemMetrics(SM_CYCURSOR); HCURSOR k = CreateCursor(me, 0, 0, w, h, and, xor); printf("a cursor of the size GetSystemMetrics gives: %d x %d, %d\n", w, h, k != 0); DestroyCursor(k); }
  SetLastError(7777); r = CreateCursor(me, 0, 0, 0, 32, and, xor) != 0; e = GetLastError(); printf("CreateCursor 0 wide: %lld, error %lu\n", r, e);
  SetLastError(7777); r = CreateCursor(me, 0, 0, 32, 0, and, xor) != 0; e = GetLastError(); printf("CreateCursor 0 high: %lld, error %lu\n", r, e);
  SetLastError(7777); r = CreateCursor(me, 0, 0, -32, 32, and, xor) != 0; e = GetLastError(); printf("CreateCursor -32 wide: %lld, error %lu\n", r, e);
  SetLastError(7777); r = DestroyIcon(0); e = GetLastError(); printf("DestroyIcon of 0: %lld, error %lu\n", r, e);
  // (Windows reads the masks without a look: a null one ends the program there)
}

// ---- windows ----
static int same(const RECT *a, const RECT *b) { return !memcmp(a, b, sizeof *a); }
// (Windows sets two bits in the extended style that it documents nowhere, 0x20000800: not looked at)
static void window_info(const char *name, HWND h, ATOM atom) {
  union { WINDOWINFO w; BYTE b[72]; } u; memset(&u, 0xCD, sizeof u); u.w.cbSize = sizeof(WINDOWINFO);
  SetLastError(7777); BOOL r = GetWindowInfo(h, &u.w); DWORD e = GetLastError();
  RECT rw, rc; POINT o = {0, 0}; GetWindowRect(h, &rw); GetClientRect(h, &rc); ClientToScreen(h, &o); rc.left += o.x; rc.right += o.x; rc.top += o.y; rc.bottom += o.y;
  printf("GetWindowInfo of %s: %d, error %lu; size %lu; its rectangle GetWindowRect's %d, its client area GetClientRect's %d; styles GetWindowLong's %d %d; active %lu; borders those of its client area %d; its class's atom %d; made for Windows 5 or later %d; nothing written after it %d\n",
    name, r, e, u.w.cbSize, same(&u.w.rcWindow, &rw), same(&u.w.rcClient, &rc), u.w.dwStyle == (DWORD)GetWindowLongA(h, GWL_STYLE), !((u.w.dwExStyle ^ (DWORD)GetWindowLongA(h, GWL_EXSTYLE)) & ~0x20000800u),
    u.w.dwWindowStatus, (LONG)u.w.cxWindowBorders == rc.left - rw.left && (LONG)u.w.cyWindowBorders == rw.bottom - rc.bottom, u.w.atomWindowType == atom, u.w.wCreatorVersion >= 0x0400, u.b[60] == 0xCD && u.b[71] == 0xCD);
}
static int while_made, asked;
static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
  if (m == WM_CREATE) { WINDOWINFO i = {sizeof i}; GetWindowInfo(h, &i); while_made = (i.dwStyle & WS_VISIBLE) != 0; asked = (((CREATESTRUCTA *)l)->style & WS_VISIBLE) != 0; }
  return DefWindowProcA(h, m, w, l);
}
static void windows_(void) {
  WNDCLASSA k = {0}; k.lpfnWndProc = proc; k.hInstance = GetModuleHandleA(0); k.lpszClassName = "smallcalls"; ATOM atom = RegisterClassA(&k);
  HWND h = CreateWindowExA(0, "smallcalls", "small calls", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 30, 400, 300, 0, 0, k.hInstance, 0);
  HWND p = CreateWindowExA(0, "smallcalls", "plain", WS_POPUP, 10, 20, 200, 100, 0, 0, k.hInstance, 0);
  SetForegroundWindow(h); SetActiveWindow(h);
  for (MSG m; PeekMessageA(&m, 0, 0, 0, PM_REMOVE);) DispatchMessageA(&m);
  window_info("a window with a caption", h, atom);
  window_info("a plain one", p, atom);
  HWND k1 = CreateWindowExA(0, "smallcalls", "child", WS_CHILD | WS_VISIBLE, 5, 5, 50, 40, h, (HMENU)7, k.hInstance, 0);
  MoveWindow(k1, 7, 9, 60, 45, FALSE); SetFocus(k1); WINDOWINFO i1 = {sizeof i1}, i2 = {sizeof i2}; GetWindowInfo(h, &i1); GetWindowInfo(k1, &i2);
  printf("GetWindowInfo with the keyboard at a child: the window active %lu, the child %lu\n", i1.dwWindowStatus, i2.dwWindowStatus);
  printf("  the child's place on the screen: %ld %ld from its parent's client area, %ld x %ld\n", i2.rcWindow.left - i1.rcClient.left, i2.rcWindow.top - i1.rcClient.top, i2.rcWindow.right - i2.rcWindow.left, i2.rcWindow.bottom - i2.rcWindow.top); DestroyWindow(k1);
  int v[10], n = 0; DWORD style = GetWindowLongW(p, GWL_STYLE);
#define SEEN (GetWindowInfo(p, &i2), v[n++] = (i2.dwStyle & WS_VISIBLE) != 0)
  SEEN; ShowWindow(p, SW_SHOW); SEEN; ShowWindow(p, SW_HIDE); SEEN; SetWindowLongW(p, GWL_STYLE, style | WS_VISIBLE); SEEN; SetWindowLongW(p, GWL_STYLE, style); SEEN;
  ShowWindow(p, SW_SHOW); SetWindowLongW(p, GWL_STYLE, style); SEEN; ShowWindow(p, SW_SHOW); SEEN; ShowWindow(p, SW_HIDE); SetWindowLongW(p, GWL_STYLE, style | WS_VISIBLE); ShowWindow(p, SW_HIDE); SEEN;
  printf("GetWindowInfo's WS_VISIBLE: made hidden %d, shown %d, hidden %d; the style set with it %d, without it %d; shown and the style set without it %d, shown again %d; hidden and set with it, hidden again %d\n", v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7]);
#ifndef _WIN64
  while_made = asked = -1; DestroyWindow(CreateWindowExA(0, "smallcalls", "seen while made", WS_POPUP | WS_VISIBLE, 0, 0, 90, 80, 0, 0, k.hInstance, 0));
  printf("  in WM_CREATE of a window made visible %d, in its CREATESTRUCT %d\n", while_made, asked);
#endif
  WINDOWINFO d = {sizeof d}; BOOL dr = GetWindowInfo(GetDesktopWindow(), &d);
  printf("GetWindowInfo of the desktop: %d, the screen's size %d, no borders %d\n", dr, d.rcWindow.left == 0 && d.rcWindow.top == 0 && d.rcWindow.right == GetSystemMetrics(SM_CXSCREEN) && d.rcWindow.bottom == GetSystemMetrics(SM_CYSCREEN) && same(&d.rcWindow, &d.rcClient), !d.cxWindowBorders && !d.cyWindowBorders);
  WINDOWINFO w; memset(&w, 0, sizeof w); w.cbSize = 0;
  SetLastError(7777); BOOL r = GetWindowInfo(h, &w); DWORD e = GetLastError(); printf("GetWindowInfo with cbSize 0: %d, error %lu, cbSize then %lu\n", r, e, w.cbSize);
  SetLastError(7777); r = GetWindowInfo((HWND)(ULONG_PTR)0x7770, &w); e = GetLastError(); printf("GetWindowInfo of no window: %d, error %lu\n", r, e);
  // the caret: there is none, then
  SetLastError(7777); r = SetCaretPos(5, 6); e = GetLastError(); printf("SetCaretPos with no caret: %d, error %lu\n", r, e); SetCaretPos(5, 6);
}

// ---- OffsetRect ----
static void rects(void) {
  RECT r = {10, -20, 30, 40};
  int a = OffsetRect(&r, -15, 7); printf("OffsetRect -15, 7: %d, %ld %ld %ld %ld\n", a, r.left, r.top, r.right, r.bottom);
  a = OffsetRect(&r, 0x7FFFFFFF, 0); printf("OffsetRect past the largest number: %d, %ld %ld %ld %ld\n", a, r.left, r.top, r.right, r.bottom);
  RECT none = {5, 5, 5, 5}; a = OffsetRect(&none, 1, 2); printf("OffsetRect of an empty one: %d, %ld %ld %ld %ld\n", a, none.left, none.top, none.right, none.bottom);
  SetLastError(7777); a = OffsetRect(NULL, 1, 2); DWORD e = GetLastError(); printf("OffsetRect of NULL: %d, error %lu\n", a, e);
}

// ---- SendInput ----
static void inputs(void) {
  INPUT i; memset(&i, 0, sizeof i); i.type = INPUT_MOUSE; i.mi.dwFlags = MOUSEEVENTF_MOVE;
  UINT r; DWORD e;
  SetLastError(7777); r = SendInput(1, &i, sizeof i); e = GetLastError(); printf("SendInput, the mouse by 0, 0: %u, error %lu\n", r, e);
  r = SendInput(1, &i, sizeof i); printf("SendInput again: %u\n", r);
  SetLastError(7777); r = SendInput(1, &i, sizeof i - 4); e = GetLastError(); printf("SendInput with a wrong size: %u, error %lu\n", r, e);
  SetLastError(7777); r = SendInput(0, &i, sizeof i); e = GetLastError(); printf("SendInput of none: %u, error %lu\n", r, e);
  SetLastError(7777); r = SendInput(1, NULL, sizeof i); e = GetLastError(); printf("SendInput of NULL: %u, error %lu\n", r, e);
}

// ---- wsprintfW ----
static void put(const char *what, const WCHAR *b, int n) {
  printf("wsprintfW %s: %d \"", what, n);
  for (; *b; b++) if (*b < 0x7F && *b >= ' ') putchar(*b); else printf("\\u%04x", *b);
  printf("\"\n");
}
#define W(fmt, ...) do { WCHAR b[1100]; int n = wsprintfW(b, L##fmt, ##__VA_ARGS__); put(fmt, b, n); } while (0)
static void prints(void) {
  W("_crash_%4d_%02d_%02dT%02d_%02d_%02d", 2026, 3, 9, 4, 5, 59);
  W("%d %i %u", -5, 2147483647, -1);
  W("[%5d] [%-5d] [%05d] [%.3d] [%5.3d] [%-5.3d]", 42, 42, 42, 42, 42, 42);
  W("[%05d] [%5d] [%.3d] [%.0d]", -42, -42, -42, 0);
  W("%x %X %#x %#X %08x %#08x", 0xBEEF, 0xBEEF, 0xBEEF, 0xBEEF, 0xBEEF, 0xBEEF);
  W("%#x %x", 0, 0);
  W("[%#10x] [%-#10x] [%#.6x] [%-05d] [%8.4x]", 0xBEEF, 0xBEEF, 0xBEEF, 42, 0xBE);
  W("%ld %lu %lx %hd %hu", -7L, 7UL, 0xABCDL, 0x12345, 0x1FFFF);
  W("%hi %hx %hX %#hx", 0x1FFFF, 0x12345, 0x1BEEF, 0x12345);
  W("[%8.5d] [%08.5d] [%-8.5d] [%.5I64d]", -42, -42, -42, -42LL);
  W("[%0#8x] [%0-5d] [%#08.6x] [%.0x]", 0xBEEF, 42, 0xBEEF, 0);
  W("%I64d %I64u %I64x %I32d", -5000000000LL, 10000000000ULL, 0x123456789ABCLL, -3);
  W("%lld", -5000000000LL);
  W("%Id", (INT_PTR)-6);
  W("%s|%ls|%hs|%S", L"wide", L"long", "narrow", "other");
  { WCHAR b[1100], m[16]; int n = wsprintfW(b, L"%S|%hs", "caf\xC3\xA9", "\xE2\x82\xAC"), k = MultiByteToWideChar(CP_ACP, 0, "caf\xC3\xA9|\xE2\x82\xAC", -1, m, 16);
    printf("wsprintfW %%S and %%hs of other letters: as MultiByteToWideChar %d\n", n == k - 1 && !memcmp(b, m, 2 * k)); }
  { WCHAR b[1100], m[32]; int n = wsprintfW(b, L"%S", "caf\xE9 au lait"), k = MultiByteToWideChar(CP_ACP, 0, "caf\xE9 au lait", -1, m, 32);
    printf("wsprintfW %%S of a text that is no UTF-8: as MultiByteToWideChar %d\n", n == k - 1 && !memcmp(b, m, 2 * k)); }
  W("[%8s] [%-8s] [%.2s] [%8.2s]", L"abc", L"abc", L"abc", L"abc");
  W("%s", L"\x0394\x65e5\x00e9");
  W("%c%c %C %hc %lc", L'a', L'\x0394', 'b', 'c', L'\x65e5');
  W("[%3c] [%-3c]", L'a', L'b');
  W("%s %S", (WCHAR *)NULL, (char *)NULL);
  W("[%8s] [%-8hs] [%.3s]", (WCHAR *)NULL, (char *)NULL, (WCHAR *)NULL);
  W("100%% %");
  W("%k %d", 5);
  W("%hhd", 0x12345); W("%wd|%ws|%I32u", 0x12345, L"wide", -1); W("%z|%d", 5);
  W("[%08.0d] [%08.d] [%#8.0x] [%5%]", -42, -42, 0xBEEF);
  W("[%+d] [% d]", 5, 5);
  W("[%*d]", 5, 42);
  W("[%05s] [%02s:%02s] [%-05s] [%05.1s] [%05S] [%03s]", L"ab", L"7", L"5", L"ab", L"ab", "ab", (WCHAR *)NULL);
  W("[%03c] [%-03c] [%03C]", L'x', L'x', 'x');
  W("[%#-8x] [%-#8x] [%--8d] [%##x] [%#-#08x] [%##08x]", 0xBEEF, 0xBEEF, 42, 42, 0xBEEF, 0xBEEF); W("[%0-8d]", 42); W("[%0#8x]", 42);
  W("[%.0c] [%.c] [%3.0c] [%03.c] [%8.2c]", L'x', L'x', L'x', L'x', L'x');
  W("[%.4p] [%8.p] [%#.4p] [%-#8.2p]", (void *)0x12, (void *)0x12, (void *)0x12, (void *)0x12);
  { WCHAR b[1100], big[1201]; for (int i = 0; i < 1200; i++) big[i] = L'a' + i % 26; big[1200] = 0;
    for (int i = 0; i < 1100; i++) b[i] = 0x7777;
    int n = wsprintfW(b, L"%s", big), k = 0; while (k < 1100 && b[k] && b[k] != 0x7777) k++;
    printf("wsprintfW of 1200 characters: %d, %d written, a zero after them %d\n", n, k, k < 1100 && b[k] == 0); }
  { WCHAR b[1100]; char big[1201]; memset(big, 'a', 1200); big[1200] = 0;
    int n = wsprintfW(b, L"x%S|y", big); printf("wsprintfW of 1200 bytes between others: %d, %.3ls\n", n, b);
    n = wsprintfW(b, L"%.1024S", big); printf("wsprintfW of 1024 bytes: %d\n", n); n = wsprintfW(b, L"%.1023S", big); printf("wsprintfW of 1023: %d\n", n);
    big[100] = 0; n = wsprintfW(b, L"%1000d%S|y", 5, big); printf("wsprintfW of 100 bytes after 1000: %d, ends %ls\n", n, b + n - 3); }
#ifdef _WIN64
  W("%p", (void *)0x1234ABCD5678);
#else
  W("%p", (void *)0x1234ABCD);
#endif
}

// Converted text and letters that do not fit in their width, after `at` others, for both functions: what each gives back
static void fits(void) {
  static const char *const f[] = {"%8S|", "%-8S|", "%08S|", "%8.3S|", "%20.0S|", "%S|", "%8s|", "%C|", "%8C|", "%-8c|"};
  for (int i = 0; i < 10; i++) {
    printf("a width at the end, %s", f[i]);
    for (int at = 1002; at < 1025; at++) {
      char fa[1100], a[1100]; WCHAR fw[1100], w[1100]; memset(fa, '.', at); strcpy(fa + at, f[i]); int k = 0; do fw[k] = fa[k]; while (fa[k++]);
      int t = f[i][strlen(f[i]) - 2], n = t == 'S' ? wsprintfA(a, fa, L"abcde") : t == 's' ? wsprintfA(a, fa, "abcde") : wsprintfA(a, fa, 'x'), m = t == 'S' ? wsprintfW(w, fw, "abcde") : t == 's' ? wsprintfW(w, fw, L"abcde") : wsprintfW(w, fw, 'x');
      printf(at > 1002 ? ", %d%s" : ": %d%s", n, n == m && !a[n] && !w[m] ? "" : " (not both)");
    }
    printf("\n");
  }
  char a[1100]; WCHAR w[1100]; int n = wsprintfA(a, "[%1100S]", L"abc"), m = wsprintfW(w, L"[%1100S]", "abc"); printf("a width of 1100: %d %d", n, m); n = wsprintfA(a, "[%1022S]", L"abc"); m = wsprintfW(w, L"[%1022S]", "abc"); printf(", of 1022: %d %d\n", n, m);
}

// ---- wsprintfA: the same formatter, writing bytes ----
static void put_a(const char *what, const char *b, int n) {
  printf("wsprintfA %s: %d \"", what, n);
  for (; *b; b++) if (*b < 0x7F && *b >= ' ') putchar(*b); else printf("\\x%02x", (BYTE)*b);
  printf("\"\n");
}
#define A(fmt, ...) do { char b[1100]; int n = wsprintfA(b, fmt, ##__VA_ARGS__); put_a(fmt, b, n); } while (0)
static void prints_a(void) {
  A("%s %d%%, %08X", "score", -42, 0xBEEF);
  A("[%5d] [%-5d] [%05d] [%.3d] [%5.3d] [%-5.3d]", 42, 42, 42, 42, 42, 42);
  A("[%05d] [%5d] [%.3d] [%.0d]", -42, -42, -42, 0);
  A("%x %X %#x %#X %08x %#08x", 0xBEEF, 0xBEEF, 0xBEEF, 0xBEEF, 0xBEEF, 0xBEEF);
  A("%ld %lu %lx %hd %hu %hx", -7L, 7UL, 0xABCDL, 0x12345, 0x1FFFF, 0x12345);
  A("[%8.5d] [%08.5d] [%-8.5d] [%.5I64d]", -42, -42, -42, -42LL);
  A("%I64d %I64u %I64x %I32d", -5000000000LL, 10000000000ULL, 0x123456789ABCLL, -3);
  A("%lld", -5000000000LL);
  A("%s|%ls|%hs|%S|%ws|%hS", "narrow", L"long", "short", L"other", L"wide", "bytes");
  A("[%8s] [%-8s] [%.2s] [%8.2s]", "abc", "abc", "abc", "abc");
  A("[%8S] [%-8S] [%.2S] [%8.2S]", L"abc", L"abc", L"abc", L"abc");
  A("%s|\xC3\xA9|%c", "caf\xC3\xA9 \xE9", 0xE9);
  A("%c%c %C %hc %lc", 'a', 0x162, L'b', 'c', L'd');
  A("[%3c] [%-3c] [%3C]", 'a', 'b', L'c');
  A("[%s] [%S] [%5s] [%.3s]", (char *)NULL, (WCHAR *)NULL, (char *)NULL, (char *)NULL);
  A("%f %e %g|%d", 5, 6);
  A("[%+d] [% d] [%*d]", 5, 5, 5, 42);
  A("%k %z %hhd %d%", 5);
  A("[%05s] [%02s:%02s] [%-05s] [%05.1s] [%05S] [%03s]", "ab", "7", "5", "ab", "ab", L"ab", (char *)NULL);
  A("[%03c] [%-03c] [%03C]", 'x', 'x', L'x');
  A("[%#-8x] [%-#8x] [%--8d] [%##x] [%#-#08x] [%##08x]", 0xBEEF, 0xBEEF, 42, 42, 0xBEEF, 0xBEEF); A("[%0-8d]", 42); A("[%0#8x]", 42);
  A("[%.0c] [%.c] [%3.0c] [%03.c] [%8.2c]", 'x', 'x', 'x', 'x', 'x');
  A("[%.4p] [%8.p] [%#.4p] [%-#8.2p]", (void *)0x12, (void *)0x12, (void *)0x12, (void *)0x12);
  A("[%C%lc] [%3C] [%-4lc] [%C] [%lc]", 0x20AC, 0x152, 0x2122, 0x201C, 0x65E5, 0xD83D);
#ifdef _WIN64
  { char b[1100], m[32]; int n = wsprintfA(b, "%S|%ls", L"caf\xe9 \x20ac", L"\xe9t\xe9"), k = WideCharToMultiByte(CP_ACP, 0, L"caf\xe9 \x20ac|\xe9t\xe9", -1, m, 32, 0, 0);
    printf("wsprintfA %%S and %%ls of other letters: as WideCharToMultiByte %d\n", n == k - 1 && !memcmp(b, m, k)); }
#endif
  A("[%C] [%3lc]", 0xE9, 0xE9);
  { char b[32]; memset(b, '#', sizeof b); int n = wsprintfA(b, "%.7S", L"\xe9\xe9\xe9\xe9\xe9\xe9\xe9\xe9"); printf("wsprintfA %%.7S of letters with an accent: at most 7 %d, nothing after the zero %d\n", n <= 7, b[n] == 0 && b[8] == '#'); }
  { char b[1100]; WCHAR e[701]; for (int i = 0; i < 700; i++) e[i] = 0xE9; e[700] = 0;
    int n = wsprintfA(b, "%S", e); printf("wsprintfA of 700 letters with an accent: some %d, a zero after them %d\n", n >= 700, b[n] == 0); }
  { char b[1100]; HANDLE h = CreateFileW(L"small caf\xe9.tmp", GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0); CloseHandle(h);
    wsprintfA(b, "small %S.tmp", L"caf\xe9"); h = CreateFileA(b, GENERIC_READ, 0, 0, OPEN_EXISTING, FILE_FLAG_DELETE_ON_CLOSE, 0);
    printf("wsprintfA of a file's name with an accent: opened %d\n", h != INVALID_HANDLE_VALUE); if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
  { char b[1100], big[1201]; WCHAR wide[1201]; for (int i = 0; i < 1200; i++) wide[i] = big[i] = 'a' + i % 26; wide[1200] = big[1200] = 0;
    for (int w = 0; w < 3; w++) {
      memset(b, '#', sizeof b); int n = w == 2 ? wsprintfA(b, "%1100d", 5) : w ? wsprintfA(b, "%S", wide) : wsprintfA(b, "%s", big), k = 0; while (k < 1100 && b[k] && b[k] != '#') k++;
      printf("wsprintfA of 1200 %s: %d, %d written, a zero after them %d\n", w == 2 ? "spaces, or so" : w ? "wide characters" : "characters", n, k, k < 1100 && b[k] == 0); } }
  { char b[1100]; WCHAR wide[1201]; for (int i = 0; i < 1200; i++) wide[i] = L'a'; wide[1200] = 0;
    int n = wsprintfA(b, "x%S|y", wide); printf("wsprintfA of 1200 wide characters between others: %d, %.8s\n", n, b);
    wide[100] = 0; n = wsprintfA(b, "%1000d%S|y", 5, wide); printf("wsprintfA of 100 after 1000: %d, ends %s\n", n, b + n - 3);
    wide[100] = L'a'; n = wsprintfA(b, "%.1024S", wide); printf("wsprintfA of 1024 wide characters: %d\n", n); n = wsprintfA(b, "%.1023S", wide); printf("wsprintfA of 1023: %d\n", n); }
  A("%p", (void *)(INT_PTR)0x1234ABCD);
}

#ifndef _WIN64
// ---- DirectInputCreateEx ----
static void dinput(void) {
  static const GUID other = {0x12345678, 0x9abc, 0xdef0, {1, 2, 3, 4, 5, 6, 7, 8}};
  static const struct { const char *name; DWORD version; const GUID *iid; } t[] = {
    {"IDirectInput7A", 0x700, &IID_IDirectInput7A}, {"IDirectInput2A", 0x700, &IID_IDirectInput2A}, {"IDirectInputA", 0x700, &IID_IDirectInputA},
    {"IDirectInput7A, version 0x500", 0x500, &IID_IDirectInput7A}, {"IDirectInput7A, version 0x300", 0x300, &IID_IDirectInput7A},
    {"IUnknown", 0x700, &IID_IUnknown}, {"an interface it has not", 0x700, &other}, {"IDirectInput7A, version 0x800", 0x800, &IID_IDirectInput7A}, {"IDirectInput7A, version 0", 0, &IID_IDirectInput7A}};
  HINSTANCE me = GetModuleHandleA(0);
  for (int i = 0; i < 9; i++) {
    void *d = (void *)0x55; HRESULT r = DirectInputCreateEx(me, t[i].version, t[i].iid, &d, 0);
    printf("DirectInputCreateEx, %s: 0x%08lx, %s", t[i].name, r, d == (void *)0x55 ? "not written" : d ? "an object" : "NULL");
    if (r == 0 && d) {
      IDirectInput7A *o = d; IDirectInputDevice7A *k = 0;
      if (i == 0) { HRESULT q = o->lpVtbl->CreateDeviceEx(o, &GUID_SysKeyboard, &IID_IDirectInputDevice7A, (void **)&k, 0); printf(", its keyboard 0x%08lx", q); if (k) k->lpVtbl->Release(k); }
      printf(", released %lu", o->lpVtbl->Release(o));
    }
    printf("\n");
  }
  printf("DirectInputCreateEx to NULL: 0x%08lx\n", DirectInputCreateEx(me, 0x700, &IID_IDirectInput7A, NULL, 0));
}
#endif

int main(int argc, char **argv) {
  setvbuf(stdout, 0, _IONBF, 0);
  copies(); rects(); prints(); prints_a(); fits(); cursors(); windows_(); inputs();
#ifndef _WIN64
  dinput();
#endif
  (void)argc; (void)argv;
  return 0;
}
