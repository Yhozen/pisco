// SPDX-License-Identifier: GPL-2.0-or-later
// The desktop around a 64-bit Windows app's window (first for ezEngine: docs/ezengine.md): one monitor of 1920x1080 at
// 60 Hz, or as large and as fast as the host says the real one is (SW_DISPLAY), at 96 dpi and its one mode, the system's metrics and settings, the cursor (shown, free, moved by the mouse and the
// app), the keyboard and the mouse as raw input and as the legacy messages, the machine's memory and times, the user's
// name and folders, CLSIDs read from text, shlwapi's memory stream, and the event tracing (ETW) and job APIs,
// which answer that they are not there.
#include <ctype.h>
#include "rt.h"
#include "vfs.h"
#include "input.h"
#define E_NOTIMPL 0x80004001u
#define E_INVALIDARG 0x80070057u

// HMONITOR1: the one screen's handle, the same that DXGI's output gives in its DXGI_OUTPUT_DESC
// (rt/windows/dxgi_swapchain.c): a game matches its monitors to DXGI's outputs by it
enum { HMONITOR1 = 0x00010001 };
#include "screen.h"
s32 SCREEN_W = 1920, SCREEN_H = 1080; u32 SCREEN_HZ = 60;
static void put_wide(u64 to, const char *s, u32 max) { u32 i = 0; for (; s[i] && i + 1 < max; i++) M16(to + 2 * i) = (u8)s[i]; M16(to + 2 * i) = 0; }

// ---- the monitor ----
IMP(user32, GetSystemMetrics) {
  switch ((s32)ARG(0)) {
  case 0: case 16: case 78: RET(SCREEN_W); return;   // SM_CXSCREEN, SM_CXFULLSCREEN, SM_CXVIRTUALSCREEN
  case 1: case 17: case 79: RET(SCREEN_H); return;   // SM_CYSCREEN, SM_CYFULLSCREEN, SM_CYVIRTUALSCREEN
  case 13: case 14: RET(32); return;                  // SM_CXCURSOR, SM_CYCURSOR: what CreateCursor is to be given
  case 19: RET(1); return;                            // SM_MOUSEPRESENT
  case 43: RET(3); return;                            // SM_CMOUSEBUTTONS
  case 75: RET(1); return;                            // SM_MOUSEWHEELPRESENT
  case 80: RET(1); return;                            // SM_CMONITORS
  case 36: case 37: RET(4); return;                   // SM_CXDOUBLECLK, SM_CYDOUBLECLK
  default: RET(0); return;                            // frames, captions, borders: the window has none
  }
}
IMP(user32, GetSystemMetricsForDpi) { imp_user32_GetSystemMetrics(c); }

// ---- which windows there are: Bink looks for its program's window this way before it opens DirectSound ----
// The app's window is the top one, and no other lies next to it. The desktop's own is a handle that is no window here
void imp_user32_GetForegroundWindow(Cpu *c); void imp_user32_IsWindow(Cpu *c); void imp_user32_GetWindowLongPtrW(Cpu *c);
IMP(user32, GetDesktopWindow) { RET(0x10010); }
IMP(user32, GetTopWindow) { if (ARG(0)) { RET(0); return; } imp_user32_GetForegroundWindow(c); }
IMP(user32, GetWindow) { RET(0); }
// (hwnd, DWORD *process): the window's thread is taken to be the program's first, since window.c does not note which
// thread made it; the process is GetCurrentProcessId's
IMP(user32, GetWindowThreadProcessId) {
  u64 out = ARG(1); imp_user32_IsWindow(c);
  if (!R[RAX]) { SET_LAST_ERROR(1400); return; }   // ERROR_INVALID_WINDOW_HANDLE
  if (out) M32(out) = 4;
  RET(rt_main_thread->id);
}
IMP(user32, GetWindowLongPtrA) { imp_user32_GetWindowLongPtrW(c); }
IMP(user32, GetWindowLongA) { imp_user32_GetWindowLongPtrW(c); R[RAX] = (u32)R[RAX]; }

// The screen, for rt/gdk/window.c: where a window is maximised, and the largest a framed window becomes
void rt_window_screen(s32 *w, s32 *h) { *w = SCREEN_W; *h = SCREEN_H; }
// and for DXGI (rt/windows/dxgi_swapchain.c): the screen user32 tells of is the adapter's one output, with its modes,
// as on a PC with one monitor (a game that lists its monitors by DXGI's outputs finds the same one). A window
// takes the size of a mode (ResizeTarget: rt/gdk/window.c); full screen is not here, so SetFullscreenState still does what it did
void rt_screen_size(u32 *w, u32 *h) { *w = SCREEN_W; *h = SCREEN_H; }
// (hdc, clip rect, procedure, data): the procedure is called once, for the one monitor (its rectangle in guest memory)
IMP(user32, EnumDisplayMonitors) {
  static u64 r; if (!r) { r = (uptr)calloc(1, 16); M32(r + 8) = SCREEN_W; M32(r + 12) = SCREEN_H; }
  if (ARG(2)) rt_guest_call(c, ARG(2), HMONITOR1, ARG(0), r, ARG(3));
  RET(1);
}
IMP(user32, MonitorFromWindow) { RET(HMONITOR1); }
IMP(user32, MonitorFromPoint) { RET(HMONITOR1); }
IMP(user32, MonitorFromRect) { RET(HMONITOR1); }
// MONITORINFO(EXW): size, monitor rect (+4), work rect (+20), flags (+36: MONITORINFOF_PRIMARY), device name (+40, EX: 104 bytes)
IMP(user32, GetMonitorInfoW) {
  u64 m = ARG(1); u32 size = M32(m);
  if ((u32)ARG(0) != HMONITOR1 || (size != 40 && size != 104)) { RET(0); return; }
  memset((void *)GP(m + 4), 0, size - 4);
  M32(m + 12) = SCREEN_W; M32(m + 16) = SCREEN_H; M32(m + 28) = SCREEN_W; M32(m + 32) = SCREEN_H; M32(m + 36) = 1;
  if (size == 104) put_wide(m + 40, "\\\\.\\DISPLAY1", 32);
  RET(1);
}
IMP(user32, GetMonitorInfoA) {
  u64 m = ARG(1); u32 size = M32(m);
  if ((u32)ARG(0) != HMONITOR1 || (size != 40 && size != 72)) { RET(0); return; }
  memset((void *)GP(m + 4), 0, size - 4);
  M32(m + 12) = SCREEN_W; M32(m + 16) = SCREEN_H; M32(m + 28) = SCREEN_W; M32(m + 32) = SCREEN_H; M32(m + 36) = 1;
  if (size == 72) strcpy(GSTR(m + 40), "\\\\.\\DISPLAY1");
  RET(1);
}
// (device name or 0, index, DISPLAY_DEVICEW *, flags): one adapter with one monitor. DISPLAY_DEVICEW: size, name (+4),
// string (+68), state flags (+324), id (+328), key (+584); 840 bytes.
IMP(user32, EnumDisplayDevicesW) {
  u64 d = ARG(2);
  if (ARG(1) != 0 || !d || M32(d) < 840) { RET(0); return; }
  memset((void *)GP(d + 4), 0, 836);
  if (!ARG(0)) { put_wide(d + 4, "\\\\.\\DISPLAY1", 32); put_wide(d + 68, "PISCO WebGPU display", 128); M32(d + 324) = 0x1 | 0x4; put_wide(d + 328, "PCI\\VEN_0000&DEV_0000", 128); }
  else { put_wide(d + 4, "\\\\.\\DISPLAY1\\Monitor0", 32); put_wide(d + 68, "Generic PnP Monitor", 128); M32(d + 324) = 0x1 | 0x2; put_wide(d + 328, "MONITOR\\PSC0000", 128); }
  RET(1);
}
// The same in the ANSI code page: size, name (+4), string (+36), flags (+164), id (+168), key (+296); 424 bytes
IMP(user32, EnumDisplayDevicesA) {
  u64 d = ARG(2);
  if (ARG(1) != 0 || !d || M32(d) < 424) { RET(0); return; }
  memset((void *)GP(d + 4), 0, 420); int adapter = !ARG(0);
  strcpy(GSTR(d + 4), adapter ? "\\\\.\\DISPLAY1" : "\\\\.\\DISPLAY1\\Monitor0"); strcpy(GSTR(d + 36), adapter ? "PISCO WebGPU display" : "Generic PnP Monitor");
  M32(d + 164) = 0x1 | (adapter ? 0x4 : 0x2); strcpy(GSTR(d + 168), adapter ? "PCI\\VEN_0000&DEV_0000" : "MONITOR\\PSC0000"); RET(1);
}
// (device, mode index or ENUM_CURRENT_SETTINGS / ENUM_REGISTRY_SETTINGS, DEVMODEW *): one mode, 1920x1080x32 at 60 Hz.
// DEVMODEW: size (+68), fields (+72), bits per pixel (+168), width (+172), height (+176), frequency (+184); 220 bytes.
IMP(user32, EnumDisplaySettingsW) {
  u32 i = (u32)ARG(1); u64 d = ARG(2);
  if (i != 0 && i < 0xFFFFFFFEu) { RET(0); return; }
  memset((void *)GP(d), 0, 220); put_wide(d, "PISCO WebGPU display", 32); M16(d + 68) = 220;
  M32(d + 72) = 0x40000 | 0x80000 | 0x100000 | 0x400000; M32(d + 168) = 32; M32(d + 172) = SCREEN_W; M32(d + 176) = SCREEN_H; M32(d + 184) = SCREEN_HZ;
  RET(1);
}
// The same with a DEVMODEA: size (+36), fields (+40), bits per pixel (+104), width (+108), height (+112), frequency (+120); 156 bytes
IMP(user32, EnumDisplaySettingsA) {
  u32 i = (u32)ARG(1); u64 d = ARG(2);
  if (i != 0 && i < 0xFFFFFFFEu) { RET(0); return; }
  memset((void *)GP(d), 0, 156); strcpy(GSTR(d), "PISCO WebGPU display"); M16(d + 36) = 156;
  M32(d + 40) = 0x40000 | 0x80000 | 0x100000 | 0x400000; M32(d + 104) = 32; M32(d + 108) = SCREEN_W; M32(d + 112) = SCREEN_H; M32(d + 120) = SCREEN_HZ;
  RET(1);
}
IMP(user32, EnumDisplaySettingsExW) { imp_user32_EnumDisplaySettingsW(c); }
// (DEVMODEW * or 0, flags) and (device, DEVMODEW * or 0, window, flags, parameter): DISP_CHANGE_SUCCESSFUL (0) for any
// mode, and the display keeps its one mode (the canvas takes the frame's size). Windows answers a mode the display
// lacks with DISP_CHANGE_BADMODE; here a title that asks for another mode goes on as it did before the one display.
IMP(user32, ChangeDisplaySettingsW) { RET(0); }
IMP(user32, ChangeDisplaySettingsExW) { RET(0); }
// The display configuration API (monitor names): not there (ERROR_NOT_SUPPORTED); callers fall back to EnumDisplayDevices
IMP(user32, GetDisplayConfigBufferSizes) { RET(50); }
IMP(user32, QueryDisplayConfig) { RET(50); }
IMP(user32, DisplayConfigGetDeviceInfo) { RET(50); }
// (action, uint, pointer, flags): the work area is the screen; what else is asked is answered with nothing set
IMP(user32, SystemParametersInfoW) {
  u32 a = (u32)ARG(0); u64 p = ARG(2);
  if (a == 0x30 && p) { M32(p) = 0; M32(p + 4) = 0; M32(p + 8) = SCREEN_W; M32(p + 12) = SCREEN_H; }   // SPI_GETWORKAREA
  else if (a == 3 && p) { M32(p) = 6; M32(p + 4) = 10; M32(p + 8) = 1; }                          // SPI_GETMOUSE
  else if (a == 0x68 && p) M32(p) = 3;                                                            // SPI_GETWHEELSCROLLLINES
  else if (p && (a == 0x10 || a == 0x2A || a == 0x3A || a == 0x34 || a == 0x32)) M32(p) = 0;
  RET(1);
}
IMP(user32, SystemParametersInfoA) { imp_user32_SystemParametersInfoW(c); }   // (none of the answers above is text)
IMP(user32, GetDoubleClickTime) { RET(500); }
IMP(user32, MessageBeep) { RET(1); }
IMP(user32, SetProcessDPIAware) { RET(1); }
// the common controls' window classes and GDI+ are asked for at a program's start: said to be there, and each function
// that would then make or draw something is not answered (its name stops a strict run)
IMP(comctl32, InitCommonControlsEx) { u64 p = ARG(0); RET(p && M32(p) == 8); }   // INITCOMMONCONTROLSEX
IMP(gdiplus, GdiplusStartup) { // (&token, input, output or null); Ok 0, InvalidParameter 2, UnsupportedGdiplusVersion 17
  if (!ARG(0) || !ARG(1)) { RET(2); return; }
  u32 v = M32(ARG(1)); if (v < 1 || v > 3) { RET(17); return; }
  M64(ARG(0)) = 0x6D100001; if (ARG(2)) { M64(ARG(2)) = 0; M64(ARG(2) + 8) = 0; } RET(0);
}
IMP(gdiplus, GdiplusShutdown) {}
IMP(user32, SetProcessDpiAwarenessContext) { RET(1); }

