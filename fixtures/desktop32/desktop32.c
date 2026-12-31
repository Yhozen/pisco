// SPDX-License-Identifier: GPL-2.0-or-later
// A 32-bit program that asks what SDL 2 asks of the desktop before its first frame (VVVVVV, docs/vvvvvv.md): the
// monitor and its mode, the keyboard's layout, rectangles, the screen's pixel format through GetDIBits, messages to a
// thread and the wait for them, notices of devices, HID and SetupAPI with no device, XInput 1.3 with no pad, DirectInput
// through COM, the clipboard, a file that is no device; and what its message box and the HLSL compiler ask (Super
// Hexagon, docs/super-hexagon.md): a text's extent, DrawText, a layered window, msvcrt.dll's _s functions. One line a check. expected.txt is what Wine 11.22 prints on a
// screen of 1024x768 (tools/oracle-wine/oracle.sh run), but for two answers that are Windows's as Microsoft documents
// them: an extended key's scan code has 0xE0 above it (VK_LEFT: e04b; Wine 4b), and a message to a thread there is not
// is ERROR_INVALID_THREAD_ID (1444; Wine 87).
// The line of two threads that each read their own messages is by Microsoft's pages for GetMessage, PostThreadMessage,
// SetTimer and PostQuitMessage: Wine was not asked.
// With the argument "pad" it does one other thing: it asks for notices of HID devices for two windows and of disks for
// a third, and a gamepad comes, goes, comes and goes: once with the queue full, once with room for one window's notice
// only, and at the end one notice is given up while its message is in the queue. It prints what each window was told and
// what XInput 1.3 says (expected-pad.txt; tests/gfx/desktop32-pad.sh is the page with the gamepad).
#define UNICODE
#define _UNICODE
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <initguid.h>
#include <dinput.h>
#include <dbt.h>
#include <setupapi.h>
#include <hidsdi.h>
#include <userenv.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int calls;
static BOOL CALLBACK monitor(HMONITOR m, HDC dc, RECT *r, LPARAM p) { (void)m; (void)dc; calls++; printf("a monitor at %ld,%ld to %ld,%ld; its data 0x%lx\n", r->left, r->top, r->right, r->bottom, (long)p); return TRUE; }
static int came[3], went[3], others; static HWND asked[3];   // the third: the window of the disks, once it asks for HID too
static BOOL CALLBACK count_device(const DIDEVICEINSTANCEW *d, void *n) { (void)d; ++*(int *)n; return DIENUM_CONTINUE; }
static LRESULT CALLBACK told(HWND w, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_DEVICECHANGE && lp) {
    DEV_BROADCAST_HDR *h = (DEV_BROADCAST_HDR *)lp; int i = w == asked[0] ? 0 : w == asked[1] ? 1 : w == asked[2] ? 2 : -1;
    if (i < 0 || h->dbch_size < sizeof(DEV_BROADCAST_DEVICEINTERFACE_W) || h->dbch_devicetype != DBT_DEVTYP_DEVICEINTERFACE) others++;
    else if (wp == DBT_DEVICEARRIVAL) came[i]++; else if (wp == DBT_DEVICEREMOVECOMPLETE) went[i]++; else others++;
  }
  return DefWindowProcW(w, m, wp, lp);
}
static DWORD (WINAPI *get)(DWORD, void *);
static struct { DWORD packet; WORD buttons; BYTE left, right; SHORT lx, ly, rx, ry; } st;
// takes up to so many messages, and gives how many there were
static int take(int most) { MSG m; int n = 0; while (n < most && PeekMessageW(&m, 0, 0, 0, PM_REMOVE)) { DispatchMessageW(&m); n++; } return n; }
// fills the queue: how many went in
static int fill(void) { int n = 0; SetLastError(0); while (n < 20000 && PostMessageW(asked[0], WM_APP, 0, 0)) n++; return n; }
// waits until XInput says so, and looks at no message meanwhile
static DWORD until(DWORD what) { DWORD e, from = GetTickCount(); while ((e = get(0, &st)) != what && GetTickCount() - from < 20000) Sleep(5); return e; }
static void say(const char *when) { printf("%s: the first told %d came %d went, the second %d and %d; other notices %d\n", when, came[0], went[0], came[1], went[1], others); }
static int pad(void) {
  static const GUID hid = {0x4D1E55B2, 0xF16F, 0x11CF, {0x88, 0xCB, 0x00, 0x11, 0x11, 0x00, 0x00, 0x30}}, disk = {0x53F56307, 0xB6BF, 0x11D0, {0x94, 0xF2, 0x00, 0xA0, 0xC9, 0x1E, 0xFB, 0x8B}};
  WNDCLASSW wc; memset(&wc, 0, sizeof wc); wc.lpfnWndProc = told; wc.lpszClassName = L"desktop32 pad"; wc.hInstance = GetModuleHandleW(0); RegisterClassW(&wc);
  HWND w[3]; for (int i = 0; i < 3; i++) w[i] = CreateWindowExW(0, L"desktop32 pad", L"pad", WS_OVERLAPPEDWINDOW, 0, 0, 200, 100, 0, 0, 0, 0);
  asked[0] = w[0]; asked[1] = w[1];
  HMODULE xi = LoadLibraryW(L"XInput1_3.dll"); get = (void *)GetProcAddress(xi, "XInputGetState");
  DWORD (WINAPI *guids)(DWORD, GUID *, GUID *) = (void *)GetProcAddress(xi, (LPCSTR)6), (WINAPI *key)(DWORD, DWORD, void *) = (void *)GetProcAddress(xi, (LPCSTR)8);
  DEV_BROADCAST_DEVICEINTERFACE_W f; memset(&f, 0, sizeof f); f.dbcc_size = sizeof f; f.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE; HDEVNOTIFY h[3];
  for (int i = 0; i < 3; i++) { f.dbcc_classguid = i < 2 ? hid : disk; h[i] = RegisterDeviceNotificationW(w[i], &f, DEVICE_NOTIFY_WINDOW_HANDLE); }
  GUID play = hid, record = hid, none; memset(&none, 0, sizeof none); BYTE ks[8];
  take(20000); int n = fill(); DWORD e = GetLastError(), t = PostThreadMessageW(GetCurrentThreadId(), WM_APP, 0, 0) ? 0 : GetLastError();
  printf("the queue is full: PostMessage %lu, PostThreadMessage %lu; XInputGetState %lu, a keystroke %lu, the headset %lu\n", e, t, get(0, &st), key(0, 0, ks), guids(0, &play, &record));
  e = until(0); printf("a gamepad: XInputGetState %lu, buttons 0x%x, the left stick %d %d, the right trigger %d; a keystroke %lu\n", e, st.buttons, st.lx, st.ly, st.right, key(0, 0, ks));
  e = guids(0, &play, &record); printf("its headset: %lu, none %d %d\n", e, !memcmp(&play, &none, 16), !memcmp(&record, &none, 16));
  n = take(20000) - n; printf("messages past those posted: %d\n", n); say("it came");
  // it goes with the queue full, room is made for one notice, and it is back before the second window's fits
  fill(); until(1167); take(2); until(0); take(20000); say("it went and came");
  // it goes: the first window's notice is taken, the second's is in the queue when that window gives its notice up
  // The third window asks while the gamepad is there: it is told that it went, and not that it came
  asked[2] = w[2]; f.dbcc_classguid = hid; HDEVNOTIFY late = RegisterDeviceNotificationW(w[2], &f, DEVICE_NOTIFY_WINDOW_HANDLE); take(20000);
  until(1167); take(1); int up = UnregisterDeviceNotification(h[1]); void *b[16]; for (int i = 0; i < 16; i++) if ((b[i] = malloc(32))) memset(b[i], 0xFF, 32);
  for (DWORD from = GetTickCount(); GetTickCount() - from < 300; Sleep(5)) take(20000);
  say("it went"); printf("the window that asked late: told %d came %d went\n", came[2], went[2]); UnregisterDeviceNotification(late); for (int i = 0; i < 16; i++) free(b[i]);
  int first = UnregisterDeviceNotification(h[0]), third = UnregisterDeviceNotification(h[2]); int again = UnregisterDeviceNotification(h[1]);
  printf("given up: %d %d %d, and once more %d\n", first, up, third, again); return 0;
}
// a text's extent and DrawText's lines, in lines and in the extent's own numbers: no font's sizes are said
static void texts(HWND w) {
  HDC dc = CreateCompatibleDC(0); TEXTMETRICW tm = {0}; GetTextMetricsW(dc, &tm); SIZE one, two = {0, 0}; int h = tm.tmHeight;   // (a DC in memory, as SDL's)
  if (h < 1) { printf("GetTextMetricsW: no font\n"); return; }
  int ok = GetTextExtentPoint32W(dc, L"abc", 3, &one), ok2 = GetTextExtentPoint32A(dc, "abc", 3, &two);
  printf("GetTextExtentPoint32: wide %d, narrow %d, the same %d, the font's height %d", ok, ok2, one.cx > 0 && one.cx == two.cx && one.cy == two.cy, one.cy == h);
  ok = GetTextExtentPoint32W(dc, L"abc", 0, &two); printf("; of nothing %d: %ld\n", ok, two.cx);
  static const struct { const WCHAR *t; int n; UINT flags; } d[] = {{L"abc", -1, 0}, {L"abc", 3, 0}, {L"abc\nabc", -1, 0}, {L"abc\r\nabc", -1, 0}, {L"abc\n", -1, 0}, {L"abc\n\nabc", -1, 0}, {L"\n", -1, 0},
    {L"abc\nabc", -1, DT_SINGLELINE}, {L"", -1, 0}, {L"", -1, DT_SINGLELINE}, {L"abc", 0, 0}, {L"", 0, 0}};
  printf("DrawTextW, measured (lines answered, the rectangle's, as wide as abc):");
  for (int i = 0; i < 12; i++) { RECT r = {7, 5, 9, 6}; int a = DrawTextW(dc, d[i].t, d[i].n, &r, d[i].flags | DT_CALCRECT | DT_NOPREFIX); if (r.right == 9 && r.bottom == 6) printf(" %d as it was", a / h); else printf(" %d %ld %d", a / h, (r.bottom - 5) / h, r.right - 7 == one.cx); printf(i < 11 ? "," : "\n"); }
  DeleteDC(dc);
  SetLastError(0); ok = SetLayeredWindowAttributes(w, 0, 128, LWA_ALPHA); printf("SetLayeredWindowAttributes: of a window that is not layered %d", ok);
  SetWindowLongW(w, GWL_EXSTYLE, GetWindowLongW(w, GWL_EXSTYLE) | WS_EX_LAYERED); printf("; layered %d", SetLayeredWindowAttributes(w, 0, 128, LWA_ALPHA));
  SetLastError(0); ok = SetLayeredWindowAttributes((HWND)0x7777, 0, 128, LWA_ALPHA); printf("; of no window %d, error %lu\n", ok, GetLastError());
}
// what a DLL of Windows takes from msvcrt.dll (the program's own C runtime is another), with '#' where nothing was written
static void crt(void) {
  HMODULE m = LoadLibraryW(L"msvcrt.dll"); WCHAR b[8]; char a[8];
#define F(r, n, ...) r (__cdecl *n)(__VA_ARGS__) = (void *)GetProcAddress(m, #n)
  F(int, _vsnwprintf, WCHAR *, size_t, const WCHAR *, va_list); F(int, _snwprintf_s, WCHAR *, size_t, size_t, const WCHAR *, ...); F(int, swprintf_s, WCHAR *, size_t, const WCHAR *, ...);
  F(int, sprintf_s, char *, size_t, const char *, ...); F(int, memcpy_s, void *, size_t, const void *, size_t); F(int, _memicmp, const void *, const void *, size_t); F(void, _ftol2, void);
  static const DWORD args[] = {12345}; va_list v = (va_list)args; int n;
#define CLEAR for (int i = 0; i < 8; i++) b[i] = a[i] = '#'
#define SHOW(t, x) printf(t " %d ", n); for (int i = 0; i < 8; i++) putchar((x)[i] ? (int)(x)[i] : '.')
  CLEAR; n = _vsnwprintf(b, 8, L"%d", v); SHOW("_vsnwprintf: in 8", b); CLEAR; n = _vsnwprintf(b, 5, L"%d", v); SHOW(", in 5", b); CLEAR; n = _vsnwprintf(b, 3, L"%d", v); SHOW(", in 3", b);
  CLEAR; n = _vsnwprintf(b, 0x7FFFFFFF, L"%d", v); SHOW(", in 0x7fffffff", b); n = _vsnwprintf(0, 0, L"%d", v); printf(", its length %d\n", n);
  CLEAR; n = _snwprintf_s(b, 8, 7, L"%d", 12345); SHOW("_snwprintf_s: in 8", b); CLEAR; n = _snwprintf_s(b, 8, 3, L"%d", 12345); SHOW(", three of it", b); CLEAR; n = _snwprintf_s(b, 4, (size_t)-1, L"%d", 12345); SHOW(", cut", b); printf("\n");
  CLEAR; n = swprintf_s(b, 8, L"%s", L"ab"); SHOW("swprintf_s", b); CLEAR; n = sprintf_s(a, 8, "%s", "ab"); SHOW("; sprintf_s", a); CLEAR; n = memcpy_s(a, 8, "xyz", 3); SHOW("; memcpy_s", a);
  printf("; _memicmp %d %d\n", _memicmp("aBc", "AbC", 3), _memicmp("abc", "abd", 3) < 0);
  static const double x[] = {2.9, -2.9, 5e9, 1e30}; printf("_ftol2:"); for (int i = 0; i < 4; i++) { DWORD lo, hi; __asm__ volatile("fldl %2; call *%3" : "=a"(lo), "=d"(hi) : "m"(x[i]), "c"(_ftol2) : "cc", "memory"); printf(" %lx:%lx", hi, lo); } printf("\n");
}
// Two threads with a queue each: `other` hears its own timer and what is posted to it, and closes the first thread's
// window, whose procedure posts WM_QUIT: that one is the first thread's
static HWND second; static HANDLE ready, go; static char heard[200];
static LRESULT CALLBACK ends(HWND w, UINT m, WPARAM wp, LPARAM lp) { if (m == WM_DESTROY) PostQuitMessage(9); return DefWindowProcW(w, m, wp, lp); }
static DWORD WINAPI other(void *p) {
  MSG m; (void)p; SetEvent(ready); WaitForSingleObject(go, INFINITE);
  UINT_PTR t = SetTimer(0, 0, 10, 0); BOOL g = GetMessageW(&m, 0, 0, 0); KillTimer(0, t);
  int n = sprintf(heard, "its timer %d", g && m.message == WM_TIMER && m.wParam == t && !m.hwnd);
  while (PeekMessageW(&m, 0, 0, 0, PM_REMOVE)) {} SetEvent(ready);
  g = GetMessageW(&m, 0, 0, 0); n += sprintf(heard + n, ", a message posted to it %d", g && m.message == WM_APP + 5 && !m.hwnd);
  Sleep(50); SendMessageW(second, WM_CLOSE, 0, 0); n += sprintf(heard + n, ", a WM_QUIT %d", PeekMessageW(&m, 0, 0, 0, PM_NOREMOVE));
  return 0;
}
static void two_threads(void) {
  WNDCLASSW wc; memset(&wc, 0, sizeof wc); wc.lpfnWndProc = ends; wc.lpszClassName = L"desktop32 ends"; wc.hInstance = GetModuleHandleW(0); RegisterClassW(&wc);
  second = CreateWindowExW(0, L"desktop32 ends", L"second", WS_OVERLAPPEDWINDOW, 0, 0, 200, 100, 0, 0, 0, 0);
  ready = CreateEventW(0, FALSE, FALSE, 0); go = CreateEventW(0, FALSE, FALSE, 0); DWORD id; HANDLE t = CreateThread(0, 0, other, 0, 0, &id);
  WaitForSingleObject(ready, INFINITE); SetLastError(0); BOOL early = PostThreadMessageW(id, WM_APP + 4, 0, 0); DWORD e = GetLastError();
  SetEvent(go); WaitForSingleObject(ready, INFINITE); BOOL then = PostThreadMessageW(id, WM_APP + 5, 0, 0);
  MSG m; int strange = 0; while (GetMessageW(&m, 0, 0, 0)) { strange += m.message == WM_APP + 5 || m.message == WM_TIMER; DispatchMessageW(&m); }
  DWORD ended = WaitForSingleObject(t, 5000);
  printf("two threads: a message to one that has no queue yet %d, error %lu, once it has %d; it hears %s; the first gets WM_QUIT(%d), and of the other's %d; ended %d\n",
    early, e, then, heard, m.message == WM_QUIT ? (int)m.wParam : -1, strange, ended == WAIT_OBJECT_0);
}
int main(int argc, char **argv) {
  setvbuf(stdout, 0, _IONBF, 0); if (argc > 1 && !strcmp(argv[1], "pad")) return pad();
  // the monitor and its mode
  int ok = EnumDisplayMonitors(0, 0, monitor, 0x1234); printf("EnumDisplayMonitors %d: called %d times\n", ok, calls);
  WNDCLASSW wc; memset(&wc, 0, sizeof wc); wc.lpfnWndProc = DefWindowProcW; wc.lpszClassName = L"desktop32 window"; wc.hInstance = GetModuleHandleW(0); RegisterClassW(&wc);
  HWND w = CreateWindowExW(0, L"desktop32 window", L"desktop32", WS_OVERLAPPEDWINDOW, 10, 20, 300, 200, 0, 0, 0, 0);
  POINT p = {5, 5}; RECT at = {0, 0, 9, 9}; HMONITOR m = MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST);
  printf("MonitorFromWindow, FromPoint and FromRect: the same %d\n", m && m == MonitorFromPoint(p, MONITOR_DEFAULTTOPRIMARY) && m == MonitorFromRect(&at, MONITOR_DEFAULTTOPRIMARY));
  MONITORINFOEXW mi; memset(&mi, 0, sizeof mi); mi.cbSize = sizeof mi; ok = GetMonitorInfoW(m, (MONITORINFO *)&mi);
  printf("GetMonitorInfoW %d: %ldx%ld, primary %lu, \"%ls\"\n", ok, mi.rcMonitor.right, mi.rcMonitor.bottom, mi.dwFlags & 1, mi.szDevice);
  mi.cbSize = 12; printf("of a wrong size: %d\n", GetMonitorInfoW(m, (MONITORINFO *)&mi));
  SetLastError(0); mi.cbSize = 40; ok = GetMonitorInfoW((HMONITOR)0x7777, (MONITORINFO *)&mi); printf("of no monitor: %d, error %lu\n", ok, GetLastError());
  DEVMODEW dm; memset(&dm, 0, sizeof dm); dm.dmSize = sizeof dm; ok = EnumDisplaySettingsW(0, ENUM_CURRENT_SETTINGS, &dm);
  printf("EnumDisplaySettingsW, the current one %d: %lux%lu, %lu bits\n", ok, dm.dmPelsWidth, dm.dmPelsHeight, dm.dmBitsPerPel);
  printf("one past the last: %d\n", EnumDisplaySettingsW(0, 100000, &dm));
  // the keyboard's layout
  static const UINT keys[] = {'A', '1', VK_RETURN, VK_ESCAPE, VK_SHIFT, VK_LCONTROL, VK_RCONTROL, VK_LEFT, VK_OEM_COMMA, 0x07};
  printf("MapVirtualKeyW, to scan codes:"); for (int i = 0; i < 10; i++) printf(" %x", MapVirtualKeyW(keys[i], MAPVK_VK_TO_VSC));
  printf("; extended:"); for (int i = 0; i < 10; i++) printf(" %x", MapVirtualKeyW(keys[i], MAPVK_VK_TO_VSC_EX));
  printf("; to characters:"); for (int i = 0; i < 10; i++) printf(" %x", MapVirtualKeyW(keys[i], MAPVK_VK_TO_CHAR)); printf("\n");
  static const UINT scans[] = {0x1E, 0x39, 0x2A, 0x36, 0x1D, 0x38, 0x4B, 0x53};
  printf("from scan codes:"); for (int i = 0; i < 8; i++) printf(" %x/%x", MapVirtualKeyW(scans[i], MAPVK_VSC_TO_VK), MapVirtualKeyW(scans[i], MAPVK_VSC_TO_VK_EX)); printf("\n");
  BYTE ks[256] = {0}; WCHAR ch[4] = {0}; int n = ToUnicode('A', 0x1E, ks, ch, 4, 0); printf("ToUnicode: a %d '%c'", n, ch[0]);
  ks[VK_SHIFT] = 0x80; n = ToUnicode('A', 0x1E, ks, ch, 4, 0); printf(", with shift %d '%c'", n, ch[0]);
  n = ToUnicode('1', 2, ks, ch, 4, 0); printf(", 1 with shift %d '%c'", n, ch[0]);
  ks[VK_SHIFT] = 0; ks[VK_CAPITAL] = 1; n = ToUnicode('A', 0x1E, ks, ch, 4, 0); printf(", with caps lock %d '%c'", n, ch[0]);
  n = ToUnicode(VK_F1, 0x3B, ks, ch, 4, 0); printf(", F1 %d\n", n);
  ok = GetKeyboardState(ks); n = 0; for (int i = 0; i < 256; i++) n += ks[i] >> 7; printf("GetKeyboardState %d: %d keys down\n", ok, n);
  // rectangles
  RECT a = {0, 0, 10, 10}, b = {5, 6, 20, 20}, c = {10, 0, 20, 10}, r; POINT in = {9, 9}, out = {10, 9};
  printf("PtInRect: %d %d", PtInRect(&a, in), PtInRect(&a, out)); ok = IntersectRect(&r, &a, &b); printf("; IntersectRect %d: %ld,%ld to %ld,%ld", ok, r.left, r.top, r.right, r.bottom);
  ok = IntersectRect(&r, &a, &c); printf("; of two that touch %d: %ld,%ld to %ld,%ld\n", ok, r.left, r.top, r.right, r.bottom);
  // the screen's pixels, asked as SDL asks: a bitmap of its format, its header, then its masks; and its bits
  HDC dc = GetDC(0); HBITMAP bm = CreateCompatibleBitmap(dc, 1, 1); struct { BITMAPINFOHEADER h; DWORD masks[256]; } bi; memset(&bi, 0, sizeof bi); bi.h.biSize = sizeof bi.h;
  ok = GetDIBits(dc, bm, 0, 1, 0, (BITMAPINFO *)&bi, DIB_RGB_COLORS); printf("GetDIBits of the screen's format %d: %ldx%ld, %u bits, compression %lu", ok != 0, bi.h.biWidth, bi.h.biHeight, bi.h.biBitCount, bi.h.biCompression);
  ok = GetDIBits(dc, bm, 0, 1, 0, (BITMAPINFO *)&bi, DIB_RGB_COLORS); printf("; its masks %d: %lx %lx %lx\n", ok != 0, bi.masks[0], bi.masks[1], bi.masks[2]);
  DWORD px[6] = {1, 2, 3, 4, 5, 6}, got[6] = {0}; HBITMAP six = CreateBitmap(2, 3, 1, 32, px); memset(&bi, 0, sizeof bi); bi.h.biSize = sizeof bi.h; bi.h.biWidth = 2; bi.h.biHeight = -3; bi.h.biPlanes = 1; bi.h.biBitCount = 32;
  ok = GetDIBits(dc, six, 0, 3, got, (BITMAPINFO *)&bi, DIB_RGB_COLORS); printf("GetDIBits, 2x3, the top row first %d: %lu %lu %lu %lu %lu %lu", ok, got[0], got[1], got[2], got[3], got[4], got[5]);
  bi.h.biHeight = 3; ok = GetDIBits(dc, six, 0, 3, got, (BITMAPINFO *)&bi, DIB_RGB_COLORS); printf("; the bottom row first %d: %lu %lu %lu %lu %lu %lu\n", ok, got[0], got[1], got[2], got[3], got[4], got[5]);
  DeleteObject(bm); DeleteObject(six); ReleaseDC(0, dc);
  texts(w); crt();
  // messages to a thread, and the wait for them
  MSG msg; while (PeekMessageW(&msg, 0, 0, 0, PM_REMOVE)) {}
  HANDLE ev = CreateEventW(0, TRUE, FALSE, 0); printf("MsgWaitForMultipleObjects: nothing 0x%lx", MsgWaitForMultipleObjects(1, &ev, FALSE, 20, QS_ALLINPUT));
  printf("; PostThreadMessageW %d", PostThreadMessageW(GetCurrentThreadId(), WM_APP + 1, 2, 3)); printf(", a message waits 0x%lx", MsgWaitForMultipleObjects(1, &ev, FALSE, 1000, QS_ALLINPUT));
  ok = PeekMessageW(&msg, 0, 0, 0, PM_REMOVE); printf(", it is %x %u %ld, window %d", msg.message - WM_APP, (unsigned)msg.wParam, (long)msg.lParam, msg.hwnd != 0); SetEvent(ev); printf("; the event 0x%lx\n", MsgWaitForMultipleObjects(1, &ev, FALSE, 1000, QS_ALLINPUT));
  SetLastError(0); ok = PostThreadMessageW(0x7FFFFFF0, WM_APP, 0, 0); printf("PostThreadMessageW to no thread: %d, error %lu\n", ok, GetLastError());
  two_threads();
  // devices: a notice asked for and given up; none of HID's; a file is none
  DEV_BROADCAST_DEVICEINTERFACE_W f; memset(&f, 0, sizeof f); f.dbcc_size = sizeof f; f.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
  HDEVNOTIFY dn = RegisterDeviceNotificationW(w, &f, DEVICE_NOTIFY_WINDOW_HANDLE | DEVICE_NOTIFY_ALL_INTERFACE_CLASSES); printf("RegisterDeviceNotificationW: a handle %d", dn != 0); printf(", given up %d\n", UnregisterDeviceNotification(dn));
  GUID hid; HidD_GetHidGuid(&hid); printf("HidD_GetHidGuid: %08lx-%04x-%04x\n", hid.Data1, hid.Data2, hid.Data3);
  HIDD_ATTRIBUTES ha; ha.Size = sizeof ha; ok = HidD_GetAttributes((HANDLE)(LONG_PTR)-1, &ha); printf("HidD_GetAttributes of no device: %d\n", ok);
  GUID none = {0x12345678, 1, 2, {3}}; HDEVINFO di = SetupDiGetClassDevsA(&none, 0, 0, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE); SP_DEVINFO_DATA dd; dd.cbSize = sizeof dd; SetLastError(0);
  ok = SetupDiEnumDeviceInfo(di, 0, &dd); printf("SetupDiGetClassDevsA of a class nothing has: a list %d; its first device %d, error %lu", di != INVALID_HANDLE_VALUE, ok, GetLastError()); printf("; destroyed %d\n", SetupDiDestroyDeviceInfoList(di));
  HMODULE xi = LoadLibraryW(L"XInput1_3.dll"); DWORD (WINAPI *get)(DWORD, void *) = (void *)GetProcAddress(xi, "XInputGetState"), (WINAPI *get2)(DWORD, void *) = (void *)GetProcAddress(xi, (char *)2), (WINAPI *caps)(DWORD, DWORD, void *) = (void *)GetProcAddress(xi, "XInputGetCapabilities");
  BYTE st[32]; printf("XInput 1.3, no pad: by name and by number 2 the same %d, state %lu, of pad 4 %lu, capabilities %lu\n", get && get == get2, get(0, st), get(4, st), caps(0, 0, st));
  HRESULT hr = CoInitialize(0); IDirectInput8W *d8 = 0; hr = CoCreateInstance(&CLSID_DirectInput8, 0, CLSCTX_INPROC_SERVER, &IID_IDirectInput8W, (void **)&d8); printf("DirectInput 8 through COM: 0x%08lx", hr);
  if (d8) { hr = IDirectInput8_Initialize(d8, GetModuleHandleW(0), DIRECTINPUT_VERSION); printf(", Initialize 0x%08lx", hr);
    int n = 0; hr = IDirectInput8_EnumDevices(d8, DI8DEVCLASS_ALL, count_device, &n, DIEDFL_FORCEFEEDBACK | DIEDFL_ATTACHEDONLY); printf(", with force feedback 0x%08lx, %d", hr, n); printf(", Release %lu", IDirectInput8_Release(d8)); } printf("\n");
  // the rest
  WCHAR me[MAX_PATH]; GetModuleFileNameW(0, me, MAX_PATH); HANDLE h = CreateFileW(me, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0); DWORD got_bytes = 0; ok = DeviceIoControl(h, 0x000B0193, 0, 0, st, sizeof st, &got_bytes, 0); printf("DeviceIoControl on a file: %d\n", ok); CloseHandle(h);
  HANDLE tok = 0; ok = OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok); DWORD len = 0; BOOL small = GetUserProfileDirectoryW(tok, 0, &len); printf("OpenProcessToken %d; GetUserProfileDirectoryW without room %d, a length %d", ok, small, len > 3);
  WCHAR prof[MAX_PATH]; len = MAX_PATH; ok = GetUserProfileDirectoryW(tok, prof, &len); printf(", with it %d, on drive %c:, its length %d\n", ok, prof[0], len == wcslen(prof) + 1);
  printf("IsClipboardFormatAvailable (a format nobody has): %d; GetWindowTextLengthW %d\n", IsClipboardFormatAvailable(0xC777), GetWindowTextLengthW(w));
  EXECUTION_STATE was = SetThreadExecutionState(ES_CONTINUOUS | ES_DISPLAY_REQUIRED); printf("SetThreadExecutionState: %d, then 0x%lx\n", was != 0, SetThreadExecutionState(ES_CONTINUOUS));
  return 0;
}
