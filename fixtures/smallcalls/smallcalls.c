// SPDX-License-Identifier: GPL-2.0-or-later
// Nine small Windows functions, with what each says of a wrong argument (tests/run.sh smallcalls): DirectInputCreateEx
// (32 bits only), lstrcpynA, CreateCursor, DestroyCursor, GetWindowInfo, OffsetRect, SendInput, SetCaretPos, wsprintfW.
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

// ---- UTF-8 that is broken: MultiByteToWideChar, which wsprintfW reads as where the code page is UTF-8 ----
static void broken(void) {
  static const char *const t[] = {"caf\xE9 au lait", "\xE2\x82" "A", "\xE2\x82", "\xF0\x9F\x98" "A", "\xF0\x9F" "\xC3\xA9", "\x82\x82" "A", "\xC0\x80" "A", "\xE0\x80\x80" "A", "\xED\xA0\x80" "A",
    "\xF4\x90\x80\x80" "A", "\xF0\x8F\xBF\xBF" "A", "\xF5\x80" "A", "\xFF" "A", "\xF0\x9F\x98\x80\xE2\x82\xAC\xC3\xA9"};
  for (int i = 0; i < 14; i++) {
    WCHAR w[32]; int need = MultiByteToWideChar(CP_UTF8, 0, t[i], -1, 0, 0), n = MultiByteToWideChar(CP_UTF8, 0, t[i], -1, w, 32);
    printf("UTF-8"); for (const char *p = t[i]; *p; p++) printf(" %02x", (BYTE)*p); printf(": %d %d,", need, n); for (int k = 0; k + 1 < n; k++) printf(" %04x", w[k]); printf("\n");
  }
  // a code page named by its number: one byte a character, there and back
  for (int i = 0; i < 2; i++) {
    UINT page = i ? 28591 : 1252; WCHAR w[32]; char b[32]; int n = MultiByteToWideChar(page, 0, "\xA9 caf\xE9 \xC3\xA9", -1, w, 32), m = WideCharToMultiByte(page, 0, w, -1, b, 32, 0, 0);
    int cut = MultiByteToWideChar(page, 0, "caf\xE9 au lait", 4, w + 16, 16), lost = WideCharToMultiByte(page, 0, L"a\x65e5" L"b", -1, b + 16, 16, 0, 0);
    printf("code page %u: %d", page, n); for (int k = 0; k + 1 < n; k++) printf(" %04x", w[k]); printf("; back %d, the same %d; 4 bytes %d %04x; a letter it lacks %d %s\n", m, !strcmp(b, "\xA9 caf\xE9 \xC3\xA9"), cut, w[19], lost, b + 16);
  }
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
  SetCursor(b); SetCursor(blank); DestroyCursor(blank); SetCursorPos(100, 100); SetCursor(0);
#ifndef _WIN64
  { HCURSOR k = CreateCursor(me, 0, 0, 32, 32, and, xor); HBITMAP mask = CreateBitmap(32, 64, 1, 1, NULL); ICONINFO icon = {TRUE, 0, 0, mask, NULL}; int bad = 0;
    for (int i = 0; i < 33000; i++) { HICON o = CreateIconIndirect(&icon); if (!o || !DestroyIcon(o)) bad++; }
    printf("33000 icons, made and destroyed in turn: %d failed; a cursor made before them is there still %d\n", bad, DestroyCursor(k) != 0); DeleteObject(mask); }
#endif
  DestroyCursor(b);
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
static void windows_(void) {
  WNDCLASSA k = {0}; k.lpfnWndProc = DefWindowProcA; k.hInstance = GetModuleHandleA(0); k.lpszClassName = "smallcalls"; ATOM atom = RegisterClassA(&k);
  HWND h = CreateWindowExA(0, "smallcalls", "small calls", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 30, 400, 300, 0, 0, k.hInstance, 0);
  HWND p = CreateWindowExA(0, "smallcalls", "plain", WS_POPUP, 10, 20, 200, 100, 0, 0, k.hInstance, 0);
  SetForegroundWindow(h); SetActiveWindow(h);
  for (MSG m; PeekMessageA(&m, 0, 0, 0, PM_REMOVE);) DispatchMessageA(&m);
  window_info("a window with a caption", h, atom);
  window_info("a plain one", p, atom);
  HWND k1 = CreateWindowExA(0, "smallcalls", "child", WS_CHILD | WS_VISIBLE, 5, 5, 50, 40, h, (HMENU)7, k.hInstance, 0);
  SetFocus(k1); WINDOWINFO i1 = {sizeof i1}, i2 = {sizeof i2}; GetWindowInfo(h, &i1); GetWindowInfo(k1, &i2);
  printf("GetWindowInfo with the keyboard at a child: the window active %lu, the child %lu\n", i1.dwWindowStatus, i2.dwWindowStatus); DestroyWindow(k1);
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
  { WCHAR b[1100]; int n = wsprintfW(b, L"%S", "caf\xE9 au lait");   // (no UTF-8, whatever the code page is)
    int k = MultiByteToWideChar(CP_ACP, 0, "caf\xE9 au lait", -1, 0, 0); if (k != n + 1) printf("MultiByteToWideChar gives another length: %d\n", k);
    printf("wsprintfW %%S, a letter of one byte: %d characters, those after it stay %d\n", n, !memcmp(b, L"caf", 6) && !memcmp(b + 4, L" au lait", 18)); }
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
  { WCHAR b[1100], big[1201]; for (int i = 0; i < 1200; i++) big[i] = L'a' + i % 26; big[1200] = 0;
    for (int i = 0; i < 1100; i++) b[i] = 0x7777;
    int n = wsprintfW(b, L"%s", big), k = 0; while (k < 1100 && b[k] && b[k] != 0x7777) k++;
    printf("wsprintfW of 1200 characters: %d, %d written, a zero after them %d\n", n, k, k < 1100 && b[k] == 0); }
#ifdef _WIN64
  W("%p", (void *)0x1234ABCD5678);
#else
  W("%p", (void *)0x1234ABCD);
#endif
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
  copies(); rects(); prints(); broken(); cursors(); windows_(); inputs();
#ifndef _WIN64
  dinput();
#endif
  (void)argc; (void)argv;
  return 0;
}