// ---- the cursor: shown, free to leave the window. The mouse's motion moves it (rt_window_input below), and so
// does the app; it starts at the centre of the first window. GetCursorPos (rt/gdk/window.c) reads it. ----
static s32 cursor_shown;
static s32 cursor_x, cursor_y; static int cursor_placed;
static pthread_mutex_t input_lock = PTHREAD_MUTEX_INITIALIZER;   // the cursor, the raw input devices and records
static s32 clip[4];   // ClipCursor's rectangle: the cursor stays inside it
static __attribute__((constructor)) void the_screen(void) {   // (before main, so before any thread but the first)
  rt_host_display(&SCREEN_W, &SCREEN_H, &SCREEN_HZ);
  cursor_x = SCREEN_W / 2; cursor_y = SCREEN_H / 2; clip[2] = SCREEN_W; clip[3] = SCREEN_H;
}
static void cursor_clamp(void) {
  if (cursor_x < clip[0]) cursor_x = clip[0]; if (cursor_x >= clip[2]) cursor_x = clip[2] - 1;
  if (cursor_y < clip[1]) cursor_y = clip[1]; if (cursor_y >= clip[3]) cursor_y = clip[3] - 1;
}
// The pointer the page draws (rt/input.c's input_pointer): the cursor of SetCursor, over the window in front, while
// the display count is 0 or more and no DirectInput mouse is exclusive. None until the program has set one: no
// WM_SETCURSOR is sent, and a class's cursor is not looked at; and none for a cursor made blank. (input_lock held)
int win32_cursor_shows(u32 cursor), win32_cursor_gone(u32 cursor);   // rt/windows/user32_more.c
void rt_window_origin(u64 h, s32 *x, s32 *y);   // rt/gdk/window.c
void rt_window_size(u64 h, u32 *w, u32 *ht);
static u64 cursor_now, cursor_front;   // SetCursor's last; the window in front when the input was last delivered
static int cursor_drawn;   // whether SetCursor's last shows anything: asked then, as the program may destroy it while it is set
static void cursor_tell(void) {
  s32 ox = 0, oy = 0; u32 w = 0, h = 0;
  if (cursor_front) { rt_window_origin(cursor_front, &ox, &oy); rt_window_size(cursor_front, &w, &h); }
  int drawn = cursor_drawn && cursor_shown >= 0 && !input_mouse_exclusive;
  static int said; if (rt_trace && drawn != said) rt_log("the pointer is %s", drawn ? "drawn" : "not drawn"); said = drawn;
  input_pointer(drawn, cursor_x - ox, cursor_y - oy, w, h);
}
void rt_window_cursor(s32 *x, s32 *y) { pthread_mutex_lock(&input_lock); *x = cursor_x; *y = cursor_y; pthread_mutex_unlock(&input_lock); }
IMP(user32, ShowCursor) { pthread_mutex_lock(&input_lock); s32 n = cursor_shown += ARG(0) ? 1 : -1; cursor_tell(); pthread_mutex_unlock(&input_lock); RET((u32)n); }   // the display count
// (RECT * or 0): the rectangle, within the screen, the cursor is kept in; 0 frees it
IMP(user32, ClipCursor) {
  pthread_mutex_lock(&input_lock);
  s32 r[4] = {0, 0, SCREEN_W, SCREEN_H};
  if (ARG(0)) for (int i = 0; i < 4; i++) r[i] = (s32)M32(ARG(0) + 4 * i);
  if (r[0] < 0) r[0] = 0; if (r[1] < 0) r[1] = 0; if (r[2] > SCREEN_W) r[2] = SCREEN_W; if (r[3] > SCREEN_H) r[3] = SCREEN_H;
  if (r[2] <= r[0]) r[2] = r[0] + 1; if (r[3] <= r[1]) r[3] = r[1] + 1;
  memcpy(clip, r, sizeof r); cursor_clamp();
  pthread_mutex_unlock(&input_lock);
  RET(1);
}
IMP(user32, GetClipCursor) { if (!ARG(0)) { RET(0); return; } pthread_mutex_lock(&input_lock); for (int i = 0; i < 4; i++) M32(ARG(0) + 4 * i) = (u32)clip[i]; pthread_mutex_unlock(&input_lock); RET(1); }
IMP(user32, SetCursorPos) {
  pthread_mutex_lock(&input_lock); cursor_x = (s32)ARG(0); cursor_y = (s32)ARG(1); cursor_placed = 1; cursor_clamp(); cursor_tell(); pthread_mutex_unlock(&input_lock);
  RET(1);
}
// (flags, dx, dy, wheel, extra): a program moves the mouse itself. A motion by (dx, dy) moves the cursor; it is not sent
// on as a message or as raw input, and a button, the wheel or an absolute place is not done and said so. Rise of the
// Tomb Raider's window calls it with a motion of 0, 0 as it becomes active, after it set the cursor where it was
IMP(user32, mouse_event) {
  u32 flags = (u32)ARG(0);
  if (flags & ~1u) { static u32 said; if (!(said & flags)) { said |= flags; rt_log("mouse_event: flags 0x%x are not done", flags); } return; }
  if (flags & 1) { pthread_mutex_lock(&input_lock); cursor_x += (s32)ARG(1); cursor_y += (s32)ARG(2); cursor_clamp(); pthread_mutex_unlock(&input_lock); }
}
IMP(user32, SetCursor) { // (cursor, 0 for none): the one before. The page draws an arrow for any
  if (win32_cursor_gone((u32)ARG(0))) { SET_LAST_ERROR(1402); RET(0); return; }   // one that was destroyed is refused, and the one that is set stays
  pthread_mutex_lock(&input_lock);
  u64 was = cursor_now; cursor_now = ARG(0); cursor_drawn = win32_cursor_shows((u32)cursor_now);
  if (rt_trace && was != cursor_now) rt_log("SetCursor 0x%llx", (unsigned long long)cursor_now);
  cursor_tell();
  pthread_mutex_unlock(&input_lock);
  RET(was);
}
// Physical and logical points are the same: the process sees the screen at 96 DPI, unscaled
void imp_user32_GetCursorPos(Cpu *c); static int is_window(Cpu *c, u64 h);
IMP(user32, GetPhysicalCursorPos) { imp_user32_GetCursorPos(c); }
IMP(user32, PhysicalToLogicalPoint) { RET(is_window(c, ARG(0))); }   // (window, POINT *): the point as it is

