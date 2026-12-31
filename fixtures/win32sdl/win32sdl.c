// SPDX-License-Identifier: GPL-2.0-or-later
// A 32-bit program that calls what SDL 2.0.4 and a 2013 game on it (Shadow Warrior Classic Redux,
// docs/shadow-warrior.md) ask of Windows before the first frame and the 32-bit runtime lacked: the display's modes and
// its one monitor in the wide forms, cursors and icons made from bits, the screen's pixel format as GetDIBits tells it,
// a window's class and title, the mouse's leaving, .ini files, a UUID as text, folders by CSIDL, descriptors and
// searches of the C runtime, and the maths functions Visual C++ 2015 calls with SSE2 registers. Then a window drawn
// into with OpenGL that changes its size: the buffers follow it at the next frame, the viewport does not. Last, a
// command line's words, which SDL's WinMain gives the program as its arguments.
// It prints one line per check. expected.txt is what each function is documented to answer, for the machine the
// runtime describes (a screen of 1024 x 768 at 60 Hz with 32 bits a pixel, one mouse, no IME, no MIDI device).
// Wine 11.22 empties the path of CSIDL 0x7F, a number no folder has, which Windows leaves as it was
// (.github/workflows/answers-windows.yml). Of a real folder that is missing Windows was not asked. The line of the named
// pipe itself is the runtime's own: Windows and Wine make the pipe. A window refuses a deleted region, as Windows 11 and Wine do.
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0600
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <mmsystem.h>
#include <rpc.h>
#include <imm.h>
#include <GL/gl.h>
#include <fcntl.h>
#include <io.h>
#include <share.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM wp, LPARAM lp) { return DefWindowProcW(w, m, wp, lp); }
static BOOL CALLBACK monitor(HMONITOR m, HDC dc, LPRECT r, LPARAM v) { (void)dc; printf("EnumDisplayMonitors: %s, %ld %ld %ld %ld, value %ld\n", m ? "a monitor" : "none", r->left, r->top, r->right, r->bottom, (long)v); return TRUE; }
static BOOL CALLBACK counted(HWND w, LPARAM v) { (void)w; ++*(int *)v; return TRUE; }
static BOOL CALLBACK first(HWND w, LPARAM v) { (void)w; ++*(int *)v; return FALSE; }

