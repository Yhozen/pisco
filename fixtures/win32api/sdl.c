// SPDX-License-Identifier: GPL-2.0-or-later
// The Windows functions SDL 2's start and POSTAL's (docs/postal.md) needed and the 32-bit runtime lacked: the display's
// modes in UTF-16, what a class was registered with, keys as characters, bitmaps and icons, a text measured, and
// Winsock 1's blocking hook. What it prints is what it prints under Wine (expected-sdl.txt:
// tools/oracle-wine/oracle.sh run fixtures out/win32api/sdl.exe | tr -d '\r').
#include <winsock.h>
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) { return DefWindowProcA(w, m, a, b); }
static void key(const char *what, UINT vk, int shift, int ctrl, int caps, UINT scan) {
  BYTE ks[256] = {0}; WCHAR to[8] = {0}; if (shift) ks[VK_SHIFT] = 0x80; if (ctrl) ks[VK_CONTROL] = 0x80; if (caps) ks[VK_CAPITAL] = 1;
  int n = ToUnicode(vk, scan, ks, to, 8, 0); printf("ToUnicode %s: %d 0x%x\n", what, n, n > 0 ? to[0] : 0);
}
int main(void) {
  DEVMODEW d = {.dmSize = sizeof d}; int got = EnumDisplaySettingsW(0, ENUM_CURRENT_SETTINGS, &d);
  printf("EnumDisplaySettingsW, now: %d, %lux%lu, %lu bits, the screen's %d; mode 100000: %d\n", got, d.dmPelsWidth, d.dmPelsHeight, d.dmBitsPerPel, (int)d.dmPelsWidth == GetSystemMetrics(SM_CXSCREEN), EnumDisplaySettingsW(0, 100000, &d));
  EnumDisplaySettingsW(0, ENUM_CURRENT_SETTINGS, &d); int w0 = GetSystemMetrics(SM_CXSCREEN); d.dmPelsWidth = 640; d.dmPelsHeight = 480; d.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT;
  long asked = ChangeDisplaySettingsExW(0, &d, 0, CDS_TEST, 0); printf("ChangeDisplaySettingsExW, 640x480, only asked: %ld, the screen as it was: %d\n", asked, GetSystemMetrics(SM_CXSCREEN) == w0);
  HINSTANCE me = GetModuleHandleA(0); WNDCLASSA k = {.style = CS_OWNDC, .lpfnWndProc = proc, .cbWndExtra = 8, .hInstance = me, .lpszClassName = "a class"}; WNDCLASSW w; RegisterClassA(&k);
  int gw = GetClassInfoW(me, L"a class", &w) != 0; SetLastError(0); int none = GetClassInfoW(me, L"no class", &w);
  printf("GetClassInfoW: %d style %u, extra %d; of none: %d error %lu\n", gw, w.style, w.cbWndExtra, none, GetLastError());
  HWND win = CreateWindowExA(0, "a class", "six ch", 0, 0, 0, 64, 64, 0, 0, me, 0); printf("GetWindowTextLengthW: %d\n", GetWindowTextLengthW(win));
  TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, win, 0}; int on = TrackMouseEvent(&t); t.cbSize = 4; SetLastError(0); int bad = TrackMouseEvent(&t); printf("TrackMouseEvent: %d; of another size: %d error %lu\n", on, bad, GetLastError());
  printf("GetDoubleClickTime %u\n", GetDoubleClickTime());
  printf("MapVirtualKeyW: A 0x%x, back 0x%x, its character 0x%x, Return 0x%x\n", MapVirtualKeyW('A', 0), MapVirtualKeyW(0x1E, 1), MapVirtualKeyW('A', 2), MapVirtualKeyW(VK_RETURN, 0));
  key("a", 'A', 0, 0, 0, 0x1E); key("A", 'A', 1, 0, 0, 0x1E); key("a, Caps Lock", 'A', 0, 0, 1, 0x1E); key("A, Caps Lock", 'A', 1, 0, 1, 0x1E); key("1, Shift", '1', 1, 0, 0, 2); key("1, Caps Lock", '1', 0, 0, 1, 2);
  key("Ctrl A", 'A', 0, 1, 0, 0x1E); key("Return", VK_RETURN, 0, 0, 0, 0x1C); key("F1", VK_F1, 0, 0, 0, 0x3B); key("a, going up", 'A', 0, 0, 0, 0x801E);
  BYTE ks[256]; memset(ks, 0xEE, sizeof ks); int gk = GetKeyboardState(ks), down = 0; for (int i = 0; i < 256; i++) down += (ks[i] & 0x80) != 0; printf("GetKeyboardState: %d, %d keys down\n", gk, down);
  RECT r0 = {1, 1, 1, 5}, r1 = {1, 1, 2, 2}, r2 = {5, 5, 2, 2}; printf("IsRectEmpty: %d %d %d\n", IsRectEmpty(&r0), IsRectEmpty(&r1), IsRectEmpty(&r2));
  WCHAR cat[16] = L"ab"; printf("lstrcatW: %d, %d characters\n", lstrcatW(cat, L"cde") == cat && !lstrcmpW(cat, L"abcde"), lstrlenW(cat));

  HDC dc = GetDC(0), mem = CreateCompatibleDC(dc); HBITMAP bm = CreateCompatibleBitmap(dc, 5, 3); BITMAP b = {0}; int n = GetObjectA(bm, sizeof b, &b);
  printf("CreateCompatibleBitmap: %d, %ldx%ld, %d planes, %d bits, %ld bytes a row\n", n, b.bmWidth, b.bmHeight, b.bmPlanes, b.bmBitsPixel, b.bmWidthBytes);
  struct { BITMAPINFOHEADER h; DWORD masks[4]; } bi = {.h.biSize = sizeof bi.h}; int first = GetDIBits(dc, bm, 0, 1, 0, (BITMAPINFO *)&bi, DIB_RGB_COLORS);
  printf("GetDIBits, the format: %d, %ldx%ld, %d bits, compression %lu", first, bi.h.biWidth, bi.h.biHeight, bi.h.biBitCount, bi.h.biCompression);
  int second = GetDIBits(dc, bm, 0, 1, 0, (BITMAPINFO *)&bi, DIB_RGB_COLORS); printf("; again: %d, masks %lx %lx %lx\n", second, bi.masks[0], bi.masks[1], bi.masks[2]);
  HBITMAP mask = CreateBitmap(16, 16, 1, 1, 0), one = CreateBitmap(5, 2, 1, 1, "\x80\x00\x08\x00"); n = GetObjectA(one, sizeof b, &b); printf("CreateBitmap: %d, %ldx%ld, %d bit, %ld bytes a row\n", mask != 0, b.bmWidth, b.bmHeight, b.bmBitsPixel, b.bmWidthBytes);
  DIBSECTION ds; int whole = GetObjectA(one, sizeof ds, &ds); printf("GetObject, a DIB section's size asked of it: %d, its bits told %d\n", whole, ds.dsBm.bmBits != 0);
  // a bitmap like the DIB section a DC holds is one too, of the same format; and the one a new DC holds
  struct { BITMAPINFOHEADER h; DWORD masks[3]; } b565 = {{sizeof b565.h, 4, 2, 1, 16, BI_BITFIELDS}, {0xF800, 0x7E0, 0x1F}}; void *px = 0;
  HDC dib = CreateCompatibleDC(dc); HGDIOBJ held = SelectObject(dib, CreateDIBSection(dc, (BITMAPINFO *)&b565, DIB_RGB_COLORS, &px, 0, 0)); int size = GetObjectA(CreateCompatibleBitmap(dib, 3, 2), sizeof ds, &ds);
  printf("CreateCompatibleBitmap, like a DIB section: %d, %d bits, compression %lu, masks %lx %lx %lx, its bits told %d\n", size, ds.dsBm.bmBitsPixel, ds.dsBmih.biCompression, ds.dsBitfields[0], ds.dsBitfields[1], ds.dsBitfields[2], ds.dsBm.bmBits != 0);
  size = GetObjectA(held, sizeof ds, &ds); printf("a new DC's bitmap: %d, %ldx%ld, %d bit, %ld bytes a row, its bits told %d\n", size, ds.dsBm.bmWidth, ds.dsBm.bmHeight, ds.dsBm.bmBitsPixel, ds.dsBm.bmWidthBytes, ds.dsBm.bmBits != 0);
  ICONINFO ii = {TRUE, 0, 0, mask, mask}; HICON icon = CreateIconIndirect(&ii); int destroyed = DestroyIcon(icon); printf("CreateIconIndirect: %d, DestroyIcon %d; LoadImageW, the arrow: %d\n", icon != 0, destroyed, LoadImageW(0, MAKEINTRESOURCEW(32512), IMAGE_CURSOR, 0, 0, LR_SHARED) != 0);
  // a text's rectangle against its measured lines
  RECT rt = {10, 20, 0, 0}; SIZE s1, s2; TEXTMETRICA tm; GetTextMetricsA(mem, &tm); GetTextExtentPoint32A(mem, "a longer line", 13, &s1); GetTextExtentPoint32A(mem, "short", 5, &s2);
  SIZE s3 = {0}; int wide = GetTextExtentPoint32W(mem, L"a longer line", 13, &s3); printf("GetTextExtentPoint32W: %d, as the other form measures it %d, a line high %d\n", wide, s3.cx == s1.cx && s3.cy == s1.cy, s3.cy == tm.tmHeight);
  printf("GetTextExtentPoint32A, -1 characters: %d\n", GetTextExtentPoint32A(mem, "short", -1, &s3));
  int high = DrawTextW(mem, L"a longer line\r\nshort", -1, &rt, DT_CALCRECT); printf("DrawTextW, DT_CALCRECT: two lines high %d, as wide as the longer %d, from %ld,%ld to its foot %d\n", high == 2 * tm.tmHeight, rt.right - rt.left == s1.cx && s1.cx > s2.cx, rt.left, rt.top, rt.bottom == rt.top + high);

  // (against asctime, so that the computer's zone does not matter)
  __time64_t when = 1000000000, before = -1; char made[32]; strcpy(made, asctime(_localtime64(&when))); const char *told = _ctime64(&when); int alike = told && !strcmp(told, made);
  printf("_ctime64: asctime of the local time %d; of a time before 1970 %d\n", alike, _ctime64(&before) != 0);

  WSADATA wsa; int up = WSAStartup(MAKEWORD(1, 1), &wsa); FARPROC was = WSASetBlockingHook((FARPROC)proc), mine = WSASetBlockingHook((FARPROC)DefWindowProcA);
  printf("WSASetBlockingHook: %d, version %x, one was there %d, then ours %d; WSAUnhookBlockingHook %d\n", up, wsa.wVersion, was != 0, mine == (FARPROC)proc, WSAUnhookBlockingHook());
}