// ---- raw input. RegisterRawInputDevices keeps which usages of a page a window asked for (the generic desktop
// page 1: the mouse 2, the keyboard 6). Each key, and each motion, button or wheel of the mouse, is then a record
// (RAWINPUT at 64-bit Windows' layout) sent as WM_INPUT (wParam RIM_INPUT, lParam the record's handle) to the window
// that asked (hwndTarget) or the one in front; GetRawInputData reads it. The legacy messages (WM_KEYDOWN,
// WM_MOUSEMOVE, ...) go to the window in front after it, unless the usage was registered with RIDEV_NOLEGACY. ----
void rt_window_post(u64 hwnd, u32 msg, u64 wp, u64 lp);
void rt_window_post_key(u64 hwnd, u32 msg, u64 wp, u64 lp, u32 ch);   // with the character TranslateMessage makes of it
enum { RIDEV_REMOVE = 1, RIDEV_EXCLUDE = 0x10, RIDEV_PAGEONLY = 0x20, RIDEV_NOLEGACY = 0x30, RIDEV_MODE = 0x30 };
enum { RIM_TYPEMOUSE = 0, RIM_TYPEKEYBOARD = 1, RID_INPUT = 0x10000003, RID_HEADER = 0x10000005, WM_INPUT = 0xFF };
enum { HDEVICE_MOUSE = 0x10041, HDEVICE_KEYBOARD = 0x10043 };   // the two devices' handles, as RAWINPUTHEADER's hDevice
// A registration's thread: the one that registered (its window's, as SDL3's raw input thread has it). Its raw input goes
// to the window queue (rt/gdk/window.c) as WM_INPUT when that thread reads the queue, else to the thread's own list,
// which GetRawInputBuffer reads (and GetQueueStatus and MsgWaitForMultipleObjects see).
static __thread char this_thread;   // a thread's identity: the address of its copy
typedef struct { u16 page, usage; u32 flags; u64 target; const char *thread; } RawDevice;
static RawDevice raw_devices[16]; static int raw_count;
// (RAWINPUTDEVICE[], count, its size: 16): usage page, usage, RIDEV_* flags, target window. A usage registered again
// takes the new flags and window; RIDEV_REMOVE (with no window) takes it away.
IMP(user32, RegisterRawInputDevices) {
  u64 p = ARG(0); u32 n = (u32)ARG(1);
  if ((u32)ARG(2) != 16 || (n && !p)) { SET_LAST_ERROR(87); RET(0); return; }   // ERROR_INVALID_PARAMETER
  for (u32 i = 0; i < n; i++) if ((M32(p + 16 * i + 4) & RIDEV_REMOVE) && M64(p + 16 * i + 8)) { SET_LAST_ERROR(87); RET(0); return; }
  pthread_mutex_lock(&input_lock);
  for (u32 i = 0; i < n; i++) {
    RawDevice d = {M16(p + 16 * i), M16(p + 16 * i + 2), M32(p + 16 * i + 4), M64(p + 16 * i + 8), &this_thread};
    int k = 0; while (k < raw_count && (raw_devices[k].page != d.page || raw_devices[k].usage != d.usage)) k++;
    if (rt_trace) rt_log("RegisterRawInputDevices: page %u usage %u flags 0x%x window 0x%llx", d.page, d.usage, d.flags, (unsigned long long)d.target);
    if (d.flags & RIDEV_REMOVE) { if (k < raw_count) raw_devices[k] = raw_devices[--raw_count]; }
    else if (k < raw_count || raw_count < 16) { raw_devices[k] = d; if (k == raw_count) raw_count++; }
  }
  pthread_mutex_unlock(&input_lock);
  RET(1);
}
// Whether a usage of the generic desktop page sends raw input, and how: its own registration (unless that one
// excludes it), or the page's (RIDEV_PAGEONLY). Called with input_lock held.
static int raw_wanted(u16 usage, RawDevice *out) {
  const RawDevice *page = 0;
  for (int i = 0; i < raw_count; i++) {
    const RawDevice *d = &raw_devices[i];
    if (d->page != 1) continue;
    if (d->usage == usage) { if ((d->flags & RIDEV_MODE) == RIDEV_EXCLUDE) return 0; *out = *d; return 1; }
    if (!d->usage && (d->flags & RIDEV_MODE) == RIDEV_PAGEONLY) page = d;
  }
  if (page) { *out = *page; return 1; }
  return 0;
}
// The records WM_INPUT carries, the last 256: a record's handle is its number, which GetRawInputData checks
enum { RECORDS = 256, HRAWINPUT0 = 0x52000000 };
typedef struct { u32 serial, size; u8 data[48]; } RawRecord;
static RawRecord records[RECORDS]; static u32 record_count;
// RAWINPUTHEADER (24 bytes): type, the record's size, the device (8 bytes), wParam (8 bytes, RIM_INPUT 0); the body after it
static u64 raw_record(u32 type, const void *body, u32 n) {
  RawRecord *r = &records[++record_count % RECORDS]; memset(r, 0, sizeof *r);
  r->serial = record_count; r->size = 24 + n;
  u32 head[6] = {type, r->size, type == RIM_TYPEMOUSE ? HDEVICE_MOUSE : HDEVICE_KEYBOARD, 0, 0, 0};
  memcpy(r->data, head, 24); memcpy(r->data + 24, body, n);
  return HRAWINPUT0 + (record_count & 0xFFFFFF);
}
// (HRAWINPUT, RID_INPUT or RID_HEADER, buffer or 0, &size, the header's size: 24): with no buffer, the size needed
// (40 for a key, 48 for the mouse, 24 for the header) and 0; else the bytes copied, or -1 for a buffer too small
IMP(user32, GetRawInputData) {
  u64 h = ARG(0), to = ARG(2), size = ARG(3); u32 cmd = (u32)ARG(1);
  if ((u32)ARG(4) != 24 || !size || (cmd != RID_INPUT && cmd != RID_HEADER)) { SET_LAST_ERROR(87); RET(~0u); return; }
  pthread_mutex_lock(&input_lock);
  const RawRecord *r = &records[(u32)(h - HRAWINPUT0) % RECORDS];
  if (h < HRAWINPUT0 || h - HRAWINPUT0 > 0xFFFFFF || !r->serial || (r->serial & 0xFFFFFF) != h - HRAWINPUT0) {
    pthread_mutex_unlock(&input_lock); SET_LAST_ERROR(6); RET(~0u); return;   // ERROR_INVALID_HANDLE
  }
  u32 need = cmd == RID_HEADER ? 24 : r->size; u8 copy[48]; memcpy(copy, r->data, need);
  pthread_mutex_unlock(&input_lock);
  if (!to) { M32(size) = need; RET(0); return; }
  if (M32(size) < need) { SET_LAST_ERROR(122); RET(~0u); return; }   // ERROR_INSUFFICIENT_BUFFER
  memcpy((void *)GP(to), copy, need); RET(need);
}
// the virtual key a message carries: the generic one for the shifts, controls and alts, as Windows sends (raw
// input's VKey too)
static u32 message_vk(u32 scan) { u32 vk = input_vk_of_scan(scan); return vk == 0xA0 || vk == 0xA1 ? 0x10 : vk == 0xA2 || vk == 0xA3 ? 0x11 : vk == 0xA4 || vk == 0xA5 ? 0x12 : vk; }
// The keys and buttons as of the event being turned into messages (rt/input.c's state is as of the last event,
// which may be later): what the messages' Alt bit and MK_* say
static u8 held_keys[256], held_buttons[8];
static u32 mouse_keys(void) { // the mouse messages' wParam (MK_*): the buttons, Shift and Ctrl that are down
  const u8 *b = held_buttons, *k = held_keys;
  return (b[0] ? 1 : 0) | (b[1] ? 2 : 0) | (b[2] ? 0x10 : 0) | (b[3] ? 0x20 : 0) | (b[4] ? 0x40 : 0) | (k[0x2A] || k[0x36] ? 4 : 0) | (k[0x1D] || k[0x9D] ? 8 : 0);
}
static u32 input_seen;
// The threads that read the window queue, and the raw input records waiting for the others (their handles)
static const char *queue_readers[16]; static u32 reader_count;
static struct { const char *thread; u64 record; } raw_waiting[RECORDS]; static u32 raw_waiting_count;
static int reads_queue(const char *t) { for (u32 i = 0; i < reader_count; i++) if (queue_readers[i] == t) return 1; return 0; }
static void deliver(u64 fg);
// rt/input.c's events since the last look (the page's keyboard and mouse, a session's steps), as the messages
// Windows posts for them: the raw input record first, then the legacy message. rt/gdk/window.c calls it before it
// reads the queue, with the window in front.
void rt_window_input(u64 fg) {
  input_poll();
  if (fg && input_close_asked()) rt_window_post(fg, 0x10, 0, 0);   // WM_CLOSE
  pthread_mutex_lock(&input_lock);
  if (!reads_queue(&this_thread) && reader_count < 16) queue_readers[reader_count++] = &this_thread;
  deliver(fg);
  pthread_mutex_unlock(&input_lock);
}
// (input_lock held)
static void raw_send(const RawDevice *d, u64 target, u32 type, const void *body, u32 n) {
  if (!target) return;
  u64 h = raw_record(type, body, n);
  if (reads_queue(d->thread)) { rt_window_post(target, WM_INPUT, 0, h); return; }
  if (raw_waiting_count == RECORDS) { memmove(raw_waiting, raw_waiting + 1, (RECORDS - 1) * sizeof raw_waiting[0]); raw_waiting_count--; }   // the oldest is lost
  raw_waiting[raw_waiting_count].thread = d->thread; raw_waiting[raw_waiting_count++].record = h;
}
static void deliver(u64 fg) {
  if (fg && !cursor_placed) {
    s32 x, y; u32 w, h; rt_window_origin(fg, &x, &y); rt_window_size(fg, &w, &h);
    cursor_x = x + (s32)w / 2; cursor_y = y + (s32)h / 2; cursor_placed = 1; cursor_clamp();
  }
  u32 n = input_event_count();
  if (n - input_seen > 1024) input_seen = n - 1024;
  for (; input_seen < n; input_seen++) {
    const InputEvent *e = input_event(input_seen); if (!e) continue;
    RawDevice d = {0}; int raw = raw_wanted(e->kind == INPUT_KEY ? 6 : 2, &d), legacy = fg && (!raw || (d.flags & RIDEV_MODE) != RIDEV_NOLEGACY);
    u64 target = raw && d.target ? d.target : fg;   // no window: the input goes nowhere, as on Windows
    s32 ox = 0, oy = 0; if (fg) rt_window_origin(fg, &ox, &oy);
    if (e->kind == INPUT_KEY) {
      u32 scan = e->code, vk = message_vk(scan);
      held_keys[scan] = e->value != 0;
      u32 alt = held_keys[0x38] || held_keys[0xB8];   // lParam's context bit: Alt down once this happened (Alt's own press too)
      int sys = alt || vk == 0x12 || vk == 0x79;   // with Alt down, Alt itself, and F10: WM_SYSKEYDOWN / WM_SYSKEYUP
      u32 msg = (e->value ? 0x100 : 0x101) + (sys ? 4 : 0);
      // RAWKEYBOARD: MakeCode, Flags (RI_KEY_BREAK 1, RI_KEY_E0 2), Reserved, VKey, Message, ExtraInformation
      if (raw) {
        u16 k[8] = {(u16)(scan & 0x7F), (u16)((e->value ? 0 : 1) | (scan & 0x80 ? 2 : 0)), 0, (u16)vk, (u16)msg, 0, 0, 0};
        raw_send(&d, target, RIM_TYPEKEYBOARD, k, 16);
      }
      // the character TranslateMessage will make of a key going down: from the Shift and Ctrl down at this event
      u32 ch = e->value ? input_char_of(scan, held_keys[0x2A] || held_keys[0x36], held_keys[0x1D] || held_keys[0x9D]) : 0;
      if (legacy) rt_window_post_key(fg, msg, vk, 1 | (scan & 0x7F) << 16 | (scan & 0x80 ? 1u << 24 : 0) | (alt ? 1u << 29 : 0) | (e->value ? 0 : 3u << 30), ch);
      continue;
    }
    // RAWMOUSE: usFlags (MOUSE_MOVE_RELATIVE 0), usButtonFlags (+4), usButtonData (+6), ulRawButtons, lLastX (+12),
    // lLastY (+16), ulExtraInformation
    u8 m[24] = {0}; u16 flags = 0, data = 0; s32 dx = 0, dy = 0; u32 msg, wp, lp;
    if (e->kind == INPUT_AXIS && e->code < 2) {
      // the x and y of one motion: one record, one WM_MOUSEMOVE
      const InputEvent *next = input_event(input_seen + 1);
      if (e->code == 0) dx = e->value; else dy = e->value;
      if (e->code == 0 && next && next->kind == INPUT_AXIS && next->code == 1 && next->sequence == e->sequence) { dy = next->value; input_seen++; }
      cursor_x += dx; cursor_y += dy; cursor_clamp();
      msg = 0x200; wp = mouse_keys(); lp = (u32)((cursor_x - ox) & 0xFFFF) | (u32)((cursor_y - oy) & 0xFFFF) << 16;
    } else if (e->kind == INPUT_AXIS && e->code == 2) {
      flags = 0x400; data = (u16)e->value;   // RI_MOUSE_WHEEL, the notches (120 each) in usButtonData
      // WM_MOUSEWHEEL: the notches in wParam's high word, the cursor in screen coordinates
      msg = 0x20A; wp = mouse_keys() | (u32)(e->value & 0xFFFF) << 16; lp = (u32)(cursor_x & 0xFFFF) | (u32)(cursor_y & 0xFFFF) << 16;
    } else if (e->kind == INPUT_BUTTON && e->code < 5) {
      held_buttons[e->code] = e->value != 0;
      flags = (u16)(1u << (2 * e->code + (e->value ? 0 : 1)));   // RI_MOUSE_BUTTON_1_DOWN 1, _1_UP 2; then 2, 3 (middle), 4, 5
      static const u32 down[5] = {0x201, 0x204, 0x207, 0x20B, 0x20B};   // WM_LBUTTONDOWN, R, M, X; each one's UP after it
      msg = down[e->code] + (e->value ? 0 : 1); wp = mouse_keys() | (e->code >= 3 ? (e->code - 2) << 16 : 0);
      lp = (u32)((cursor_x - ox) & 0xFFFF) | (u32)((cursor_y - oy) & 0xFFFF) << 16;
    } else continue;
    if (raw) {
      memcpy(m + 4, &flags, 2); memcpy(m + 6, &data, 2); memcpy(m + 12, &dx, 4); memcpy(m + 16, &dy, 4);
      raw_send(&d, target, RIM_TYPEMOUSE, m, 24);
    }
    if (legacy) rt_window_post(fg, msg, wp, lp);
  }
  cursor_front = fg; cursor_tell();
}
// The window in front (rt/gdk/window.c's GetForegroundWindow)
void imp_user32_GetForegroundWindow(Cpu *c);
static u64 foreground(Cpu *c) { u64 r = R[RAX]; imp_user32_GetForegroundWindow(c); u64 fg = R[RAX]; R[RAX] = r; return fg; }
// What a thread that does not read the window queue has: the input since the last look delivered, then whether raw
// input waits for it (QS_RAWINPUT 0x400)
static u32 raw_status(Cpu *c) {
  input_poll();
  u64 fg = foreground(c);
  pthread_mutex_lock(&input_lock);
  deliver(fg);
  u32 st = 0; for (u32 i = 0; i < raw_waiting_count && !st; i++) if (raw_waiting[i].thread == &this_thread) st = 0x400;
  pthread_mutex_unlock(&input_lock);
  return st;
}
// The kinds of messages waiting for the thread (QS_*): its raw input, and for a thread that reads the window queue
// what is first in it (a key 1, the mouse's motion 2 or button 4, a posted message 8, raw input 0x400). Both words
// say what is there now: what came since the last call is not told apart.
void imp_user32_PeekMessageW(Cpu *c);
static u32 queue_status(Cpu *c) {
  u32 st = raw_status(c);
  pthread_mutex_lock(&input_lock); int reader = reads_queue(&this_thread); pthread_mutex_unlock(&input_lock);
  if (reader) {
    u64 m = (uptr)calloc(1, 48), save[5] = {R[RCX], R[RDX], R[8], R[9], R[RAX]};
    R[RCX] = m; R[RDX] = 0; R[8] = 0; R[9] = 0;
    u64 sp = R[RSP]; R[RSP] -= 48; M64(R[RSP] + 40) = 0;   // PM_NOREMOVE (the fifth argument, on the stack)
    imp_user32_PeekMessageW(c);
    R[RSP] = sp;
    if (R[RAX]) { u32 msg = M32(m + 8); st |= msg >= 0x100 && msg <= 0x109 ? 1 : msg == 0x200 ? 2 : msg > 0x200 && msg <= 0x20E ? 4 : msg == WM_INPUT ? 0x400 : msg == 0xF ? 0x20 : 8; }
    R[RCX] = save[0]; R[RDX] = save[1]; R[8] = save[2]; R[9] = save[3]; R[RAX] = save[4];
    free((void *)GP(m));
  }
  return st;
}
IMP(user32, GetQueueStatus) { u32 f = (u32)ARG(0), st = queue_status(c) & f; RET(st << 16 | st); }   // (QS_* flags)
// (count, handles, wait for all, milliseconds, QS_* mask): WAIT_OBJECT_0 + i for a handle, WAIT_OBJECT_0 + count when
// messages of the mask wait, WAIT_TIMEOUT; the queue and the handles are looked at every millisecond
IMP(user32, MsgWaitForMultipleObjects) {
  u32 n = (u32)ARG(0), all = ARG(2) != 0, ms = (u32)ARG(3), mask = (u32)ARG(4); u64 hs[64];
  if (n > 63) { SET_LAST_ERROR(87); RET(0xFFFFFFFFu); return; }
  for (u32 i = 0; i < n; i++) hs[i] = MP(ARG(1) + 8 * i);
  for (u32 waited = 0;; waited++) {
    if (queue_status(c) & mask) { RET(n); return; }
    if (ms != 0xFFFFFFFFu && waited >= ms) { RET(0x102); return; }
    if (n) { u32 r = rt_wait(c, n, hs, (int)all, ms == 0 ? 0 : 1); if (r != 0x102) { RET(r); return; } }
    else if (!ms) { RET(0x102); return; }
    else if (rt_clock_virtual()) rt_clock_sleep(1000);
    else { struct timespec t = {0, 1000000}; nanosleep(&t, 0); }
  }
}
// (RAWINPUT buffer or 0, &size, the header's size: 24): the thread's waiting records, each at an 8-byte boundary,
// as many as fit; with no buffer the size of the first. The records copied are taken off the list.
IMP(user32, GetRawInputBuffer) {
  u64 to = ARG(0), size = ARG(1);
  if ((u32)ARG(2) != 24 || !size) { SET_LAST_ERROR(87); RET(~0u); return; }
  raw_status(c);
  pthread_mutex_lock(&input_lock);
  u32 used = 0, count = 0, cap = M32(size), first = 0;
  for (u32 i = 0; i < raw_waiting_count;) {
    if (raw_waiting[i].thread != &this_thread) { i++; continue; }
    const RawRecord *r = &records[(u32)(raw_waiting[i].record - HRAWINPUT0) % RECORDS];
    if ((r->serial & 0xFFFFFF) != raw_waiting[i].record - HRAWINPUT0) { memmove(&raw_waiting[i], &raw_waiting[i + 1], (raw_waiting_count - i - 1) * sizeof raw_waiting[0]); raw_waiting_count--; continue; }   // written over: lost
    u32 need = (r->size + 7) & ~7u;
    if (!first) first = need;
    if (!to || used + r->size > cap) break;
    memcpy((void *)GP(to + used), r->data, r->size); used += need; count++;
    memmove(&raw_waiting[i], &raw_waiting[i + 1], (raw_waiting_count - i - 1) * sizeof raw_waiting[0]); raw_waiting_count--;
  }
  pthread_mutex_unlock(&input_lock);
  if (!to) { M32(size) = first; RET(0); return; }
  if (!count && first) { M32(size) = first; SET_LAST_ERROR(122); RET(~0u); return; }   // ERROR_INSUFFICIENT_BUFFER
  RET(count);
}
// (lParam: the scan code in bits 16 to 23, extended in 24, 25: left or right does not matter; buffer, its size): the
// key's name as the US layout has it (kbdus.dll): a character's key by that character, the others by these. The
// length, 0 for a key without a name. A game shows it where it tells the player what to press
static const char *key_name(u32 lp, char one[2]) {
  static const char *const plain[128] = {
    [0x01] = "Esc", [0x0E] = "Backspace", [0x0F] = "Tab", [0x1C] = "Enter", [0x1D] = "Ctrl", [0x2A] = "Shift", [0x36] = "Right Shift", [0x37] = "Num *", [0x38] = "Alt", [0x39] = "Space",
    [0x3A] = "Caps Lock", [0x3B] = "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "Pause", "Scroll Lock", "Num 7", "Num 8", "Num 9", "Num -", "Num 4", "Num 5", "Num 6", "Num +", "Num 1", "Num 2", "Num 3", "Num 0", "Num Del", "Sys Req",
    [0x57] = "F11", "F12"};
  static const char *const extended[128] = {
    [0x1C] = "Num Enter", "Right Ctrl", [0x35] = "Num /", [0x37] = "Prnt Scrn", "Right Alt", [0x45] = "Num Lock", "Break", "Home", "Up", "Page Up", [0x4B] = "Left", [0x4D] = "Right", [0x4F] = "End", "Down", "Page Down", "Insert", "Delete",
    [0x5B] = "Left Windows", "Right Windows", "Application"};
  u32 scan = lp >> 16 & 0xFF, ext = lp >> 24 & 1; if (scan > 0x7F) return 0;
  if ((lp >> 25 & 1) && scan == 0x36) scan = 0x2A;
  if ((lp >> 25 & 1) && (scan == 0x1D || scan == 0x38)) ext = 0;
  if (ext ? extended[scan] != 0 : plain[scan] != 0) return ext ? extended[scan] : plain[scan];
  u32 ch = ext ? 0 : input_char_of(scan, 0, 0); if (ch <= ' ' || ch > '~') return 0;
  one[0] = (char)(ch >= 'a' && ch <= 'z' ? ch - 32 : ch); one[1] = 0; return one;
}
static u64 key_name_text(Cpu *c, int wide) {
  char one[2]; const char *n = key_name((u32)ARG(0), one); u64 to = ARG(1); s32 room = (s32)ARG(2);
  if (!to || room <= 0) return 0;
  u32 len = n ? (u32)strlen(n) : 0; if (len > (u32)room - 1) len = (u32)room - 1;
  for (u32 i = 0; i <= len; i++) { u8 ch = i < len ? (u8)n[i] : 0; if (wide) M16(to + 2 * i) = ch; else M8(to + i) = ch; }
  if (!n) SET_LAST_ERROR(87);
  return len;
}
IMP(user32, GetKeyNameTextW) { RET(key_name_text(c, 1)); }
IMP(user32, GetKeyNameTextA) { RET(key_name_text(c, 0)); }
// The keyboard layout: one, US English (HKL 0x04090409), whose keys are rt/input.c's
IMP(user32, GetKeyboardLayout) { RET(0x04090409); }
IMP(user32, LoadKeyboardLayoutA) { RET(0x04090409); }   // the one layout there is, whatever was asked for
// (BYTE[256]): each virtual key's state, 0x80 when it is down (the toggles' low bits are not kept)
IMP(user32, GetKeyboardState) {
  input_poll(); const u8 *k = input_keys(); u8 *out = (u8 *)GP(ARG(0));
  if (!ARG(0)) { SET_LAST_ERROR(998); RET(0); return; }   // ERROR_NOACCESS
  memset(out, 0, 256);
  for (u32 scan = 0; scan < 256; scan++) if (k[scan]) {
    u32 vk = input_vk_of_scan(scan); if (!vk) continue;
    out[vk] = 0x80; u32 generic = message_vk(scan); if (generic != vk) out[generic] = 0x80;   // VK_LSHIFT and VK_SHIFT
  }
  for (u32 b = 0; b < 5; b++) if (input_mouse_buttons()[b]) out[b < 2 ? b + 1 : b + 2] = 0x80;   // VK_LBUTTON 1, RBUTTON 2, MBUTTON 4, XBUTTON1 5, XBUTTON2 6 (3 is VK_CANCEL)
  RET(1);
}
// (code, type): MAPVK_VK_TO_VSC 0, MAPVK_VSC_TO_VK 1, MAPVK_VK_TO_CHAR 2, MAPVK_VSC_TO_VK_EX 3, MAPVK_VK_TO_VSC_EX 4.
// A scan code with the E0 prefix is 0xE0xx; 0 for a key the layout does not have
IMP(user32, MapVirtualKeyW) {
  u32 code = (u32)ARG(0), type = (u32)ARG(1);
  switch (type) {
  case 0: case 4: {
    // the generic shift, control and alt keys are the left ones
    u32 vk = code == 0x10 ? 0xA0 : code == 0x11 ? 0xA2 : code == 0x12 ? 0xA4 : code;
    int scan = input_scan_of_vk(vk); if (scan < 0) { RET(0); return; }
    RET(scan & 0x80 ? (type == 4 ? 0xE000u | (scan & 0x7F) : (u32)(scan & 0x7F)) : (u32)scan); return;
  }
  case 1: case 3: {
    u32 scan = (code & 0xFF00) == 0xE000 ? (code & 0x7F) | 0x80 : code & 0xFF; if (scan > 0xFF) { RET(0); return; }
    u32 vk = input_vk_of_scan(scan);
    if (type == 1 && (vk == 0xA0 || vk == 0xA1 || vk == 0xA2 || vk == 0xA3 || vk == 0xA4 || vk == 0xA5)) vk = message_vk(scan);   // VSC_TO_VK: the generic ones
    RET(vk); return;
  }
  case 2: { int scan = input_scan_of_vk(code); u32 ch = scan < 0 ? 0 : input_char_of((u32)scan, 0, 0); RET(ch >= 'a' && ch <= 'z' ? ch - 32 : ch); return; }   // unshifted, letters upper-case
  default: RET(0); return;
  }
}
IMP(user32, MapVirtualKeyA) { imp_user32_MapVirtualKeyW(c); }   // (its characters are ASCII)
// (virtual key, scan code, BYTE[256] key state, buffer, its size, flags): the character the key makes with that
// state's Shift, Ctrl and Caps Lock (a US keyboard: no dead keys); 1 when there is one, else 0. A key going up (the
// scan code's 0x8000) makes none.
IMP(user32, ToUnicode) {
  u32 vk = (u32)ARG(0) & 0xFF; const u8 *ks = (const u8 *)GP(ARG(2)); u64 to = ARG(3); s32 n = (s32)ARG(4);
  int scan = input_scan_of_vk(vk == 0x10 ? 0xA0 : vk == 0x11 ? 0xA2 : vk == 0x12 ? 0xA4 : vk);
  if (scan < 0 || ((u32)ARG(1) & 0x8000) || !ks || n <= 0) { RET(0); return; }
  int shift = (ks[0x10] | ks[0xA0] | ks[0xA1]) & 0x80, ctrl = (ks[0x11] | ks[0xA2] | ks[0xA3]) & 0x80;
  if ((ks[0x14] & 1) && vk >= 'A' && vk <= 'Z') shift = !shift;   // Caps Lock: letters only
  u32 ch = input_char_of((u32)scan, shift != 0, ctrl != 0);
  if (!ch) { RET(0); return; }
  M16(to) = (u16)ch; if (n > 1) M16(to + 2) = 0;
  RET(1);
}
// The two raw input devices (RAWINPUTDEVICELIST: the device, its type; 16 bytes): the mouse and the keyboard
IMP(user32, GetRawInputDeviceList) { // (list or 0, &count, its size)
  u64 list = ARG(0), count = ARG(1);
  if ((u32)ARG(2) != 16 || !count) { SET_LAST_ERROR(87); RET(~0u); return; }
  if (!list) { M32(count) = 2; RET(0); return; }
  if (M32(count) < 2) { M32(count) = 2; SET_LAST_ERROR(122); RET(~0u); return; }
  M64(list) = HDEVICE_MOUSE; M64(list + 8) = RIM_TYPEMOUSE; M64(list + 16) = HDEVICE_KEYBOARD; M64(list + 24) = RIM_TYPEKEYBOARD;
  RET(2);
}
// (device, RIDI_DEVICENAME 0x20000007 or RIDI_DEVICEINFO 0x2000000b, buffer or 0, &size): the name (characters, with
// its terminator; wide ones for the W form) of a HID device with no vendor, or RID_DEVICE_INFO (32 bytes: size, type, then the mouse's id,
// buttons, sample rate and horizontal wheel, or the keyboard's type, subtype, mode, function keys, indicators, keys)
static void raw_device_info(Cpu *c, int wide) {
  u64 h = ARG(0), to = ARG(2), size = ARG(3); u32 cmd = (u32)ARG(1);
  if (h != HDEVICE_MOUSE && h != HDEVICE_KEYBOARD) { SET_LAST_ERROR(6); RET(~0u); return; }
  if (!size) { SET_LAST_ERROR(998); RET(~0u); return; }
  if (cmd == 0x20000007) {
    const char *name = h == HDEVICE_MOUSE ? "\\\\?\\HID#VID_0000&PID_0000&MI_01#7&0&0&0000#{378de44c-56ef-11d1-bc8c-00a0c91405dd}"
                                          : "\\\\?\\HID#VID_0000&PID_0000&MI_00#7&0&0&0000#{884b96c3-56ef-11d1-bc8c-00a0c91405dd}";
    u32 need = (u32)strlen(name) + 1;
    if (!to) { M32(size) = need; RET(0); return; }
    if (M32(size) < need) { M32(size) = need; SET_LAST_ERROR(122); RET(~0u); return; }
    if (wide) put_wide(to, name, need); else memcpy(GSTR(to), name, need);
    RET(need); return;
  }
  if (cmd == 0x2000000b) {
    if (!to) { M32(size) = 32; RET(0); return; }
    if (M32(size) < 32) { M32(size) = 32; SET_LAST_ERROR(122); RET(~0u); return; }
    u32 d[8] = {32, h == HDEVICE_MOUSE ? RIM_TYPEMOUSE : RIM_TYPEKEYBOARD};
    if (h == HDEVICE_MOUSE) { d[2] = 0x100; d[3] = 5; }   // WHEELMOUSE_HID_HARDWARE, five buttons
    else { d[2] = 4; d[3] = 0; d[4] = 1; d[5] = 12; d[6] = 3; d[7] = 101; }   // the enhanced 101-key keyboard: 12 function keys, 3 lights
    memcpy((void *)GP(to), d, 32); RET(32); return;
  }
  SET_LAST_ERROR(87); RET(~0u);
}
IMP(user32, GetRawInputDeviceInfoA) { raw_device_info(c, 0); }
IMP(user32, GetRawInputDeviceInfoW) { raw_device_info(c, 1); }

