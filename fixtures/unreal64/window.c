// SPDX-License-Identifier: GPL-2.0-or-later
// user32, gdi32, dwmapi, imm32, uxtheme, shell32, shlwapi and UI Automation: what the first window asks
#include "unreal64.h"
#include <shellapi.h>
#include <shlwapi.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <imm.h>
#include <objbase.h>
BOOL WINAPI UiaClientsAreListening(void);
static int enables, clips; static LPARAM enable_last;
static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) { if (m == WM_ENABLE) { enables++; enable_last = w; } if (m == WM_CLIPBOARDUPDATE) clips++; return DefWindowProcW(h, m, w, l); }
static LRESULT CALLBACK hook(int n, WPARAM w, LPARAM l) { return CallNextHookEx(0, n, w, l); }
static BOOL CALLBACK each(HWND h, LPARAM p) { if (h == *(HWND *)p) *(HWND *)p = 0; return TRUE; }
static const char *rect(const RECT *r) { static char b[2][64]; static int k; k ^= 1; wsprintfA(b[k], "%d,%d,%d,%d", r->left, r->top, r->right, r->bottom); return b[k]; }
static DWORD at(DWORD *px, int w, int x, int y) { return px[y * w + x] & 0xFFFFFF; }
void part_window(void) {
  WNDCLASSEXW wc = {sizeof wc}; wc.lpfnWndProc = proc; wc.hInstance = GetModuleHandleW(0); wc.lpszClassName = L"unreal64"; RegisterClassExW(&wc); DWORD e; BOOL ok;
  DisableProcessWindowsGhosting();
  HWND h = CreateWindowExW(0, L"unreal64", L"A title", WS_POPUP | WS_VISIBLE, 100, 50, 640, 480, 0, 0, wc.hInstance, 0); line("a window: %d", h != 0); SetWindowPos(h, 0, 100, 50, 640, 480, SWP_NOZORDER);
  HWND child = CreateWindowExW(0, L"unreal64", L"", WS_CHILD, 0, 0, 10, 10, h, 0, wc.hInstance, 0);
  { wchar_t t[32]; line("GetWindowTextW: %d", GetWindowTextW(h, t, 32)); line("which is %s, %d characters", narrow(t), GetWindowTextLengthW(h)); line("cut: %d %s", GetWindowTextW(h, t, 4), narrow(t)); }
  { WINDOWINFO i = {sizeof i}; line("GetWindowInfo: %d, %s, client %s", GetWindowInfo(h, &i), rect(&i.rcWindow), rect(&i.rcClient)); line("its style: popup %d, visible %d, borders %u %u", (i.dwStyle & WS_POPUP) != 0, (i.dwStyle & WS_VISIBLE) != 0, i.cxWindowBorders, i.cyWindowBorders);
    WINDOWPLACEMENT p = {sizeof p}; line("GetWindowPlacement: %d, show %u, %s", GetWindowPlacement(h, &p), p.showCmd, rect(&p.rcNormalPosition)); SetLastError(0); ok = GetWindowInfo((HWND)0x1234, &i); e = GetLastError(); line("of no window: %d, error %lu", ok, e); }
  line("GetParent: the child's %d, the popup's %d; IsChild %d %d", GetParent(child) == h, GetParent(h) != 0, IsChild(h, child), IsChild(child, h));
  line("EnableWindow(FALSE): %d, told %d, enabled %d", EnableWindow(h, FALSE), enables, IsWindowEnabled(h)); line("EnableWindow(TRUE): %d, now told %d", EnableWindow(h, TRUE), enables); line("told %d times, enabled %d, %d", enables, (int)enable_last, IsWindowEnabled(h));
  { POINT p = {5, 6}; MapWindowPoints(h, 0, &p, 1); line("MapWindowPoints: %ld,%ld", p.x, p.y); POINT in = {110, 60}, off = {1, 1}; line("WindowFromPoint: %d %d", WindowFromPoint(in) == h, WindowFromPoint(off) == h); HWND w = h; EnumWindows(each, (LPARAM)&w); line("EnumWindows finds it: %d", w == 0); }
  { DWORD a = 9; line("GetWindowDisplayAffinity: %d, %lu; SetWindowDisplayAffinity(WDA_NONE): %d", GetWindowDisplayAffinity(h, &a), a, SetWindowDisplayAffinity(h, WDA_NONE)); }
  { PAINTSTRUCT p; HDC d = BeginPaint(h, &p); line("BeginPaint: %d, %s", d && d == p.hdc, rect(&p.rcPaint)); line("EndPaint: %d, InvalidateRect: %d", EndPaint(h, &p), InvalidateRect(h, 0, 1)); }
  { HRGN r = CreateRectRgn(0, 0, 640, 480); line("SetWindowRgn: %d; the region is the system's: %d", SetWindowRgn(h, r, 1), DeleteObject(r)); line("AddClipboardFormatListener: %d", AddClipboardFormatListener(h)); line("RegisterTouchWindow: %d", RegisterTouchWindow(h, 0)); }
  // the clipboard
  { SetLastError(0); HANDLE none = GetClipboardData(CF_UNICODETEXT); e = GetLastError(); line("the clipboard not open: %d, error %lu", none != 0, e); line("OpenClipboard: %d, EmptyClipboard: %d", OpenClipboard(h), EmptyClipboard()); HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, 12); copy(GlobalLock(g), L"text!"); GlobalUnlock(g);
    line("SetClipboardData: %d, CloseClipboard: %d", SetClipboardData(CF_UNICODETEXT, g) == g, CloseClipboard()); MSG m; while (PeekMessageW(&m, 0, 0, 0, PM_REMOVE)) DispatchMessageW(&m); line("the listener was told: %d", clips);
    OpenClipboard(h); g = GetClipboardData(CF_UNICODETEXT); line("GetClipboardData: %s", narrow(GlobalLock(g))); GlobalUnlock(g); line("another format: %d", GetClipboardData(CF_HDROP) != 0); CloseClipboard(); }
  // input
  { HHOOK k = SetWindowsHookExW(WH_KEYBOARD, hook, 0, GetCurrentThreadId()); line("SetWindowsHookExW: %d, UnhookWindowsHookEx: %d", k != 0, UnhookWindowsHookEx(k)); SetLastError(0); k = SetWindowsHookExW(99, hook, 0, 0); e = GetLastError(); line("of no kind: %d, error %lu", k != 0, e);
    HKL l[4] = {0}; line("GetKeyboardLayoutList: %d", GetKeyboardLayoutList(4, l)); line("which is 0x%p, the thread's %d", l[0], l[0] == GetKeyboardLayout(0)); line("GetMessageExtraInfo: %d", (int)GetMessageExtraInfo()); TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0}; line("TrackMouseEvent: %d", TrackMouseEvent(&t)); }
  { ICONINFO i = {TRUE}; HDC s = GetDC(0); i.hbmMask = CreateBitmap(16, 16, 1, 1, 0); i.hbmColor = CreateCompatibleBitmap(s, 16, 16); HICON c = CreateIconIndirect(&i); line("CreateIconIndirect: %d", c != 0); ReleaseDC(0, s); DeleteObject(i.hbmMask); DeleteObject(i.hbmColor); SetLastError(0); HCURSOR u = LoadCursorFromFileW(L"C:\\none.cur"); e = GetLastError(); line("LoadCursorFromFileW of no file: %d, error %lu", u != 0, e); }
  { HWINSTA s = GetProcessWindowStation(); wchar_t n[32] = {0}; USEROBJECTFLAGS f = {0}; DWORD need = 0; line("GetUserObjectInformationW: %d", GetUserObjectInformationW(s, UOI_NAME, n, sizeof n, &need)); line("which is %s, %lu bytes", narrow(n), need); GetUserObjectInformationW(s, UOI_FLAGS, &f, sizeof f, 0); line("visible: %d", (f.dwFlags & WSF_VISIBLE) != 0); }
  { DISPLAY_DEVICEA a = {sizeof a}, m = {sizeof m}; line("EnumDisplayDevicesA: %d", EnumDisplayDevicesA(0, 0, &a, 0)); line("%s, primary %d", a.DeviceName, (a.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) != 0); line("its monitor: %d, a second display: %d", EnumDisplayDevicesA(a.DeviceName, 0, &m, 0), EnumDisplayDevicesA(0, 1, &a, 0)); }
  // GDI: pixels
  { HDC s = GetDC(h), d = CreateCompatibleDC(s); BITMAPINFO bi = {0}; bi.bmiHeader.biSize = 40; bi.bmiHeader.biWidth = 8; bi.bmiHeader.biHeight = -8; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; DWORD *px = 0;
    HBITMAP b = CreateDIBSection(d, &bi, DIB_RGB_COLORS, (void **)&px, 0, 0); line("CreateDIBSection: %d, its pixels %d", b != 0, px != 0); BITMAP o; line("GetObjectW: %d", GetObjectW(b, sizeof o, &o)); line("%ldx%ld, %ld bytes a row, %d bits, the same pixels %d", o.bmWidth, o.bmHeight, o.bmWidthBytes, o.bmBitsPixel, o.bmBits == px);
    HGDIOBJ old = SelectObject(d, b); line("SelectObject gives the one before: %d", old != 0 && old != b); HBRUSH red = CreateSolidBrush(RGB(255, 0, 0)), blue = CreateSolidBrush(RGB(0, 0, 255)); RECT all = {0, 0, 8, 8}; line("FillRect: %d", FillRect(d, &all, red)); line("red: %06lX %06lX", at(px, 8, 0, 0), at(px, 8, 7, 7));
    SelectObject(d, blue); HPEN p = CreatePen(PS_SOLID, 1, RGB(0, 255, 0)); SelectObject(d, p); line("Rectangle: %d", Rectangle(d, 1, 1, 6, 6)); line("around %06lX %06lX, inside %06lX, outside %06lX", at(px, 8, 1, 1), at(px, 8, 5, 5), at(px, 8, 3, 3), at(px, 8, 6, 6)); MoveToEx(d, 0, 7, 0); LineTo(d, 4, 7); line("LineTo: %06lX %06lX %06lX", at(px, 8, 0, 7), at(px, 8, 3, 7), at(px, 8, 4, 7));
    HDC q = CreateCompatibleDC(s); HBITMAP c = CreateCompatibleBitmap(s, 4, 4); HGDIOBJ qold = SelectObject(q, c); line("BitBlt: %d", BitBlt(q, 0, 0, 4, 4, d, 1, 1, SRCCOPY)); line("back: %d", BitBlt(d, 4, 4, 4, 4, q, 0, 0, SRCCOPY)); line("%06lX %06lX", at(px, 8, 4, 4), at(px, 8, 5, 5));
    DWORD row[8] = {0}; line("GetDIBits: %d", GetDIBits(d, b, 0, 1, row, &bi, DIB_RGB_COLORS)); line("the top row: %06lX", row[0] & 0xFFFFFF); px[7] = 0x80112233; GetDIBits(d, b, 0, 1, row, &bi, DIB_RGB_COLORS); line("with the fourth byte: %08lX", row[7]); { HBITMAP one = CreateBitmap(10, 2, 1, 1, 0); BITMAP m; GetObjectW(one, sizeof m, &m); line("a row of 10 points of one bit: %ld bytes", m.bmWidthBytes); DeleteObject(one); } line("SetTextColor: %06lX, then %06lX", SetTextColor(d, RGB(1, 2, 3)), SetTextColor(d, 0)); line("SetBkMode: %d, SetBkColor: %06lX, SetTextAlign: %u", SetBkMode(d, TRANSPARENT), SetBkColor(d, 0), SetTextAlign(d, TA_CENTER));
    LOGFONTW lf = {0}; lf.lfHeight = -20; lf.lfWeight = 700; copy(lf.lfFaceName, L"Some Font"); HFONT f = CreateFontIndirectW(&lf); LOGFONTW back; line("CreateFontIndirectW and GetObjectW: %d %d", GetObjectW(f, sizeof back, &back), same(&lf, &back, sizeof lf)); SelectObject(d, f); SIZE z = {7, 7}; line("text has no font here: %d %d, %ld wide", TextOutW(d, 0, 0, L"x", 1), GetTextExtentPoint32W(d, L"x", 1, &z), z.cx); SelectObject(d, old); SelectObject(q, qold);
    line("DeleteObject: %d %d %d %d, DeleteDC: %d %d", DeleteObject(b), DeleteObject(c), DeleteObject(red), DeleteObject(blue), DeleteDC(d), DeleteDC(q)); line("deleted twice: %d, a stock one: %d", DeleteObject(c), DeleteObject(GetStockObject(BLACK_BRUSH))); DeleteObject(f); DeleteObject(p); ReleaseDC(h, s); }
  { HRGN a = CreateRectRgn(0, 0, 10, 10), b = CreateRectRgn(5, 5, 15, 15), r = CreateRectRgn(0, 0, 0, 0); line("CombineRgn: or %d", CombineRgn(r, a, b, RGN_OR)); line("in it: %d %d %d", PtInRegion(r, 2, 2), PtInRegion(r, 12, 12), PtInRegion(r, 12, 2)); line("and %d", CombineRgn(r, a, b, RGN_AND)); line("in it: %d %d", PtInRegion(r, 7, 7), PtInRegion(r, 2, 2)); line("less itself %d", CombineRgn(r, a, a, RGN_DIFF));
    HRGN o = CreateRoundRectRgn(0, 0, 100, 100, 40, 40); line("a round corner: %d %d %d", PtInRegion(o, 0, 0), PtInRegion(o, 50, 0), PtInRegion(o, 50, 50)); DeleteObject(a); DeleteObject(b); DeleteObject(r); DeleteObject(o); }
  { SetLastError(0); PIXELFORMATDESCRIPTOR p = {sizeof p, 1}; int n = ChoosePixelFormat(GetDC(h), &p); line("ChoosePixelFormat: %s", n ? "one of OpenGL's (a test's build has every library of the base)" : "none"); }
  // the window manager
  { BOOL on = 0; HRESULT r = DwmIsCompositionEnabled(&on); line("DwmIsCompositionEnabled: %ld %d", r, on); DWM_TIMING_INFO t = {sizeof t}; r = DwmGetCompositionTimingInfo(0, &t); LARGE_INTEGER f, now; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&now); LONGLONG us = t.qpcRefreshPeriod * 1000000 / f.QuadPart;
    line("DwmGetCompositionTimingInfo: 0x%08lX, %u/%u Hz, a period of %lld us, the last refresh was: %d", r, t.rateRefresh.uiNumerator, t.rateRefresh.uiDenominator, us, (LONGLONG)t.qpcVBlank <= now.QuadPart && now.QuadPart - (LONGLONG)t.qpcVBlank < f.QuadPart); t.cbSize = 8; line("another size: 0x%08lX", DwmGetCompositionTimingInfo(0, &t)); t.cbSize = sizeof t; line("of a window: 0x%08lX", DwmGetCompositionTimingInfo(h, &t));
    LONGLONG a = now.QuadPart; for (int i = 0; i < 6; i++) DwmFlush(); QueryPerformanceCounter(&now); a = (now.QuadPart - a) * 1000 / f.QuadPart; line("six DwmFlush take 80 ms or more: %d, less than 1000: %d", a >= 80, a < 1000);
    BOOL dark = 1; line("DwmSetWindowAttribute: 0x%08lX, of no window 0x%08lX", DwmSetWindowAttribute(h, 20, &dark, sizeof dark), DwmSetWindowAttribute((HWND)0x1234, 20, &dark, sizeof dark)); line("SetWindowTheme: 0x%08lX", SetWindowTheme(h, L"", L"")); }
  { wchar_t t[8]; line("ImmGetDescriptionW: %u, ImmGetIMEFileNameW: %u, ImmGetProperty: %lu", ImmGetDescriptionW(GetKeyboardLayout(0), t, 8), ImmGetIMEFileNameW(GetKeyboardLayout(0), t, 8), ImmGetProperty(GetKeyboardLayout(0), IGP_PROPERTY)); line("UiaClientsAreListening: %d", UiaClientsAreListening()); }
  { wchar_t f[260]; GetModuleFileNameW(0, f, 260); line("PathFileExistsW: %d, of none %d", PathFileExistsW(f), PathFileExistsW(L"C:\\none\\x")); line("ShellExecuteW fails: %d", (INT_PTR)ShellExecuteW(0, L"open", L"C:\\none\\x.txt", 0, 0, 1) <= 32); SHELLEXECUTEINFOW s = {sizeof s}; s.fMask = SEE_MASK_FLAG_NO_UI; s.lpFile = L"C:\\none\\x.txt"; SetLastError(0); ok = ShellExecuteExW(&s); e = GetLastError(); line("ShellExecuteExW: %d, error %lu", ok, e); }
  line("DestroyWindow: %d", DestroyWindow(h));
}