static void display(void) {
  DEVMODEW m; memset(&m, 0, sizeof m); m.dmSize = sizeof m; int n = 0;
  while (EnumDisplaySettingsW(L"\\\\.\\DISPLAY1", n, &m)) n++;
  printf("EnumDisplaySettingsW: %d modes, the last %lux%lu\n", n, m.dmPelsWidth, m.dmPelsHeight);
  EnumDisplaySettingsW(0, ENUM_CURRENT_SETTINGS, &m); printf("the current one: %lux%lu, %lu bits, %lu Hz, size %u\n", m.dmPelsWidth, m.dmPelsHeight, m.dmBitsPerPel, m.dmDisplayFrequency, m.dmSize);
  EnumDisplayMonitors(0, 0, monitor, 7);
  MONITORINFOEXA mi; memset(&mi, 0, sizeof mi); mi.cbSize = sizeof mi; HMONITOR h = MonitorFromWindow(0, MONITOR_DEFAULTTOPRIMARY);
  BOOL ok = GetMonitorInfoA(h, (MONITORINFO *)&mi); printf("GetMonitorInfoA: %d, %ld x %ld, flags %lu, %s\n", ok, mi.rcMonitor.right, mi.rcMonitor.bottom, mi.dwFlags, mi.szDevice);
  mi.cbSize = 11; printf("  with a wrong size: %d\n", GetMonitorInfoA(h, (MONITORINFO *)&mi));
  m.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT; m.dmPelsWidth = 640; m.dmPelsHeight = 480;
  LONG t = ChangeDisplaySettingsExW(0, &m, 0, CDS_TEST, 0); int w = GetSystemMetrics(SM_CXSCREEN);
  LONG s = ChangeDisplaySettingsExW(0, &m, 0, CDS_FULLSCREEN, 0); printf("ChangeDisplaySettingsExW to 640x480: asked %ld (%d wide), done %ld (%d wide)", t, w, s, GetSystemMetrics(SM_CXSCREEN));
  s = ChangeDisplaySettingsExW(0, 0, 0, 0, 0); printf(", back %ld (%d wide)\n", s, GetSystemMetrics(SM_CXSCREEN));
}
static void pictures(void) {
  // as SDL asks for the screen's pixel format
  struct { BITMAPINFOHEADER h; DWORD masks[4]; } bi; memset(&bi, 0, sizeof bi); bi.h.biSize = sizeof bi.h;
  HDC dc = CreateDCW(L"DISPLAY", 0, 0, 0); HBITMAP b = CreateCompatibleBitmap(dc, 1, 1);
  int r1 = GetDIBits(dc, b, 0, 1, 0, (BITMAPINFO *)&bi, DIB_RGB_COLORS), r2 = GetDIBits(dc, b, 0, 1, 0, (BITMAPINFO *)&bi, DIB_RGB_COLORS);
  printf("the screen's format: %d %d, %u bits, compression %lu, masks %06lx %06lx %06lx\n", r1 != 0, r2 != 0, bi.h.biBitCount, bi.h.biCompression, bi.masks[0], bi.masks[1], bi.masks[2]);
  DeleteObject(b); DeleteDC(dc);
  // pixels in and out: a bitmap of 3 x 2 whose rows count from the top, read back from the bottom
  DWORD in[6] = {1, 2, 3, 4, 5, 6}, out[6] = {0}; b = CreateBitmap(3, 2, 1, 32, in); dc = CreateCompatibleDC(0);
  memset(&bi, 0, sizeof bi); bi.h.biSize = sizeof bi.h; bi.h.biWidth = 3; bi.h.biHeight = 2; bi.h.biPlanes = 1; bi.h.biBitCount = 32;
  int rows = GetDIBits(dc, b, 0, 2, out, (BITMAPINFO *)&bi, DIB_RGB_COLORS); printf("GetDIBits: %d rows, %lu %lu %lu / %lu %lu %lu", rows, out[0], out[1], out[2], out[3], out[4], out[5]);
  bi.h.biHeight = -2; rows = GetDIBits(dc, b, 0, 2, out, (BITMAPINFO *)&bi, DIB_RGB_COLORS); printf("; from the top %lu %lu %lu / %lu %lu %lu\n", out[0], out[1], out[2], out[3], out[4], out[5]);
  // a cursor of the caller's own
  BITMAPV4HEADER v4; memset(&v4, 0, sizeof v4); v4.bV4Size = sizeof v4; v4.bV4Width = 8; v4.bV4Height = -8; v4.bV4Planes = 1; v4.bV4BitCount = 32; v4.bV4V4Compression = BI_BITFIELDS;
  v4.bV4RedMask = 0xFF0000; v4.bV4GreenMask = 0xFF00; v4.bV4BlueMask = 0xFF; v4.bV4AlphaMask = 0xFF000000; void *px = 0;
  HBITMAP colour = CreateDIBSection(dc, (BITMAPINFO *)&v4, DIB_RGB_COLORS, &px, 0, 0), mask = CreateBitmap(8, 8, 1, 1, 0); ICONINFO ii = {FALSE, 1, 1, mask, colour};
  HICON cur = CreateIconIndirect(&ii); ii.hbmMask = 0; HICON none = CreateIconIndirect(&ii); printf("CreateIconIndirect: %d, without a mask %d; DestroyIcon %d; pixels %d\n", cur != 0, none != 0, DestroyIcon(cur), px != 0);
  printf("LoadImageW: an icon %d, a cursor %d, a kind that is none %d\n", LoadImageW(0, (LPCWSTR)IDI_APPLICATION, IMAGE_ICON, 0, 0, LR_SHARED) != 0, LoadImageW(0, (LPCWSTR)IDC_ARROW, IMAGE_CURSOR, 0, 0, LR_SHARED) != 0, LoadImageW(0, (LPCWSTR)IDC_ARROW, 9, 0, 0, 0) != 0);
  DeleteDC(dc);
  // a window's shape, as SDL makes one of rectangles: what combining two leaves is none (1), a rectangle (2) or more (3)
  HRGN r = CreateRectRgn(0, 0, 0, 0), whole = CreateRectRgn(10, 10, 0, 0), hole = CreateRectRgn(4, 4, 6, 6), left = CreateRectRgn(0, 0, 4, 10), right = CreateRectRgn(4, 0, 10, 10), beyond = CreateRectRgn(20, 0, 30, 10);
  int k[9] = {CombineRgn(r, whole, hole, RGN_DIFF), CombineRgn(r, r, hole, RGN_OR), CombineRgn(r, whole, left, RGN_AND), CombineRgn(r, left, right, RGN_OR), CombineRgn(r, left, beyond, RGN_AND), CombineRgn(r, left, beyond, RGN_OR), CombineRgn(r, whole, left, RGN_XOR), CombineRgn(r, r, right, RGN_XOR), CombineRgn(r, beyond, 0, RGN_COPY)};
  printf("regions: a hole %d, filled %d, both %d, side by side %d, apart %d and %d, one of two %d, the same twice %d, a copy %d, of no region %d; DeleteObject %d\n", k[0], k[1], k[2], k[3], k[4], k[5], k[6], k[7], k[8], CombineRgn(r, 0, beyond, RGN_OR), DeleteObject(r) + DeleteObject(whole) + DeleteObject(hole) + DeleteObject(left) + DeleteObject(right) + DeleteObject(beyond));
}
static HWND window(void) {
  WNDCLASSW wc; memset(&wc, 0, sizeof wc); wc.style = CS_OWNDC; wc.lpfnWndProc = proc; wc.hInstance = GetModuleHandleW(0); wc.lpszClassName = L"SDL_app"; wc.cbWndExtra = 4;
  ATOM atom = RegisterClassW(&wc); memset(&wc, 0, sizeof wc);
  int ok = GetClassInfoW(GetModuleHandleW(0), L"SDL_app", &wc), no = GetClassInfoW(GetModuleHandleW(0), L"no such class", &wc); printf("GetClassInfoW: the atom %d, style 0x%x, extra %d, procedure %d; of none %d\n", ok != 0 && ok == atom, wc.style, wc.cbWndExtra, wc.lpfnWndProc == proc, no);
  WNDCLASSA wa; memset(&wa, 0, sizeof wa); ok = GetClassInfoA(GetModuleHandleW(0), "SDL_app", &wa); no = GetClassInfoA(GetModuleHandleW(0), "no such class", &wa); printf("GetClassInfoA: the atom %d, style 0x%x, extra %d, a procedure %d; of none %d\n", ok != 0 && ok == atom, wa.style, wa.cbWndExtra, wa.lpfnWndProc != 0, no);
  MSG g; BOOL sent = PostThreadMessageA(GetCurrentThreadId(), WM_APP + 1, 2, 3), there = PeekMessageA(&g, 0, WM_APP + 1, WM_APP + 1, PM_REMOVE), other = PostThreadMessageA(1, WM_APP, 0, 0); printf("PostThreadMessageA: %d, read %d (0x%x %u %ld, a window %d), to no thread %d\n", sent, there, g.message, (unsigned)g.wParam, (long)g.lParam, g.hwnd != 0, other);
  SetLastError(0); HANDLE pipe = CreateNamedPipeA("\\\\.\\pipe\\five5", PIPE_ACCESS_DUPLEX, 0, 1, 64, 64, 0, 0); DWORD why = GetLastError(); printf("CreateNamedPipeA: a handle, or INVALID_HANDLE_VALUE %d\n", pipe != 0); printf("the named pipe itself: made %d, error %lu\n", pipe != INVALID_HANDLE_VALUE, why); if (pipe != INVALID_HANDLE_VALUE) CloseHandle(pipe);
  HWND w = CreateWindowExW(0, L"SDL_app", L"five5", WS_POPUP | WS_VISIBLE, 0, 0, 320, 240, 0, 0, wc.hInstance, 0);
  // the window takes the region: more of them than there are handles (Windows gives a program 10,000)
  int taken = 0; for (int i = 0; i < 12000; i++) taken += SetWindowRgn(w, CreateRectRgn(0, 0, 320, 240), FALSE) != 0; printf("SetWindowRgn: %d taken, none %d", taken, SetWindowRgn(w, 0, FALSE)); HRGN gone = CreateRectRgn(0, 0, 1, 1); DeleteObject(gone); int late = SetWindowRgn(w, gone, FALSE);
  HRGN given = CreateRectRgn(0, 0, 320, 240); SetWindowRgn(w, given, FALSE); HBRUSH after = CreateSolidBrush(255); DeleteObject(given); LOGBRUSH lb; printf("; a brush made after one was taken, and that one deleted: %d\n", GetObjectA(after, sizeof lb, &lb) != 0); printf("a window given a deleted region: %d\n", late); DeleteObject(after);
  int all = 0, one = 0; BOOL a = EnumWindows(counted, (LPARAM)&all), b = EnumWindows(first, (LPARAM)&one); printf("GetWindowTextLengthW %d; EnumWindows %d (%d), stopped at the first %d (%d)\n", GetWindowTextLengthW(w), a, all, b, one);
  TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, w, 0}, bad = {sizeof bad, TME_LEAVE, (HWND)0x77, 0}; printf("TrackMouseEvent %d, of no window %d\n", TrackMouseEvent(&t), TrackMouseEvent(&bad));
  RECT e = {5, 5, 5, 9}, f = {0, 0, 1, 1}; printf("IsRectEmpty %d %d; the clipboard has text %d, its number the same twice %d; double click %u ms; extra information %ld\n", IsRectEmpty(&e), IsRectEmpty(&f), IsClipboardFormatAvailable(CF_UNICODETEXT), GetClipboardSequenceNumber() == GetClipboardSequenceNumber(), GetDoubleClickTime(), (long)GetMessageExtraInfo());
  printf("MapVirtualKeyW: W is scan code 0x%x, scan code 0x11 is 0x%x, its character %c; CharNextW %ls\n", MapVirtualKeyW('W', MAPVK_VK_TO_VSC), MapVirtualKeyW(0x11, MAPVK_VSC_TO_VK), MapVirtualKeyW('W', MAPVK_VK_TO_CHAR), CharNextW(L"xyz"));
  DragAcceptFiles(w, TRUE); DisableProcessWindowsGhosting();
  char ime[8] = "x"; printf("no IME: %u, %lu\n", ImmGetIMEFileNameA(GetKeyboardLayout(0), ime, 8), ImmGetCandidateListW(0, 0, 0, 0));
  UINT id = 0; HMIDISTRM ms = (HMIDISTRM)1; MMRESULT r = midiStreamOpen(&ms, &id, 1, 0, 0, CALLBACK_NULL); printf("no MIDI device: midiStreamOpen %u, stream %d\n", r, ms != 0);
  RAWINPUTDEVICELIST l[2]; UINT n = 0; GetRawInputDeviceList(0, &n, sizeof l[0]); UINT got = GetRawInputDeviceList(l, &n, sizeof l[0]); char name[200]; UINT size = sizeof name; UINT len = GetRawInputDeviceInfoA(l[0].hDevice, RIDI_DEVICENAME, name, &size);
  printf("raw input devices: %u, types %lu and %lu, a name of %d\n", got, l[0].dwType, l[1].dwType, len == strlen(name) + 1);
  return w;
}
static void files(void) {
  WritePrivateProfileStringW(L"one", L"key", L"a value", L"C:\\sdl\\test.ini"); WritePrivateProfileStringW(L"two", L"n", L"0x10", L"C:\\sdl\\test.ini"); WCHAR v[32];
  DWORD a = GetPrivateProfileStringW(L"ONE", L"Key", L"-", v, 32, L"C:\\sdl\\test.ini"); printf("an .ini file: \"%ls\" (%lu)", v, a);
  a = GetPrivateProfileStringW(L"one", L"other", L"none", v, 32, L"C:\\sdl\\test.ini"); printf(", \"%ls\" (%lu)", v, a); a = GetPrivateProfileStringW(0, 0, 0, v, 32, L"C:\\sdl\\test.ini"); printf(", sections %ls and %ls (%lu)\n", v, v + 4, a);
  int fd = -1; errno_t e = _sopen_s(&fd, "C:\\sdl\\bytes.bin", _O_CREAT | _O_TRUNC | _O_RDWR | _O_BINARY, _SH_DENYNO, _S_IREAD | _S_IWRITE); _write(fd, "0123456789", 10);
  long at = _lseek(fd, -3, SEEK_END); char c[4] = {0}; _read(fd, c, 3); printf("_sopen_s %d, _filelength %ld, _lseek %ld, then \"%s\", _lseek before the start %ld\n", e, _filelength(fd), at, c, _lseek(fd, -1, SEEK_SET)); _close(fd);
  e = _sopen_s(&fd, "C:\\sdl\\missing", _O_RDONLY, _SH_DENYNO, 0); printf("_sopen_s of a missing file: %d, descriptor %d\n", e, fd);
  struct _finddata64i32_t f; intptr_t h = _findfirst64i32("C:\\sdl\\*.*", &f); int n = 0, folders = 0; long total = 0;
  if (h != -1) do { if (f.attrib & _A_SUBDIR) folders++; else { n++; total += (long)f.size; } } while (!_findnext64i32(h, &f));
  printf("_findfirst64i32: %d files, %d folders, %d with a size", n, folders, total > 10); printf("; _findclose %d; of nothing %d\n", _findclose(h), (int)_findfirst64i32("C:\\sdl\\*.none", &f));
  char up[] = "Mixed 9z"; printf("_strupr %s; isprint %d %d %d\n", _strupr(up), isprint('a') != 0, isprint(' ') != 0, isprint(127) != 0);
  WCHAR p[MAX_PATH]; BOOL ok = SHGetSpecialFolderPathW(0, p, CSIDL_PERSONAL, TRUE); printf("SHGetSpecialFolderPathW: %d %ls\n", ok, p);
  char pa[MAX_PATH], same[MAX_PATH]; ok = SHGetSpecialFolderPathA(0, pa, CSIDL_PERSONAL, TRUE); WideCharToMultiByte(CP_ACP, 0, p, -1, same, MAX_PATH, 0, 0); printf("SHGetSpecialFolderPathA: %d, the same folder %d", ok, !lstrcmpA(pa, same));
  p[0] = L'x'; pa[0] = 'x'; ok = SHGetSpecialFolderPathW(0, p, 0x7F, FALSE); printf("; of no folder: W %d, the path as it was %d", ok, p[0] == L'x'); ok = SHGetSpecialFolderPathA(0, pa, 0x7F, FALSE); printf(", A %d, the path as it was %d\n", ok, pa[0] == 'x');
  UUID u = {0x12345678, 0x9ABC, 0xDEF0, {1, 2, 3, 4, 5, 6, 7, 8}}; RPC_CSTR s = 0; RPC_STATUS rs = UuidToStringA(&u, &s); printf("UuidToStringA: %ld %s", rs, s); rs = RpcStringFreeA(&s); printf("; RpcStringFreeA: %ld %d\n", rs, s != 0);
  WCHAR j[16] = L"ab"; printf("lstrcatW: %ls", lstrcatW(j, L"cd")); printf("; drives 0x%lx\n", GetLogicalDrives());
  SYSTEM_POWER_STATUS ps; GetSystemPowerStatus(&ps); printf("power: line %d, battery flag %d, %d%%\n", ps.ACLineStatus, ps.BatteryFlag, ps.BatteryLifePercent);
  HANDLE m = CreateFileMappingW(INVALID_HANDLE_VALUE, 0, PAGE_READWRITE, 0, 4096, L"shared"), o = OpenFileMappingW(FILE_MAP_READ, FALSE, L"shared"), x = OpenFileMappingW(FILE_MAP_READ, FALSE, L"not there"); printf("OpenFileMappingW: %d, of a name not there %d (error %lu)\n", m && o, x != 0, x ? 0 : GetLastError());
  printf("AttachConsole: %d (error %lu)\n", AttachConsole(ATTACH_PARENT_PROCESS), GetLastError());
}
// Visual C++ 2015's calling convention for these: the arguments in XMM0 and XMM1, the result in XMM0; the other registers
// are theirs to write (Windows' do)
#define M(f) __declspec(dllimport) void _libm_sse2_##f##_precise(void);
M(sin) M(cos) M(tan) M(asin) M(acos) M(atan) M(exp) M(log) M(log10) M(sqrt) M(pow)
static double sse2(void (*f)(void), double a, double b) {
  register double x __asm__("xmm0") = a, y __asm__("xmm1") = b;
  __asm__ volatile("call *%2" : "+x"(x), "+x"(y) : "r"(f) : "eax", "ecx", "edx", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6", "xmm7", "memory", "cc"); return x;
}
#define S(f, a, b) sse2(_libm_sse2_##f##_precise, a, b)
static void maths(void) {
  printf("SSE2 maths: %.12f %.12f %.12f %.12f %.12f %.12f\n", S(sin, 1, 0), S(cos, 1, 0), S(tan, 1, 0), S(asin, 0.5, 0), S(acos, 0.5, 0), S(atan, 2, 0));
  printf("  %.12f %.12f %.12f %.12f %.12f\n", S(exp, 1, 0), S(log, 10, 0), S(log10, 1000, 0), S(sqrt, 2, 0), S(pow, 2, 0.5));
}
static void gl(HWND w) {
  HDC dc = GetDC(w); PIXELFORMATDESCRIPTOR d; memset(&d, 0, sizeof d); d.nSize = sizeof d; d.nVersion = 1; d.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER; d.cColorBits = 24; d.cDepthBits = 24;
  SetPixelFormat(dc, ChoosePixelFormat(dc, &d), &d); HGLRC c = wglCreateContext(dc); wglMakeCurrent(dc, c); int v[4];
  glGetIntegerv(GL_VIEWPORT, v); printf("OpenGL's viewport: %d x %d", v[2], v[3]); glClear(GL_COLOR_BUFFER_BIT); SwapBuffers(dc);
  SetWindowPos(w, 0, 0, 0, 640, 400, SWP_NOZORDER); glClear(GL_COLOR_BUFFER_BIT); glGetIntegerv(GL_VIEWPORT, v); printf("; after the window became 640 x 400: %d x %d\n", v[2], v[3]); SwapBuffers(dc);
  wglMakeCurrent(0, 0); wglDeleteContext(c); ReleaseDC(w, dc);
}
// a command line's words, each in [ ]: SDL's WinMain asks for them. The name's own rule, then quotes and backslashes
static void words(const wchar_t *line) {
  int n = -1; LPWSTR *v = CommandLineToArgvW(line, &n); printf("CommandLineToArgvW: %d", n);
  for (int i = 0; v && i < n; i++) printf(" [%ls]", v[i] ? v[i] : L"(null)");
  printf("%s\n", v && !v[n] ? "" : ", no end"); LocalFree(v);
}
static void command_lines(void) {
  words(L"\"C:\\a b\\x.exe\" -level1  \"-name Lo Wang\"\t-s3 ");
  words(L"C:\\a\"b c\" d"); words(L"\"x y\"z w"); words(L" x y");
  words(L"x a\\b \\\\c d\\\\\"e f\" g\\\"h \"i\\\\\" j");
  words(L"x \"a\"\"b c\" d \"\" \"\"\"e f\"\"\" \"g h");
  int n = 0; LPWSTR *v = CommandLineToArgvW(L"x \x4E2D\x00E9", &n); printf("CommandLineToArgvW: %d, characters of more than a byte: %x %x %x\n", n, v[1][0], v[1][1], v[1][2]); LocalFree(v);
}

int main(void) {
  setvbuf(stdout, 0, _IONBF, 0); CreateDirectoryW(L"C:\\sdl", 0);
  display(); pictures(); HWND w = window(); files(); maths(); gl(w); DestroyWindow(w); command_lines(); return 0;
}