// ---- what a window keeps besides rt/gdk/window.c's: its properties (SetProp: a name, or an atom below 0x10000,
// and a pointer-sized value). Names are matched without regard to case, as atoms are. ----
void imp_user32_IsWindow(Cpu *c);
static int is_window(Cpu *c, u64 h) { u64 a = R[RCX], r = R[RAX]; R[RCX] = h; imp_user32_IsWindow(c); int yes = R[RAX] != 0; R[RCX] = a; R[RAX] = r; return yes; }
typedef struct { u64 hwnd, value; u32 atom; char name[64]; } Prop;
static Prop *props; static u32 prop_count, prop_cap;
static pthread_mutex_t prop_lock = PTHREAD_MUTEX_INITIALIZER;
static Prop *prop_find(u64 hwnd, u64 key, u32 *atom, char *name) { // key: an atom, or a UTF-16 name
  *atom = 0; name[0] = 0;
  if (key < 0x10000) *atom = (u32)key;
  else { u32 i = 0; for (const wchar16 *w = GWSTR(key); w[i] && i < 63; i++) name[i] = (char)tolower(w[i] < 0x80 ? w[i] : '?'); name[i] = 0; }
  for (u32 i = 0; i < prop_count; i++) if (props[i].hwnd == hwnd && props[i].atom == *atom && !strcmp(props[i].name, name)) return &props[i];
  return 0;
}
IMP(user32, SetPropW) { // (window, name, value)
  if (!is_window(c, ARG(0))) { SET_LAST_ERROR(1400); RET(0); return; }   // ERROR_INVALID_WINDOW_HANDLE
  u32 atom; char name[64];
  pthread_mutex_lock(&prop_lock);
  Prop *p = prop_find(ARG(0), ARG(1), &atom, name);
  if (!p) {
    if (prop_count == prop_cap) { prop_cap = prop_cap ? 2 * prop_cap : 16; props = realloc(props, prop_cap * sizeof *props); }
    p = &props[prop_count++]; p->hwnd = ARG(0); p->atom = atom; strcpy(p->name, name);
  }
  p->value = ARG(2);
  pthread_mutex_unlock(&prop_lock);
  RET(1);
}
IMP(user32, GetPropW) { u32 atom; char name[64]; pthread_mutex_lock(&prop_lock); Prop *p = prop_find(ARG(0), ARG(1), &atom, name); RET(p ? p->value : 0); pthread_mutex_unlock(&prop_lock); }
IMP(user32, RemovePropW) { // the value it had, and the property gone
  u32 atom; char name[64]; pthread_mutex_lock(&prop_lock);
  Prop *p = prop_find(ARG(0), ARG(1), &atom, name);
  RET(p ? p->value : 0); if (p) *p = props[--prop_count];
  pthread_mutex_unlock(&prop_lock);
}
// (procedure, window, message, wParam, lParam): the procedure called as the window's would be
IMP(user32, CallWindowProcW) { RET(ARG(0) ? rt_guest_call(c, ARG(0), ARG(1), ARG(2), ARG(3), ARG(4)) : 0); }
IMP(user32, CallWindowProcA) { RET(ARG(0) ? rt_guest_call(c, ARG(0), ARG(1), ARG(2), ARG(3), ARG(4)) : 0); }
// Messages registered by name: each name its own number from 0xC000 up, the same for every call
static char *message_names[256]; static u32 message_count;
static u32 register_message(Cpu *c, char *name) {
  if (!name[0]) { free(name); SET_LAST_ERROR(87); return 0; }
  pthread_mutex_lock(&prop_lock);
  u32 i = 0; while (i < message_count && strcasecmp(message_names[i], name)) i++;
  if (i == message_count && message_count < 256) message_names[message_count++] = name; else free(name);
  pthread_mutex_unlock(&prop_lock);
  return i < 256 ? 0xC000 + 0x400 + i : 0;   // (above the classes' atoms, rt/gdk/window.c)
}
IMP(user32, RegisterWindowMessageA) { RET(register_message(c, strdup(GSTR(ARG(0))))); }
IMP(user32, RegisterWindowMessageW) { RET(register_message(c, rt_narrow(GWSTR(ARG(0))))); }
// Clipboard formats registered by name: numbers from the same table as the messages' (Windows' atoms)
IMP(user32, RegisterClipboardFormatW) { RET(register_message(c, rt_narrow(GWSTR(ARG(0))))); }
IMP(user32, GetMenu) { RET(0); }   // (window): no window here has a menu
// (window, revert): nor a window menu (the system menu), which a window drawn in a page has no title bar to open: 0,
// as for a window without one
IMP(user32, GetSystemMenu) { RET(0); }
// (RECT *, POINT by value: x in the low half, y in the high): inside means left <= x < right, top <= y < bottom
IMP(user32, PtInRect) {
  u64 r = ARG(0); s32 x = (s32)ARG(1), y = (s32)(ARG(1) >> 32);
  RET(r && x >= (s32)M32(r) && x < (s32)M32(r + 8) && y >= (s32)M32(r + 4) && y < (s32)M32(r + 12));
}
// (RECT *out, RECT *a, RECT *b): the rectangle both cover, or an empty one (all zero) and FALSE when they share none
IMP(user32, SetRect) { u64 r = ARG(0); if (!r) { RET(0); return; } for (int i = 0; i < 4; i++) M32(r + 4 * i) = (u32)ARG(1 + i); RET(1); }   // (RECT *, left, top, right, bottom)
IMP(user32, IntersectRect) {
  u64 o = ARG(0), a = ARG(1), b = ARG(2); if (!o || !a || !b) { RET(0); return; }
  s32 r[4];
  for (int i = 0; i < 4; i++) { s32 p = (s32)M32(a + 4 * i), q = (s32)M32(b + 4 * i); r[i] = i < 2 ? (p > q ? p : q) : (p < q ? p : q); }
  int some = r[0] < r[2] && r[1] < r[3];
  for (int i = 0; i < 4; i++) M32(o + 4 * i) = some ? (u32)r[i] : 0;
  RET(some);
}
// SetClassLongPtr(window, index, value): the class's icons, cursor and background brush (GCLP_HICON -14, GCLP_HICONSM
// -34, GCLP_HCURSOR -12, GCLP_HBRBACKGROUND -10), which nothing draws: kept by window (the classes of rt/gdk/window.c
// keep their procedure only); the value before, or 0
typedef struct { u64 hwnd; s32 index; u64 value; } ClassLong;
static ClassLong class_longs[64]; static u32 class_long_count;
static void set_class_long(Cpu *c) {
  s32 i = (s32)ARG(1);
  if (!is_window(c, ARG(0))) { SET_LAST_ERROR(1400); RET(0); return; }
  if (i != -14 && i != -34 && i != -12 && i != -10) { SET_LAST_ERROR(1413); RET(0); return; }   // ERROR_INVALID_INDEX
  pthread_mutex_lock(&prop_lock);
  u32 k = 0; while (k < class_long_count && (class_longs[k].hwnd != ARG(0) || class_longs[k].index != i)) k++;
  u64 old = k < class_long_count ? class_longs[k].value : 0;
  if (k == class_long_count && k < 64) { class_longs[k].hwnd = ARG(0); class_longs[k].index = i; class_long_count++; }
  if (k < 64) class_longs[k].value = ARG(2);
  pthread_mutex_unlock(&prop_lock);
  RET(old);
}
IMP(user32, SetClassLongPtrA) { set_class_long(c); }
IMP(user32, GetClassLongPtrW) { // (window, index): what was set, or 0: a class keeps no more than its procedure, which is the window's (GCLP_WNDPROC -24)
  s32 i = (s32)ARG(1); u64 v = 0;
  if (!is_window(c, ARG(0))) { SET_LAST_ERROR(1400); RET(0); return; }
  if (i == -24) { R[RDX] = (u64)-4; imp_user32_GetWindowLongPtrW(c); return; }
  pthread_mutex_lock(&prop_lock);
  for (u32 k = 0; k < class_long_count; k++) if (class_longs[k].hwnd == ARG(0) && class_longs[k].index == i) v = class_longs[k].value;
  pthread_mutex_unlock(&prop_lock);
  RET(v);
}
// OLE drag and drop: a window's drop target is kept (and held: IUnknown's AddRef) until it is revoked; nothing is ever
// dragged onto a window here
static struct { u64 hwnd, target; } drop_targets[16];
IMP(ole32, RegisterDragDrop) { // (window, IDropTarget *)
  if (!ARG(1)) { RET(E_INVALIDARG); return; }
  if (!is_window(c, ARG(0))) { RET(0x80040102u); return; }   // DRAGDROP_E_INVALIDHWND
  u64 h = ARG(0), t = ARG(1); int k = -1;
  for (int i = 0; i < 16; i++) { if (drop_targets[i].hwnd == h) { RET(0x80040101u); return; } if (k < 0 && !drop_targets[i].hwnd) k = i; }   // DRAGDROP_E_ALREADYREGISTERED
  if (k < 0) { RET(0x8007000Eu); return; }   // E_OUTOFMEMORY
  drop_targets[k].hwnd = h; drop_targets[k].target = t;
  rt_guest_call(c, MP(MP(t) + 8), t, 0, 0, 0);   // AddRef
  RET(0);
}
IMP(ole32, RevokeDragDrop) { // (window): the target released
  for (int i = 0; i < 16; i++) if (drop_targets[i].hwnd == ARG(0) && ARG(0)) {
    u64 t = drop_targets[i].target; drop_targets[i].hwnd = drop_targets[i].target = 0;
    rt_guest_call(c, MP(MP(t) + 16), t, 0, 0, 0);   // Release
    RET(0); return;
  }
  RET(0x80040100u);   // DRAGDROP_E_NOTREGISTERED
}

// ---- resources: EnumResourceNames walks the .rsrc of a lifted image (its headers are not loaded: the directory's
// place is read from the image's file) ----
static u32 up16(u32 ch) { return ch >= 'a' && ch <= 'z' ? ch - 32 : ch; }
static u32 resource_dir(const ModuleDef *m) {
  u8 h[1024];
  if (host_read_file(m->name, (u32)strlen(m->name), 0, sizeof h, (u64)(uptr)h) != sizeof h) return 0;
  u32 pe; memcpy(&pe, h + 0x3C, 4);
  if (pe > sizeof h - 0x100 || memcmp(h + pe, "PE\0\0", 4)) return 0;
  u16 magic; memcpy(&magic, h + pe + 24, 2);
  u32 rva; memcpy(&rva, h + pe + 24 + (magic == 0x20B ? 112 : 96) + 8 * 2, 4);   // data directory 2, after a PE32+ or PE32 optional header's fields
  return rva;
}
// (module, type, callback, parameter): the callback (module, type, name, parameter) for each name of the type,
// until it returns FALSE. A name that is a string is given as a copy with its terminator, an id as itself
IMP(kernel32, EnumResourceNamesW) {
  const ModuleDef *m = ARG(0) ? rt_module_of(ARG(0)) : &rt_modules[0];
  u32 rva = m ? resource_dir(m) : 0;
  if (!rva) { SET_LAST_ERROR(1812); RET(0); return; }   // ERROR_RESOURCE_DATA_NOT_FOUND
  u64 root = m->base + rva, type = ARG(1), dir = 0;
  u16 named = M16(root + 12), ids = M16(root + 14);
  for (u32 i = 0; i < (u32)named + ids && !dir; i++) {
    u32 name = M32(root + 16 + 8 * i), off = M32(root + 16 + 8 * i + 4);
    if (!(off >> 31)) continue;
    int same;
    if (i < named) {
      if (type < 0x10000) continue;
      u64 s = root + (name & 0x7FFFFFFF); u16 n = M16(s); const wchar16 *t = GWSTR(type);
      same = rt_wcslen(t) == n; for (u16 k = 0; k < n && same; k++) same = up16(t[k]) == up16(M16(s + 2 + 2 * k));
    } else same = type < 0x10000 && name == (u32)type;
    if (same) dir = root + (off & 0x7FFFFFFF);
  }
  if (!dir) { SET_LAST_ERROR(1813); RET(0); return; }   // ERROR_RESOURCE_TYPE_NOT_FOUND
  named = M16(dir + 12); ids = M16(dir + 14);
  for (u32 i = 0; i < (u32)named + ids; i++) {
    u32 name = M32(dir + 16 + 8 * i); u64 arg = name, copy = 0;
    if (i < named) { u64 s = root + (name & 0x7FFFFFFF); u16 n = M16(s); copy = (uptr)calloc(n + 1, 2); memcpy((void *)GP(copy), (void *)GP(s + 2), 2ull * n); arg = copy; }
    u64 more = rt_guest_call(c, ARG(2), ARG(0) ? ARG(0) : m->base, type, arg, ARG(3));
    free((void *)GP(copy));
    if (!(u32)more) break;
  }
  RET(1);
}

// (module or 0, name, type): the resource's entry in the first language it has (IMAGE_RESOURCE_DATA_ENTRY: where its bytes are, from
// the module's start, and how many). A name is a text or a number: a pointer below 0x10000, or "#n"
static u32 resource_find(u64 root, u64 dir, u64 want) { // the entry's offset (its high bit: a folder), or 0
  u16 named = M16(dir + 12), ids = M16(dir + 14); u32 id = 0;
  if (want < 0x10000) id = (u32)want; else if (M16(want) == '#') for (u64 p = want + 2; M16(p) >= '0' && M16(p) <= '9'; p += 2) id = id * 10 + M16(p) - '0';
  int number = want < 0x10000 || M16(want) == '#';
  for (u32 i = number ? named : 0; i < (number ? (u32)named + ids : named); i++) {
    u32 name = M32(dir + 16 + 8 * i), off = M32(dir + 16 + 8 * i + 4);
    if (number) { if (name == id) return off; continue; }
    u64 s = root + (name & 0x7FFFFFFF); u16 n = M16(s); const wchar16 *t = GWSTR(want); int same = rt_wcslen(t) == n;
    for (u16 k = 0; k < n && same; k++) same = up16(t[k]) == up16(M16(s + 2 + 2 * k));
    if (same) return off;
  }
  return 0;
}
IMP(kernel32, FindResourceW) {
  const ModuleDef *m = ARG(0) ? rt_module_of(ARG(0)) : &rt_modules[0]; u32 rva = m ? resource_dir(m) : 0;
  if (!rva) { SET_LAST_ERROR(1812); RET(0); return; }   // ERROR_RESOURCE_DATA_NOT_FOUND
  u64 root = m->base + rva; u32 o = resource_find(root, root, ARG(2));
  if (!(o >> 31)) { SET_LAST_ERROR(1813); RET(0); return; }
  o = resource_find(root, root + (o & 0x7FFFFFFF), ARG(1));
  if (!(o >> 31)) { SET_LAST_ERROR(1814); RET(0); return; }   // ERROR_RESOURCE_NAME_NOT_FOUND
  u64 langs = root + (o & 0x7FFFFFFF); o = M16(langs + 12) + M16(langs + 14) ? M32(langs + 20) : 1u << 31;
  if (o >> 31) { SET_LAST_ERROR(1815); RET(0); return; }      // ERROR_RESOURCE_LANG_NOT_FOUND
  RET(root + o);
}
IMP(kernel32, LoadResource) { const ModuleDef *m = ARG(0) ? rt_module_of(ARG(0)) : &rt_modules[0]; if (!m || !ARG(1)) { SET_LAST_ERROR(1812); RET(0); return; } RET(m->base + M32(ARG(1))); }   // (module, entry): the bytes
IMP(kernel32, LockResource) { RET(ARG(0)); }
// (module, name): a bitmap of the program's resources (RT_BITMAP 2). The answer for one that is not there; one that is
// there is not made here, which is said
IMP(user32, LoadBitmapA) {
  u64 name = ARG(1), wide = name; if (name >= 0x10000) { size_t n = strlen(GSTR(name)); wchar16 *w = calloc(n + 1, 2); for (size_t i = 0; i < n; i++) w[i] = (u8)GSTR(name)[i]; wide = (uptr)w; }
  R[RDX] = wide; R[8] = 2; imp_kernel32_FindResourceW(c); if (wide != name) free((void *)GP(wide));
  static int told; if (R[RAX] && !told++) rt_log("user32: LoadBitmapA: the program's bitmap is not made here");
  RET(0);
}
IMP(kernel32, SizeofResource) { if (!ARG(1)) { SET_LAST_ERROR(1812); RET(0); return; } RET(M32(ARG(1) + 4)); }

// ---- the version of Windows: 10.0, build 19045, a workstation. One version everywhere: GetVersion(Ex),
// RtlGetVersion, VerifyVersionInfo, the PEB's fields (rt_peb_version) and the base's registry (CurrentMajorVersionNumber,
// CurrentMinorVersionNumber, CurrentBuildNumber) ----
enum { WIN_MAJOR = 10, WIN_MINOR = 0, WIN_BUILD = 19045 };
// VerSetConditionMask(mask, type bit, condition): the condition in the type's three bits (the highest type given)
IMP(kernel32, VerSetConditionMask) {
  u64 mask = ARG(0); u32 type = (u32)ARG(1); u64 cond = (u8)ARG(2) & 7;
  if (!type || !cond) { RET(mask); return; }
  int k = 7; while (k > 0 && !(type & (1u << k))) k--;
  RET(mask | cond << (3 * k));
}
static int version_holds(u64 have, u64 want, u32 cond) { // VER_EQUAL 1, GREATER 2, GREATER_EQUAL 3, LESS 4, LESS_EQUAL 5, AND 6, OR 7
  switch (cond) {
  case 1: return have == want; case 2: return have > want; case 3: return have >= want;
  case 4: return have < want; case 5: return have <= want; case 6: return (have & want) != 0; case 7: return (have | want) != 0;
  default: return 0;
  }
}
// (OSVERSIONINFOEX *, type mask, condition mask): major (+4), minor (+8), build (+12), platform (+16), then the service
// pack's name (chars bytes, not looked at) and after it the service pack's major and minor (+0, +2), suite (+4) and
// product type (+6). The version is compared as one number (major, minor, service pack major, minor): its parts after
// the first that differs are not looked at.
static void verify_version(Cpu *c, u32 chars) {
  u64 v = ARG(0), sp = v + 20 + chars, cm = ARG(2); u32 tm = (u32)ARG(1);
  if (!tm || !cm) { SET_LAST_ERROR(160); RET(0); return; }   // ERROR_BAD_ARGUMENTS
  static const u32 have[8] = {WIN_MINOR, WIN_MAJOR, WIN_BUILD, 2, 0, 0, 0x100, 1};   // minor, major, build, platform, SP minor, SP major, suite (VER_SUITE_SINGLEUSERTS), VER_NT_WORKSTATION
  u64 want[8] = {M32(v + 8), M32(v + 4), M32(v + 12), M32(v + 16), M16(sp + 2), M16(sp), M16(sp + 4), M8(sp + 6)};
  int ok = 1;
  static const int order[4] = {1, 0, 5, 4};   // major, minor, SP major, SP minor
  for (int i = 0; i < 4 && ok; i++) {
    int k = order[i]; if (!(tm & (1u << k))) continue;
    u32 cond = (u32)(cm >> (3 * k)) & 7;
    ok = version_holds(have[k], want[k], cond);
    if (have[k] != want[k] && cond != 1) break;   // decided by this part
  }
  for (int k = 2; k < 8 && ok; k++) if (k == 2 || k == 3 || k >= 6) if (tm & (1u << k)) {
    u32 cond = (u32)(cm >> (3 * k)) & 7;
    ok = k == 6 ? (cond == 6 ? (have[6] & want[6]) == want[6] : (have[6] & want[6]) != 0) : version_holds(have[k], want[k], cond);   // suites: VER_AND all, VER_OR any
  }
  if (!ok) SET_LAST_ERROR(1150);   // ERROR_OLD_WIN_VERSION
  RET(ok);
}
IMP(kernel32, VerifyVersionInfoA) { verify_version(c, 128); }
IMP(kernel32, VerifyVersionInfoW) { verify_version(c, 256); }
// GetVersionEx(OSVERSIONINFO *, or OSVERSIONINFOEX * by its size): the system as Windows 10 tells an app whose
// manifest names it (one that does not is told 6.2, build 9200: not modelled). No service pack; the A form is 148 or
// 156 bytes, the W form 276 or 284. RtlGetVersion (RTL_OSVERSIONINFOW or its EX form) tells every app the same
static void version_ex(Cpu *c, u32 chars, int rtl) {
  u64 p = ARG(0); u32 size = M32(p), small = 20 + chars, big = small + 8;
  if (!rtl && size != small && size != big) { SET_LAST_ERROR(122); RET(0); return; }   // ERROR_INSUFFICIENT_BUFFER
  // RtlGetVersion takes any size: it writes the version and an empty name, and the rest only for the EX form's own size
  // (measured on Windows 11, build 26200, with sizes 0 to 284). Metro Exodus gives it the A form's 156
  if (rtl) { memset((void *)GP(p + 4), 0, 18); if (size == big) memset((void *)GP(p + small), 0, 7); }
  else memset((void *)GP(p + 4), 0, (size == big ? big : small) - 4);
  M32(p + 4) = WIN_MAJOR; M32(p + 8) = WIN_MINOR; M32(p + 12) = WIN_BUILD; M32(p + 16) = 2;   // VER_PLATFORM_WIN32_NT
  if (size == big) { M16(p + small + 4) = 0x100; M8(p + small + 6) = 1; }   // VER_SUITE_SINGLEUSERTS, VER_NT_WORKSTATION
  RET(rtl ? 0 : 1);
}
IMP(kernel32, GetVersionExA) { version_ex(c, 128, 0); }
IMP(kernel32, GetVersionExW) { version_ex(c, 256, 0); }
IMP(ntdll, RtlGetVersion) { version_ex(c, 256, 1); }
// the major and minor versions in the low word, the build in the high one
IMP(kernel32, GetVersion) { RET(WIN_MAJOR | WIN_MINOR << 8 | (u32)WIN_BUILD << 16); }
// the PEB's OSMajorVersion (+0x118), OSMinorVersion (+0x11C), OSBuildNumber (+0x120) and OSPlatformId (+0x124), which
// some code reads instead of asking (rt/process.c calls it when it makes the PEB)
void rt_peb_version(u64 peb) { M32(peb + 0x118) = WIN_MAJOR; M32(peb + 0x11C) = WIN_MINOR; M16(peb + 0x120) = WIN_BUILD; M32(peb + 0x124) = 2; }
// ---- what a C runtime of the 2010s asks at its start (Bink's, statically linked): a heap's settings, and the
// count of handles, which Windows NT does not limit ----
// HeapSetInformation(heap, class, info, bytes): TRUE. The classes (the low-fragmentation heap, ending the process
// on a corrupted heap) change nothing here
IMP(kernel32, HeapSetInformation) { RET(1); }
// mscoree.dll's _CorDllMain(module, reason, reserved): the start of a DLL built with /clr, native and managed code in one.
// It calls the native start that the DLL's CLR header names (COMIMAGE_FLAGS_NATIVE_ENTRYPOINT 0x10, its RVA at +20). There
// is no .NET runtime here: a DLL with managed code to start with fails to load, and one whose native code calls a managed
// function stops there
IMP(mscoree, _CorDllMain) {
  u64 m = ARG(0), pe = m + M32(m + 60); u32 clr = M32(pe + 24 + 112 + 14 * 8);
  if (!clr || !(M32(m + clr + 16) & 0x10)) { rt_log("mscoree: a DLL of managed code: there is no .NET runtime here"); RET(0); return; }
  u32 start = M32(m + clr + 20); RET(start ? rt_guest_call(c, m + start, m, ARG(1), ARG(2), 0) : 1);
}
IMP(kernel32, HeapCompact) { RET(16u << 20); }   // the largest free block: there is always room for one more
IMP(kernel32, SetProcessWorkingSetSize) { RET(1); }
IMP(kernel32, ProcessIdToSessionId) { M32(ARG(1)) = 1; RET(1); }   // the first person signed in; services are in session 0
// MEMORYSTATUS (56 bytes), the older question: GlobalMemoryStatusEx's numbers without its last one
IMP(kernel32, GlobalMemoryStatus) {
  u64 p = ARG(0); M32(p) = 56; M32(p + 4) = 25; M64(p + 8) = 8ull << 30; M64(p + 16) = 6ull << 30; M64(p + 24) = 16ull << 30; M64(p + 32) = 14ull << 30;
  M64(p + 40) = 0x7FFFFFFE0000ull; M64(p + 48) = 0x7FFF00000000ull;
}
// SetHandleCount(count): the count asked for, as Windows NT answers
IMP(kernel32, SetHandleCount) { RET(ARG(0)); }

// ---- where the user is: the United States (GEOID 244), as the locale (en-US) says ----
// GetUserGeoID(GEOCLASS_NATION 16 or GEOCLASS_REGION 14): the nation is 244; a region is not set (GEOID_NOT_AVAILABLE)
IMP(kernel32, GetUserGeoID) { RET((u32)ARG(0) == 16 ? 244 : 0xFFFFFFFFu); }
// GetGeoInfo(location, GEOTYPE, data, characters, language): the location's text of that type, with its terminator,
// or the characters it needs when `characters` is 0. Only 244 is known (ERROR_INVALID_PARAMETER for another); a type
// not kept here is ERROR_INVALID_FLAGS
static const char *geo_info(u32 type) {
  switch (type) {
  case 1: return "244";                        // GEO_NATION
  case 4: return "US";                         // GEO_ISO2
  case 5: return "USA";                        // GEO_ISO3
  case 6: return "en-US";                      // GEO_RFC1766
  case 7: return "1033";                       // GEO_LCID
  case 8: return "United States";              // GEO_FRIENDLYNAME
  case 9: return "United States of America";   // GEO_OFFICIALNAME
  case 12: return "840";                       // GEO_ISO_UN_NUMBER
  default: return 0;
  }
}
static void geo(Cpu *c, int wide) {
  const char *v = geo_info((u32)ARG(1)); u32 n = (u32)ARG(3);
  if ((u32)ARG(0) != 244) { SET_LAST_ERROR(87); RET(0); return; }
  if (!v) { SET_LAST_ERROR(1004); RET(0); return; }
  u32 need = (u32)strlen(v) + 1;
  if (!n) { RET(need); return; }
  if (n < need) { SET_LAST_ERROR(122); RET(0); return; }
  for (u32 i = 0; i < need; i++) { if (wide) M16(ARG(2) + 2 * i) = (u8)v[i]; else M8(ARG(2) + i) = (u8)v[i]; }
  RET(need);
}
IMP(kernel32, GetGeoInfoA) { geo(c, 0); }
IMP(kernel32, GetGeoInfoW) { geo(c, 1); }
// SetErrorMode(SEM_* flags): the mode before; nothing here shows a critical-error box to turn off
static u32 error_mode;
IMP(kernel32, SetErrorMode) { u32 old = error_mode; error_mode = (u32)ARG(0); RET(old); }
// SetThreadExecutionState(ES_* flags): the state before. A continuous state stays until another continuous one
// replaces it; the start is the system's and the display's, and the user's presence
static u32 execution_state = 1 | 2 | 4;
IMP(kernel32, SetThreadExecutionState) {
  u32 f = (u32)ARG(0), old = execution_state;
  if (!(execution_state & 0x80000000u) || (f & 0x80000000u)) execution_state = f;
  RET(old);
}

// ---- the machine ----
// The system's folder and Windows' own (GetSystemDirectoryW(buffer, size in characters)): the base's C:\WINDOWS\System32, as
// Windows writes it. Its length, or the size it needs with its terminator when the buffer is too small
static void folder(Cpu *c, const char *dir, int wide) {
  u32 n = (u32)strlen(dir);
  if (!ARG(0) || (u32)ARG(1) < n + 1) { RET(n + 1); return; }
  if (wide) put_wide(ARG(0), dir, n + 1); else strcpy(GSTR(ARG(0)), dir);
  RET(n);
}
IMP(kernel32, GetSystemDirectoryA) { folder(c, "C:\\WINDOWS\\system32", 0); }
IMP(kernel32, GetSystemDirectoryW) { folder(c, "C:\\WINDOWS\\system32", 1); }
IMP(kernel32, GetWindowsDirectoryA) { folder(c, "C:\\WINDOWS", 0); }
IMP(kernel32, GetWindowsDirectoryW) { folder(c, "C:\\WINDOWS", 1); }
// MEMORYSTATUSEX: 8 GB, most of it free; the 128 TB address space of 64-bit Windows
IMP(kernel32, GlobalMemoryStatusEx) {
  u64 p = ARG(0); if (M32(p) != 64) { SET_LAST_ERROR(87); RET(0); return; }
  M32(p + 4) = 25; M64(p + 8) = 8ull << 30; M64(p + 16) = 6ull << 30; M64(p + 24) = 16ull << 30; M64(p + 32) = 14ull << 30;
  M64(p + 40) = 0x7FFFFFFE0000ull; M64(p + 48) = 0x7FFF00000000ull; M64(p + 56) = 0;
  RET(1);
}
// (&kilobytes): the memory the firmware says is installed, the same 8 GB as GlobalMemoryStatusEx's total
IMP(kernel32, GetPhysicallyInstalledSystemMemory) {
  if (!ARG(0)) { SET_LAST_ERROR(87); RET(0); return; }
  M64(ARG(0)) = 8ull << 20; RET(1);
}
// (idle, kernel, user FILETIMEs): the time since the start as the user's, nothing idle or in the kernel
IMP(kernel32, GetSystemTimes) {
  u64 ft = rt_uptime_us() * 10;
  if (ARG(0)) M64(ARG(0)) = 0;
  if (ARG(1)) M64(ARG(1)) = 0;
  if (ARG(2)) M64(ARG(2)) = ft;
  RET(1);
}
IMP(kernel32, SetConsoleTextAttribute) { RET(1); }
IMP(kernel32, GetConsoleCP) { RET(65001); }   // as GetConsoleOutputCP (rt/files.c)
IMP(kernel32, SetConsoleCtrlHandler) { RET(1); }
IMP(kernel32, AttachConsole) { SET_LAST_ERROR(6); RET(0); }   // there is no parent console
// (buffer, &size): the user, "player" (the base's C:\Users\player); the size with the zero
IMP(advapi32, GetUserNameA) { u32 n = M32(ARG(1)); M32(ARG(1)) = 7; if (n < 7) { SET_LAST_ERROR(122); RET(0); return; } strcpy(GSTR(ARG(0)), "player"); RET(1); }
IMP(advapi32, GetUserNameW) { u32 n = M32(ARG(1)); M32(ARG(1)) = 7; if (n < 7) { SET_LAST_ERROR(122); RET(0); return; } put_wide(ARG(0), "player", 7); RET(1); }
// ---- security descriptors, as a program makes them for a pipe it serves (Crashpad's) ----
// ConvertStringSecurityDescriptorToSecurityDescriptorW(SDDL, revision 1, &descriptor, &size or 0): a self-relative
// descriptor in memory LocalFree gives back, with no owner, no group and no lists: this machine checks no access, so a
// list in the text would change nothing here. Another revision: ERROR_UNKNOWN_REVISION, as Wine answers
IMP(advapi32, ConvertStringSecurityDescriptorToSecurityDescriptorW) {
  if (!ARG(0) || !ARG(2)) { SET_LAST_ERROR(87); RET(0); return; }
  if ((u32)ARG(1) != 1) { SET_LAST_ERROR(1305); RET(0); return; }
  u8 *d = calloc(1, 20); d[0] = 1; d[3] = 0x80;   // SECURITY_DESCRIPTOR_RELATIVE: revision 1, SE_SELF_RELATIVE (0x8000)
  MP(ARG(2)) = (uptr)d; if (ARG(3)) M32(ARG(3)) = 20; RET(1);
}
// BuildExplicitAccessWithNameW(EXPLICIT_ACCESS_W *, trustee's name, access, ACCESS_MODE, inheritance): the structure
// filled in (48 bytes: the three numbers, then a TRUSTEE_W: no multiple trustee (+16, +24), TRUSTEE_IS_NAME (+28),
// TRUSTEE_IS_UNKNOWN (+32), the name (+40))
IMP(advapi32, BuildExplicitAccessWithNameW) {
  u64 e = ARG(0); if (!e) return;
  M32(e) = (u32)ARG(2); M32(e + 4) = (u32)ARG(3); M32(e + 8) = (u32)ARG(4); M32(e + 12) = 0;
  M64(e + 16) = 0; M32(e + 24) = 0; M32(e + 28) = 1; M32(e + 32) = 0; M32(e + 36) = 0; M64(e + 40) = ARG(1);
}
// BuildSecurityDescriptorW(owner, group, access entries' count and list, audit entries' count and list, old
// descriptor, &size, &descriptor): ERROR_SUCCESS and a descriptor as ConvertStringSecurityDescriptor's above, for the
// same reason; the size or the descriptor missing: ERROR_INVALID_PARAMETER
IMP(advapi32, BuildSecurityDescriptorW) {
  u64 size = ARG(7), out = ARG(8);
  if (!size || !out) { RET(87); return; }
  u8 *d = calloc(1, 20); d[0] = 1; d[3] = 0x80;
  MP(out) = (uptr)d; M32(size) = 20; RET(0);
}
// GetFileSecurityW(file, SECURITY_INFORMATION, descriptor, its room, &needed): a file's or folder's descriptor, as those above: no
// owner, no group, and with DACL_SECURITY_INFORMATION (4) no list of who may do what, so everyone may. Not enough room:
// ERROR_INSUFFICIENT_BUFFER and the size; no such file: ERROR_FILE_NOT_FOUND
IMP(advapi32, GetFileSecurityW) {
  char *n = ARG(0) ? rt_narrow(GWSTR(ARG(0))) : 0; int there = n && vfs_stat(n, 0); free(n);
  if (!there) { SET_LAST_ERROR(2); RET(0); return; }
  if (ARG(4)) M32(ARG(4)) = 20;
  if (!ARG(2) || (u32)ARG(3) < 20) { SET_LAST_ERROR(122); RET(0); return; }
  u8 *d = GP(ARG(2)); memset(d, 0, 20); d[0] = 1; d[2] = ARG(1) & 4 ? 4 : 0; d[3] = 0x80;   // (SE_DACL_PRESENT, SE_SELF_RELATIVE)
  RET(1);
}
// Privileges: the process's token can't be opened (ERROR_ACCESS_DENIED); a caller goes on without large pages
IMP(advapi32, OpenProcessToken) { SET_LAST_ERROR(5); RET(0); }
IMP(advapi32, LookupPrivilegeValueW) { SET_LAST_ERROR(1313); RET(0); }   // ERROR_NO_SUCH_PRIVILEGE
IMP(advapi32, AdjustTokenPrivileges) { SET_LAST_ERROR(6); RET(0); }
// (LUID *): a number no other call gets, as long as the program runs
IMP(advapi32, AllocateLocallyUniqueId) { static u64 next = 0x10000; if (!ARG(0)) { SET_LAST_ERROR(87); RET(0); return; } M64(ARG(0)) = __atomic_fetch_add(&next, 1, __ATOMIC_RELAXED); RET(1); }
// The system's event log: not here (RPC_S_SERVER_UNAVAILABLE), so there is no handle to write with
IMP(advapi32, RegisterEventSourceW) { SET_LAST_ERROR(1722); RET(0); }
IMP(advapi32, DeregisterEventSource) { SET_LAST_ERROR(6); RET(0); }
IMP(advapi32, ReportEventW) { SET_LAST_ERROR(6); RET(0); }
// Event tracing: providers register (a handle that writes nowhere); sessions and traces can't be started (access denied)
IMP(advapi32, EventRegister) { if (ARG(3)) M64(ARG(3)) = 0x45540001; RET(0); }   // (guid, callback, context, &handle)
IMP(advapi32, EventUnregister) { RET(0); }
IMP(advapi32, EventSetInformation) { RET(0); }
IMP(advapi32, EventWriteTransfer) { RET(0); }
IMP(advapi32, EventWrite) { RET(0); }
IMP(advapi32, StartTraceA) { RET(5); }
IMP(advapi32, StartTraceW) { RET(5); }
IMP(advapi32, ControlTraceA) { RET(4201); }   // ERROR_WMI_INSTANCE_NOT_FOUND
IMP(advapi32, ControlTraceW) { RET(4201); }
IMP(advapi32, EnableTraceEx2) { RET(5); }
IMP(advapi32, TraceSetInformation) { RET(5); }
IMP(advapi32, OpenTraceA) { RET(~0ull); }      // INVALID_PROCESSTRACE_HANDLE
IMP(advapi32, OpenTraceW) { RET(~0ull); }
IMP(advapi32, ProcessTrace) { RET(6); }
IMP(advapi32, CloseTrace) { RET(6); }

// ---- the user's folders: under C:\Users\player (the base's), by KNOWNFOLDERID (its first 32 bits) ----
static const char *known_folder(u32 id) {
  switch (id) {
  case 0x3EB685DB: return "C:\\Users\\player\\AppData\\Roaming";   // FOLDERID_RoamingAppData
  case 0xF1B32785: return "C:\\Users\\player\\AppData\\Local";     // FOLDERID_LocalAppData
  case 0xFDD39AD0: return "C:\\Users\\player\\Documents";          // FOLDERID_Documents
  case 0xB4BFCC3A: return "C:\\Users\\player\\Desktop";            // FOLDERID_Desktop
  case 0x5E6C858F: return "C:\\Users\\player";                     // FOLDERID_Profile
  case 0x4C5C32FF: return "C:\\Users\\player\\Saved Games";        // FOLDERID_SavedGames
  case 0x374DE290: return "C:\\Users\\player\\Downloads";          // FOLDERID_Downloads
  case 0x62AB5D82: return "C:\\ProgramData";                       // FOLDERID_ProgramData
  default: return 0;
  }
}
// SHCreateDirectoryExW(window, path, security): the folder, and the folders above it that are missing. 0;
// ERROR_ALREADY_EXISTS (183) when the folder was there; ERROR_BAD_PATHNAME (161) for a path that is not a full one;
// or the error a folder gave
IMP(shell32, SHCreateDirectoryExW) {
  char *p = rt_narrow(GWSTR(ARG(1))); u32 e = 0;
  for (char *q = p; *q; q++) if (*q == '/') *q = '\\';
  if (!(isalpha((u8)p[0]) && p[1] == ':' && p[2] == '\\')) { free(p); SET_LAST_ERROR(161); RET(161); return; }
  for (char *q = p + 3;; q++) {
    if (*q && *q != '\\') continue;
    char ch = *q; *q = 0;
    if (q[-1] != '\\') { e = vfs_mkdir(p); if (e && e != 183) { *q = ch; break; } }
    *q = ch; if (!ch) break;
  }
  free(p); SET_LAST_ERROR(e); RET(e);
}
IMP(kernel32, GetTempPathA) { const char *t = "T:\\"; u32 n = (u32)ARG(0); if (n <= strlen(t)) { RET(strlen(t) + 1); return; } strcpy(GSTR(ARG(1)), t); RET(strlen(t)); }
// A user's folder is there before any program asks for it: an app makes its own below it with CreateDirectoryW, which does
// not make the ones above
static void known_folder_made(const char *f) {
  char p[260]; for (const char *s = f; (s = strchr(s + 1, '\\'));) { snprintf(p, sizeof p, "%.*s", (int)(s - f), f); if (strlen(p) > 2) vfs_mkdir(p); }
  vfs_mkdir(f);
}
// (folder id, flags, token, &path): the path in memory CoTaskMemFree gives back
IMP(shell32, SHGetKnownFolderPath) {
  const char *f = known_folder(M32(ARG(0)));
  if (!f) { MP(ARG(3)) = 0; RET(0x80070002u); return; }   // HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)
  known_folder_made(f); MP(ARG(3)) = (uptr)rt_widen_guest(f); RET(0);
}
// (window, CSIDL with flags, token, flags, path[MAX_PATH]): the folders known_folder has, by their CSIDL, each there
// already, so CSIDL_FLAG_CREATE (0x8000) changes nothing
IMP(shell32, SHGetFolderPathW) {
  u32 id;
  switch ((u32)ARG(1) & 0xFF) {
  case 0x1A: id = 0x3EB685DB; break; case 0x1C: id = 0xF1B32785; break; case 0x05: id = 0xFDD39AD0; break;   // APPDATA, LOCAL_APPDATA, PERSONAL
  case 0x10: case 0x00: id = 0xB4BFCC3A; break; case 0x28: id = 0x5E6C858F; break; case 0x23: id = 0x62AB5D82; break;   // DESKTOPDIRECTORY, DESKTOP, PROFILE, COMMON_APPDATA
  default: M16(ARG(4)) = 0; RET(E_INVALIDARG); return;
  }
  const char *f = known_folder(id);
  known_folder_made(f);
  put_wide(ARG(4), f, 260); RET(0);
}
IMP(rpcrt4, UuidCreate) { // a random (version 4) UUID, as CoCreateGuid's: RPC_S_OK
  u64 g = ARG(0); for (int i = 0; i < 16; i++) M8(g + i) = (u8)rand();
  M8(g + 7) = (M8(g + 7) & 0x0F) | 0x40; M8(g + 8) = (M8(g + 8) & 0x3F) | 0x80;
  RET(0);
}
// OLE's start: COM's (rt/windows-x64/wic.c), for the thread; drag and drop and the clipboard need nothing more here
void imp_ole32_CoInitialize(Cpu *c); void imp_ole32_CoUninitialize(Cpu *c);
IMP(ole32, OleInitialize) { imp_ole32_CoInitialize(c); }   // (reserved): S_OK, or S_FALSE when it was already
IMP(ole32, OleUninitialize) { imp_ole32_CoUninitialize(c); }

// ---- shlwapi's SHRegGetUSValueA(subkey, name, type*, data*, size*, ignore HKCU, default data, its size): the value in
// HKEY_CURRENT_USER's subkey (unless told to ignore it), else in HKEY_LOCAL_MACHINE's (registry.c). If neither key is
// there, the error; if one is but not the value, the default data (as much as fits) when some is given, else the
// error (as Wine's shlwapi answers) ----
u32 rt_registry_query(const char *path, const char *name, u64 type, u64 data, u64 size, int *key_found);
IMP(shlwapi, SHRegGetUSValueA) {
  const char *sub = ARG(0) ? GSTR(ARG(0)) : "", *name = ARG(1) ? GSTR(ARG(1)) : "";
  u32 err = 2; int keys = 0;
  for (int i = (u32)ARG(5) ? 1 : 0; i < 2 && err; i++) {
    char path[1024]; int found; snprintf(path, sizeof path, "%s\\%s", i ? "HKEY_LOCAL_MACHINE" : "HKEY_CURRENT_USER", sub);
    err = rt_registry_query(path, name, ARG(2), ARG(3), ARG(4), &found); keys |= found;
  }
  u64 def = ARG(6); u32 def_size = (u32)ARG(7);
  if (err == 2 && keys && def && def_size && ARG(3) && ARG(4)) {
    u32 n = M32(ARG(4)) < def_size ? M32(ARG(4)) : def_size;
    memcpy((void *)GP(ARG(3)), (void *)GP(def), n); M32(ARG(4)) = n; err = 0;
  }
  RET(err);
}

// ---- ole32's CoGetMalloc(1, &IMalloc): CoTaskMemAlloc's memory as an object, the same for every caller ----
IMP(ole32, CoGetMalloc) {
  static const char *const names[] = {"QueryInterface", "AddRef", "Release", "Alloc", "Realloc", "Free", "GetSize", "DidAlloc", "HeapMinimize"};
  static u64 it[1]; if (!it[0]) it[0] = rt_com_vtable("ole32", "Malloc_", names, sizeof names / sizeof *names);
  if (!ARG(1)) { RET(E_INVALIDARG); return; }
  MP(ARG(1)) = (uptr)it; RET(0);
}
IMP(ole32, Malloc_QueryInterface) { // IUnknown, IMalloc (their GUIDs' bytes)
  static const u8 com[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46}; u64 id = ARG(1), out = ARG(2);
  int ok = (M8(id) == 0 || M8(id) == 2) && !memcmp((void *)GP(id + 1), com + 1, 15);
  MP(out) = ok ? ARG(0) : 0; RET(ok ? 0 : 0x80004002u);
}
IMP(ole32, Malloc_AddRef) { RET(2); }
IMP(ole32, Malloc_Release) { RET(1); }
IMP(ole32, Malloc_Alloc) { RET((uptr)malloc(ARG(1) ? ARG(1) : 1)); }
IMP(ole32, Malloc_Realloc) { // (block, size): size 0 frees it
  if (ARG(1) && !ARG(2)) { free((void *)GP(ARG(1))); RET(0); return; }
  RET((uptr)realloc((void *)GP(ARG(1)), ARG(2) ? ARG(2) : 1));
}
IMP(ole32, Malloc_Free) { free((void *)GP(ARG(1))); }
IMP(ole32, Malloc_GetSize) { RET(ARG(1) ? malloc_usable_size((void *)GP(ARG(1))) : (u64)-1); }
IMP(ole32, Malloc_DidAlloc) { RET((u32)-1); }   // (it cannot say)
IMP(ole32, Malloc_HeapMinimize) {}

// ---- shlwapi #12, SHCreateMemStream(bytes, size): an IStream on a copy of the bytes, growing as it is written ----
typedef struct { u64 vtbl; u32 magic, refs; u8 *data; u64 size, cap, pos; } MemStream;
#define MEMSTREAM 0x4D53544Du
static MemStream *memstream(u64 p) { MemStream *m = (MemStream *)GP(p); return p && m->magic == MEMSTREAM ? m : 0; }
static int memstream_fit(MemStream *m, u64 n) {
  if (n <= m->cap) return 1;
  u64 cap = m->cap ? m->cap : 256; while (cap < n) cap *= 2;
  u8 *d = realloc(m->data, cap); if (!d) return 0;
  memset(d + m->cap, 0, cap - m->cap); m->data = d; m->cap = cap; return 1;
}
IMP(shlwapi, SHCreateMemStream) {
  static const char *const names[] = {"QueryInterface", "AddRef", "Release", "Read", "Write", "Seek", "SetSize", "CopyTo", "Commit", "Revert", "LockRegion", "UnlockRegion", "Stat", "Clone"};
  static u64 vt; if (!vt) vt = rt_com_vtable("shlwapi", "MemStream_", names, sizeof names / sizeof *names);
  MemStream *m = calloc(1, sizeof *m); m->vtbl = vt; m->magic = MEMSTREAM; m->refs = 1;
  if (ARG(0) && ARG(1)) { memstream_fit(m, ARG(1) & 0xFFFFFFFFu); memcpy(m->data, (void *)GP(ARG(0)), (u32)ARG(1)); m->size = (u32)ARG(1); }
  RET((uptr)m);
}
ALIAS(shlwapi, "#12", SHCreateMemStream, 8);
IMP(shlwapi, MemStream_QueryInterface) { // IUnknown, IStream, ISequentialStream (their GUIDs' bytes)
  static const u8 known[3][16] = {{0, 0, 0, 0, 0, 0, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46}, {0x0C, 0, 0, 0, 0, 0, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46},
                                  {0x30, 0x3A, 0x73, 0x0C, 0x1C, 0x2A, 0xCE, 0x11, 0xAD, 0xE5, 0x00, 0xAA, 0x00, 0x44, 0x77, 0x3D}};
  u64 out = ARG(2); int ok = 0;
  for (int i = 0; i < 3; i++) if (!memcmp((void *)GP(ARG(1)), known[i], 16)) ok = 1;
  if (!ok) { if (out) MP(out) = 0; RET(0x80004002u); return; }   // E_NOINTERFACE
  memstream(ARG(0))->refs++; MP(out) = ARG(0); RET(0);
}
IMP(shlwapi, MemStream_AddRef) { MemStream *m = memstream(ARG(0)); RET(m ? ++m->refs : 0); }
IMP(shlwapi, MemStream_Release) { MemStream *m = memstream(ARG(0)); if (!m) { RET(0); return; } u32 n = --m->refs; if (!n) { m->magic = 0; free(m->data); free(m); } RET(n); }
IMP(shlwapi, MemStream_Read) { // (bytes, count, &read): S_FALSE when fewer were there
  MemStream *m = memstream(ARG(0)); u32 n = (u32)ARG(2), k = m->pos < m->size ? (u32)(m->size - m->pos < n ? m->size - m->pos : n) : 0;
  memcpy((void *)GP(ARG(1)), m->data + m->pos, k); m->pos += k; if (ARG(3)) M32(ARG(3)) = k; RET(k < n ? 1 : 0);
}
IMP(shlwapi, MemStream_Write) {
  MemStream *m = memstream(ARG(0)); u32 n = (u32)ARG(2);
  if (!memstream_fit(m, m->pos + n)) { RET(0x8007000Eu); return; }   // E_OUTOFMEMORY
  memcpy(m->data + m->pos, (void *)GP(ARG(1)), n); m->pos += n; if (m->pos > m->size) m->size = m->pos;
  if (ARG(3)) M32(ARG(3)) = n; RET(0);
}
IMP(shlwapi, MemStream_Seek) { // (offset, origin: set, current, end, &new position)
  MemStream *m = memstream(ARG(0)); s64 d = (s64)ARG(1); u32 how = (u32)ARG(2);
  s64 at = (how == 0 ? 0 : how == 1 ? (s64)m->pos : how == 2 ? (s64)m->size : -1) + d;
  if (how > 2) { RET(0x80030001u); return; }   // STG_E_INVALIDFUNCTION
  if (at < 0) { RET(0x80030019u); return; }    // STG_E_SEEKERROR
  m->pos = (u64)at; if (ARG(3)) M64(ARG(3)) = m->pos; RET(0);
}
IMP(shlwapi, MemStream_SetSize) {
  MemStream *m = memstream(ARG(0)); u64 n = ARG(1);
  if (!memstream_fit(m, n)) { RET(0x8007000Eu); return; }
  if (n < m->size) memset(m->data + n, 0, m->size - n);
  m->size = n; RET(0);
}
IMP(shlwapi, MemStream_CopyTo) { RET(E_NOTIMPL); }
IMP(shlwapi, MemStream_Commit) { RET(0); }
IMP(shlwapi, MemStream_Revert) { RET(0); }
IMP(shlwapi, MemStream_LockRegion) { RET(0x80030001u); }
IMP(shlwapi, MemStream_UnlockRegion) { RET(0x80030001u); }
IMP(shlwapi, MemStream_Stat) { // STATSTG (80 bytes): no name, type STGTY_STREAM (+8), the size (+16)
  MemStream *m = memstream(ARG(0)); u64 s = ARG(1);
  memset((void *)GP(s), 0, 80); M32(s + 8) = 2; M64(s + 16) = m->size; RET(0);
}
IMP(shlwapi, MemStream_Clone) { if (ARG(1)) MP(ARG(1)) = 0; RET(E_NOTIMPL); }

// ---- jobs: a process can't be put in one (only the app's own process is there) ----
IMP(kernel32, CreateJobObjectW) { SET_LAST_ERROR(50); RET(0); }
IMP(kernel32, AssignProcessToJobObject) { SET_LAST_ERROR(6); RET(0); }
IMP(kernel32, SetInformationJobObject) { SET_LAST_ERROR(6); RET(0); }
IMP(kernel32, TerminateJobObject) { SET_LAST_ERROR(6); RET(0); }

// ---- times and the environment ----
// The environment is empty (GetEnvironmentVariableW finds nothing): its block is the two zeros that end it
IMP(kernel32, GetEnvironmentStringsW) { RET((uptr)calloc(1, 4)); }
IMP(kernel32, FreeEnvironmentStringsW) { free((void *)GP(ARG(0))); RET(1); }
IMP(kernel32, GetEnvironmentStrings) { RET((uptr)calloc(1, 4)); }
IMP(kernel32, FreeEnvironmentStringsA) { free((void *)GP(ARG(0))); RET(1); }
IMP(kernel32, SetEnvironmentVariableW) { RET(1); }   // accepted, not kept
IMP(kernel32, SetEnvironmentVariableA) { RET(1); }
IMP(kernel32, SetHandleInformation) { RET(1); }
IMP(kernel32, ReadConsoleW) { SET_LAST_ERROR(6); RET(0); }   // there is no console to read
IMP(kernel32, FreeLibraryAndExitThread) { rt_thread_exit(c, (u32)ARG(1)); }   // the library stays

// ---- what this machine does not have, answered as Windows answers when it is not there, so the caller's fallback
// runs: other processes, pipes, change notifications for folders, links, the
// thread pool's timers and waits, other threads' contexts and the toolhelp list of threads ----
IMP(kernel32, CreateProcessW) { char *n = ARG(1) ? rt_narrow(GWSTR(ARG(1))) : ARG(0) ? rt_narrow(GWSTR(ARG(0))) : strdup(""); rt_log("kernel32: CreateProcess \"%s\": other programs are not started", n); free(n); SET_LAST_ERROR(2); RET(0); }
IMP(kernel32, GetExitCodeProcess) { SET_LAST_ERROR(6); RET(0); }
IMP(kernel32, GetProcessIdOfThread) { RET(4); }
IMP(kernel32, InitializeProcThreadAttributeList) { if (ARG(3)) MP(ARG(3)) = 64; SET_LAST_ERROR(50); RET(0); }
IMP(kernel32, UpdateProcThreadAttribute) { SET_LAST_ERROR(50); RET(0); }
IMP(kernel32, DeleteProcThreadAttributeList) {}
IMP(kernel32, CreatePipe) { SET_LAST_ERROR(50); RET(0); }
// A named pipe's server end can be made: the handle of a pipe that no client ever opens, since no other process
// runs (Crashpad's client makes one for the handler it starts, and stops the app when it cannot). Waiting for a client
// on it does not end: an overlapped ConnectNamedPipe stays pending, a synchronous one fails at once
// (ERROR_NOT_SUPPORTED) rather than block the thread for ever; reads and writes find no client (ERROR_PIPE_LISTENING)
enum { PIPE_FD = -3 };
IMP(kernel32, CreateNamedPipeW) {   // (name, open mode, pipe mode, instances, out size, in size, timeout, security)
  Object *o = rt_object_new(OBJ_FILE); o->fd = PIPE_FD; if ((u32)ARG(1) & 0x40000000) o->modes = FILE_OVERLAPPED;
  char *n = rt_narrow(GWSTR(ARG(0))); snprintf(o->name, sizeof o->name, "%s", n); free(n);
  RET(rt_handle_new(o));
}
IMP(kernel32, ConnectNamedPipe) {   // (pipe, OVERLAPPED *)
  Object *o = rt_handle_get(ARG(0)); if (!o || o->type != OBJ_FILE || o->fd != PIPE_FD) { SET_LAST_ERROR(6); RET(0); return; }
  if (ARG(1)) MP(ARG(1)) = 0x103;   // STATUS_PENDING, which GetOverlappedResult reads
  SET_LAST_ERROR(ARG(1) ? 997 : 50); RET(0);   // ERROR_IO_PENDING, ERROR_NOT_SUPPORTED
}
// (pipe, buffer, size, &read, &available, &left): a named pipe with no client, ERROR_BAD_PIPE (Wine's answer for a
// pipe still listening); any other handle is no pipe (anonymous ones are never made: CreatePipe above)
IMP(kernel32, PeekNamedPipe) {
  Object *o = rt_handle_get(ARG(0)); int named = o && o->type == OBJ_FILE && o->fd == PIPE_FD;
  SET_LAST_ERROR(named ? 230 : 6); RET(0);
}
IMP(kernel32, CancelIo) { SET_LAST_ERROR(6); RET(0); }
// no device answers a control code: ERROR_INVALID_FUNCTION, as a file system does for one it does not know
IMP(kernel32, DeviceIoControl) { SET_LAST_ERROR(1); RET(0); }
IMP(kernel32, ReadDirectoryChangesW) { SET_LAST_ERROR(50); RET(0); }
IMP(kernel32, ReadDirectoryChangesExW) { SET_LAST_ERROR(50); RET(0); }
IMP(kernel32, CreateSymbolicLinkW) { SET_LAST_ERROR(1314); RET(0); }   // ERROR_PRIVILEGE_NOT_HELD
IMP(kernel32, CreateHardLinkW) { SET_LAST_ERROR(50); RET(0); }
IMP(kernel32, OpenSemaphoreW) { SET_LAST_ERROR(2); RET(0); }   // no named semaphore of another process
IMP(kernel32, CreateThreadpoolTimer) { SET_LAST_ERROR(50); RET(0); }
IMP(kernel32, SetThreadpoolTimer) {}
IMP(kernel32, WaitForThreadpoolTimerCallbacks) {}
IMP(kernel32, CloseThreadpoolTimer) {}
IMP(kernel32, CreateThreadpoolWait) { SET_LAST_ERROR(50); RET(0); }
IMP(kernel32, SetThreadpoolWait) {}
IMP(kernel32, CloseThreadpoolWait) {}
IMP(kernel32, OpenThread) { SET_LAST_ERROR(5); RET(0); }
IMP(kernel32, InitializeContext) { SET_LAST_ERROR(50); RET(0); }
IMP(kernel32, CopyContext) { SET_LAST_ERROR(50); RET(0); }
IMP(kernel32, Thread32First) { SET_LAST_ERROR(18); RET(0); }   // ERROR_NO_MORE_FILES
IMP(kernel32, Thread32Next) { SET_LAST_ERROR(18); RET(0); }
IMP(kernel32, K32GetProcessImageFileNameA) { SET_LAST_ERROR(50); RET(0); }

// ---- the C runtime's _isatty, for 64-bit programs (a 32-bit one is told that no descriptor is a console: rt/windows-x86/msvcrt32.c) ----
// (descriptor): a character device's is not 0 (FDEV, 0x40). The standard ones are, unless _dup2 made one a file, as
// GetFileType says of their handles; a file's is 0; a descriptor that is not open is 0 and EBADF
int rt_fd_is_file(s64 fd);   // msvcrt.c
IMP(msvcrt, _isatty) {
  s64 fd = (s32)ARG(0);
  if (rt_fd_is_file(fd)) { RET(0); return; }
  if (fd >= 0 && fd <= 2) { RET(0x40); return; }
  M32(THREAD(c)->teb + TEB_ERRNO) = 9; RET(0);
}
