// SPDX-License-Identifier: GPL-2.0-or-later
// The desktop around a 64-bit Windows app's window (first for ezEngine: docs/ezengine.md): one monitor of 1920x1080 at
// 96 dpi and its one mode, the system's metrics and settings, the cursor (shown, free, moved by the mouse and the
// app), the keyboard and the mouse as raw input and as the legacy messages, the machine's memory and times, the user's
// name and folders, CLSIDs read from text, shlwapi's memory stream, and the event tracing (ETW) and job APIs,
// which answer that they are not there.
#include <ctype.h>
#include "rt.h"
#include "vfs.h"
#include "input.h"
#define E_NOTIMPL 0x80004001u
#define E_INVALIDARG 0x80070057u

enum { SCREEN_W = 1920, SCREEN_H = 1080, HMONITOR1 = 0x10010 };
static void put_wide(u64 to, const char *s, u32 max) { u32 i = 0; for (; s[i] && i + 1 < max; i++) M16(to + 2 * i) = (u8)s[i]; M16(to + 2 * i) = 0; }

// ---- the monitor ----
IMP(user32, GetSystemMetrics) {
  switch ((s32)ARG(0)) {
  case 0: case 16: case 78: RET(SCREEN_W); return;   // SM_CXSCREEN, SM_CXFULLSCREEN, SM_CXVIRTUALSCREEN
  case 1: case 17: case 79: RET(SCREEN_H); return;   // SM_CYSCREEN, SM_CYFULLSCREEN, SM_CYVIRTUALSCREEN
  case 19: RET(1); return;                            // SM_MOUSEPRESENT
  case 43: RET(3); return;                            // SM_CMOUSEBUTTONS
  case 75: RET(1); return;                            // SM_MOUSEWHEELPRESENT
  case 80: RET(1); return;                            // SM_CMONITORS
  case 36: case 37: RET(4); return;                   // SM_CXDOUBLECLK, SM_CYDOUBLECLK
  default: RET(0); return;                            // frames, captions, borders: the window has none
  }
}
IMP(user32, GetSystemMetricsForDpi) { imp_user32_GetSystemMetrics(c); }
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
// (device, mode index or ENUM_CURRENT_SETTINGS / ENUM_REGISTRY_SETTINGS, DEVMODEW *): one mode, 1920x1080x32 at 60 Hz.
// DEVMODEW: size (+68), fields (+72), bits per pixel (+168), width (+172), height (+176), frequency (+184); 220 bytes.
IMP(user32, EnumDisplaySettingsW) {
  u32 i = (u32)ARG(1); u64 d = ARG(2);
  if (i != 0 && i < 0xFFFFFFFEu) { RET(0); return; }
  memset((void *)GP(d), 0, 220); put_wide(d, "PISCO WebGPU display", 32); M16(d + 68) = 220;
  M32(d + 72) = 0x40000 | 0x80000 | 0x100000 | 0x400000; M32(d + 168) = 32; M32(d + 172) = SCREEN_W; M32(d + 176) = SCREEN_H; M32(d + 184) = 60;
  RET(1);
}
IMP(user32, EnumDisplaySettingsExW) { imp_user32_EnumDisplaySettingsW(c); }
IMP(user32, ChangeDisplaySettingsW) { RET(0); }     // DISP_CHANGE_SUCCESSFUL: the mode stays what it is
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
IMP(user32, GetDoubleClickTime) { RET(500); }
IMP(user32, MessageBeep) { RET(1); }
IMP(user32, SetProcessDPIAware) { RET(1); }
IMP(user32, SetProcessDpiAwarenessContext) { RET(1); }

// ---- the cursor: shown, free to leave the window. The mouse's motion moves it (rt_window_input below), and so
// does the app; it starts at the centre of the first window. GetCursorPos (rt/gdk/window.c) reads it. ----
static s32 cursor_shown;
static s32 cursor_x = SCREEN_W / 2, cursor_y = SCREEN_H / 2; static int cursor_placed;
static pthread_mutex_t input_lock = PTHREAD_MUTEX_INITIALIZER;   // the cursor, the raw input devices and records
static void cursor_clamp(void) {
  if (cursor_x < 0) cursor_x = 0; if (cursor_x >= SCREEN_W) cursor_x = SCREEN_W - 1;
  if (cursor_y < 0) cursor_y = 0; if (cursor_y >= SCREEN_H) cursor_y = SCREEN_H - 1;
}
void rt_window_cursor(s32 *x, s32 *y) { pthread_mutex_lock(&input_lock); *x = cursor_x; *y = cursor_y; pthread_mutex_unlock(&input_lock); }
IMP(user32, ShowCursor) { RET((u32)(cursor_shown += ARG(0) ? 1 : -1)); }   // the display count
IMP(user32, ClipCursor) { RET(1); }
IMP(user32, SetCursorPos) {
  pthread_mutex_lock(&input_lock); cursor_x = (s32)ARG(0); cursor_y = (s32)ARG(1); cursor_placed = 1; cursor_clamp(); pthread_mutex_unlock(&input_lock);
  RET(1);
}
IMP(user32, SetCursor) { RET(0); }

// ---- raw input. RegisterRawInputDevices keeps which usages of a page a window asked for (the generic desktop
// page 1: the mouse 2, the keyboard 6). Each key, and each motion, button or wheel of the mouse, is then a record
// (RAWINPUT at 64-bit Windows' layout) sent as WM_INPUT (wParam RIM_INPUT, lParam the record's handle) to the window
// that asked (hwndTarget) or the one in front; GetRawInputData reads it. The legacy messages (WM_KEYDOWN,
// WM_MOUSEMOVE, ...) go to the window in front after it, unless the usage was registered with RIDEV_NOLEGACY. ----
void rt_window_origin(u64 h, s32 *x, s32 *y);   // rt/gdk/window.c
void rt_window_size(u64 h, u32 *w, u32 *ht);
void rt_window_post(u64 hwnd, u32 msg, u64 wp, u64 lp);
void rt_window_post_key(u64 hwnd, u32 msg, u64 wp, u64 lp, u32 ch);   // with the character TranslateMessage makes of it
enum { RIDEV_REMOVE = 1, RIDEV_EXCLUDE = 0x10, RIDEV_PAGEONLY = 0x20, RIDEV_NOLEGACY = 0x30, RIDEV_MODE = 0x30 };
enum { RIM_TYPEMOUSE = 0, RIM_TYPEKEYBOARD = 1, RID_INPUT = 0x10000003, RID_HEADER = 0x10000005, WM_INPUT = 0xFF };
enum { HDEVICE_MOUSE = 0x10041, HDEVICE_KEYBOARD = 0x10043 };   // the two devices' handles, as RAWINPUTHEADER's hDevice
typedef struct { u16 page, usage; u32 flags; u64 target; } RawDevice;
static RawDevice raw_devices[16]; static int raw_count;
// (RAWINPUTDEVICE[], count, its size: 16): usage page, usage, RIDEV_* flags, target window. A usage registered again
// takes the new flags and window; RIDEV_REMOVE (with no window) takes it away.
IMP(user32, RegisterRawInputDevices) {
  u64 p = ARG(0); u32 n = (u32)ARG(1);
  if ((u32)ARG(2) != 16 || (n && !p)) { SET_LAST_ERROR(87); RET(0); return; }   // ERROR_INVALID_PARAMETER
  for (u32 i = 0; i < n; i++) if ((M32(p + 16 * i + 4) & RIDEV_REMOVE) && M64(p + 16 * i + 8)) { SET_LAST_ERROR(87); RET(0); return; }
  pthread_mutex_lock(&input_lock);
  for (u32 i = 0; i < n; i++) {
    RawDevice d = {M16(p + 16 * i), M16(p + 16 * i + 2), M32(p + 16 * i + 4), M64(p + 16 * i + 8)};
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
// rt/input.c's events since the last look (the page's keyboard and mouse, a session's steps), as the messages
// Windows posts for them: the raw input record first, then the legacy message. rt/gdk/window.c calls it before it
// reads the queue, with the window in front.
void rt_window_input(u64 fg) {
  input_poll();
  pthread_mutex_lock(&input_lock);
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
      if (raw && target) {
        u16 k[8] = {(u16)(scan & 0x7F), (u16)((e->value ? 0 : 1) | (scan & 0x80 ? 2 : 0)), 0, (u16)vk, (u16)msg, 0, 0, 0};
        rt_window_post(target, WM_INPUT, 0, raw_record(RIM_TYPEKEYBOARD, k, 16));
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
    if (raw && target) {
      memcpy(m + 4, &flags, 2); memcpy(m + 6, &data, 2); memcpy(m + 12, &dx, 4); memcpy(m + 16, &dy, 4);
      rt_window_post(target, WM_INPUT, 0, raw_record(RIM_TYPEMOUSE, m, 24));
    }
    if (legacy) rt_window_post(fg, msg, wp, lp);
  }
  pthread_mutex_unlock(&input_lock);
}
// (lParam's scan code, buffer, size): the key's name, from its scan code: not known, an empty name
IMP(user32, GetKeyNameTextW) { if (ARG(2)) M16(ARG(1)) = 0; RET(0); }
IMP(gdi32, GetStockObject) { RET(0x80000000u + ((u32)ARG(0) & 0xFF)); }   // a handle nothing draws with

// ---- the machine ----
// MEMORYSTATUSEX: 8 GB, most of it free; the 128 TB address space of 64-bit Windows
IMP(kernel32, GlobalMemoryStatusEx) {
  u64 p = ARG(0); if (M32(p) != 64) { SET_LAST_ERROR(87); RET(0); return; }
  M32(p + 4) = 25; M64(p + 8) = 8ull << 30; M64(p + 16) = 6ull << 30; M64(p + 24) = 16ull << 30; M64(p + 32) = 14ull << 30;
  M64(p + 40) = 0x7FFFFFFE0000ull; M64(p + 48) = 0x7FFF00000000ull; M64(p + 56) = 0;
  RET(1);
}
// (idle, kernel, user FILETIMEs): the time since the start as the user's, nothing idle or in the kernel
IMP(kernel32, GetSystemTimes) {
  u64 ft = rt_uptime_us() * 10;
  if (ARG(0)) M64(ARG(0)) = 0;
  if (ARG(1)) M64(ARG(1)) = 0;
  if (ARG(2)) M64(ARG(2)) = ft;
  RET(1);
}
// (frames to skip, frames, buffer, hash): the lifted code keeps no frames to walk: none captured
IMP(kernel32, RtlCaptureStackBackTrace) { if (ARG(3)) M32(ARG(3)) = 0; RET(0); }
IMP(kernel32, SetConsoleTextAttribute) { RET(1); }
IMP(kernel32, SetConsoleCtrlHandler) { RET(1); }
IMP(kernel32, AttachConsole) { SET_LAST_ERROR(6); RET(0); }   // there is no parent console
// (buffer, &size): the machine's name, "PISCO"; the size without the zero
IMP(kernel32, GetComputerNameA) { u32 n = M32(ARG(1)); if (n < 6) { M32(ARG(1)) = 6; SET_LAST_ERROR(111); RET(0); return; } strcpy(GSTR(ARG(0)), "PISCO"); M32(ARG(1)) = 5; RET(1); }
IMP(kernel32, GetComputerNameW) { u32 n = M32(ARG(1)); if (n < 6) { M32(ARG(1)) = 6; SET_LAST_ERROR(111); RET(0); return; } put_wide(ARG(0), "PISCO", 6); M32(ARG(1)) = 5; RET(1); }
// (buffer, &size): the user, "player" (the base's C:\Users\player); the size with the zero
IMP(advapi32, GetUserNameA) { u32 n = M32(ARG(1)); M32(ARG(1)) = 7; if (n < 7) { SET_LAST_ERROR(122); RET(0); return; } strcpy(GSTR(ARG(0)), "player"); RET(1); }
IMP(advapi32, GetUserNameW) { u32 n = M32(ARG(1)); M32(ARG(1)) = 7; if (n < 7) { SET_LAST_ERROR(122); RET(0); return; } put_wide(ARG(0), "player", 7); RET(1); }
// Privileges: the process's token can't be opened (ERROR_ACCESS_DENIED); a caller goes on without large pages
IMP(advapi32, OpenProcessToken) { SET_LAST_ERROR(5); RET(0); }
IMP(advapi32, LookupPrivilegeValueW) { SET_LAST_ERROR(1313); RET(0); }   // ERROR_NO_SUCH_PRIVILEGE
IMP(advapi32, AdjustTokenPrivileges) { SET_LAST_ERROR(6); RET(0); }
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
// (folder id, flags, token, &path): the path in memory CoTaskMemFree gives back
IMP(shell32, SHGetKnownFolderPath) {
  const char *f = known_folder(M32(ARG(0)));
  if (!f) { MP(ARG(3)) = 0; RET(0x80070002u); return; }   // HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)
  MP(ARG(3)) = (uptr)rt_widen_guest(f); RET(0);
}
IMP(ole32, CoTaskMemFree) { free((void *)GP(ARG(0))); }
IMP(ole32, CoTaskMemAlloc) { RET((uptr)malloc(ARG(0) ? ARG(0) : 1)); }
// (GUID *): version 4, from the runtime's random numbers
IMP(ole32, CoCreateGuid) {
  u64 g = ARG(0); for (int i = 0; i < 16; i++) M8(g + i) = (u8)rand();
  M8(g + 7) = (M8(g + 7) & 0x0F) | 0x40; M8(g + 8) = (M8(g + 8) & 0x3F) | 0x80;
  RET(0);
}
// (PROPVARIANT *): its type at 0, its value at 8; a string or a blob is the callee's CoTaskMemAlloc, freed here (as
// wasapi.c's weak one does: this one is linked when both are, and a device's name read by FMOD was left allocated)
IMP(ole32, PropVariantClear) {
  u64 v = ARG(0); if (!v) { RET(0); return; }
  u16 vt = M16(v);
  if (vt == 31 || vt == 30) free((void *)GP(MP(v + 8)));             // VT_LPWSTR, VT_LPSTR
  if (vt == 65) free((void *)GP(MP(v + 8 + PTR_SIZE)));               // VT_BLOB: size, then the bytes
  memset((void *)GP(v), 0, 16 + PTR_SIZE); RET(0);
}
IMP(rpcrt4, UuidCreate) { // a random (version 4) UUID, as CoCreateGuid's: RPC_S_OK
  u64 g = ARG(0); for (int i = 0; i < 16; i++) M8(g + i) = (u8)rand();
  M8(g + 7) = (M8(g + 7) & 0x0F) | 0x40; M8(g + 8) = (M8(g + 8) & 0x3F) | 0x80;
  RET(0);
}
// (text, &CLSID): "{xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx}" read; no text is CLSID_NULL. Anything else would be a
// ProgID, which the registry here does not list: CO_E_CLASSSTRING, as Windows answers for one it does not know
IMP(ole32, CLSIDFromString) {
  u64 s = ARG(0), g = ARG(1); u8 b[16] = {0}; int ok = 1;
  if (!g) { RET(E_INVALIDARG); return; }
  if (s && M16(s)) {
    static const u8 at[16] = {1, 3, 5, 7, 10, 12, 15, 17, 20, 22, 25, 27, 29, 31, 33, 35};   // each byte's two digits, as text
    ok = M16(s) == '{' && M16(s + 2 * 37) == '}' && M16(s + 2 * 38) == 0;
    for (int i = 0; ok && i < 37; i++) {
      u16 ch = M16(s + 2 * i); int dash = i == 9 || i == 14 || i == 19 || i == 24;
      if (i && (dash ? ch != '-' : !(ch < 128 && isxdigit(ch)))) ok = 0;
    }
    for (int i = 0; ok && i < 16; i++) { char h[3] = {(char)M16(s + 2 * at[i]), (char)M16(s + 2 * at[i] + 2), 0}; b[i] = (u8)strtoul(h, 0, 16); }
    // Data1, Data2 and Data3 are little-endian numbers; the last eight bytes are as written
    u8 o[16] = {b[3], b[2], b[1], b[0], b[5], b[4], b[7], b[6]}; memcpy(o + 8, b + 8, 8); memcpy(b, o, 16);
  }
  if (!ok) { memset((void *)GP(g), 0, 16); RET(0x800401F3u); return; }   // CO_E_CLASSSTRING
  memcpy((void *)GP(g), b, 16); RET(0);
}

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
// SYSTEMTIME (year, month, weekday, day, hour, minute, second, ms; 16-bit each) to a FILETIME (100 ns since 1601)
IMP(kernel32, SystemTimeToFileTime) {
  u64 st = ARG(0); s64 y = M16(st), m = M16(st + 2), d = M16(st + 6);
  if (m < 1 || m > 12 || d < 1 || d > 31 || M16(st + 8) > 23 || M16(st + 10) > 59 || M16(st + 12) > 59 || M16(st + 14) > 999 || y < 1601) { SET_LAST_ERROR(87); RET(0); return; }
  y -= m <= 2; s64 era = y / 400, yoe = y - era * 400, doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  s64 days = era * 146097 + doe - 719468;   // days since 1970-01-01
  s64 s = days * 86400 + M16(st + 8) * 3600 + M16(st + 10) * 60 + M16(st + 12);
  M64(ARG(1)) = (u64)(s * 10000000 + (s64)M16(st + 14) * 10000 + 116444736000000000ll); RET(1);
}
// The environment is empty (GetEnvironmentVariableW finds nothing): its block is the two zeros that end it
IMP(kernel32, GetEnvironmentStringsW) { RET((uptr)calloc(1, 4)); }
IMP(kernel32, FreeEnvironmentStringsW) { free((void *)GP(ARG(0))); RET(1); }
IMP(kernel32, SetEnvironmentVariableW) { RET(1); }   // accepted, not kept
IMP(kernel32, SetHandleInformation) { RET(1); }
// (root): DRIVE_FIXED (3) for C: (the current drive, when there is no root) and any other drive the app's file system
// has (S: for saves), DRIVE_NO_ROOT_DIR (1) for the others
IMP(kernel32, GetDriveTypeW) {
  u16 d = ARG(0) && M16(ARG(0)) ? M16(ARG(0)) : 'C'; char root[4] = {(char)(d < 128 ? d : '?'), ':', '\\', 0};
  RET(d == 'C' || d == 'c' || vfs_stat(root, 0) == 2 ? 3 : 1);
}
IMP(kernel32, ReadConsoleW) { SET_LAST_ERROR(6); RET(0); }   // there is no console to read
IMP(kernel32, FreeLibraryAndExitThread) { rt_thread_exit(c, (u32)ARG(1)); }   // the library stays

// ---- what this machine does not have, answered as Windows answers when it is not there, so the caller's fallback
// runs: other processes, pipes, completion ports, change notifications for folders, links, the
// thread pool's timers and waits, other threads' contexts and the toolhelp list of threads ----
IMP(kernel32, CreateProcessW) { char *n = ARG(1) ? rt_narrow(GWSTR(ARG(1))) : ARG(0) ? rt_narrow(GWSTR(ARG(0))) : strdup(""); rt_log("kernel32: CreateProcess \"%s\": other programs are not started", n); free(n); SET_LAST_ERROR(2); RET(0); }
IMP(kernel32, GetExitCodeProcess) { SET_LAST_ERROR(6); RET(0); }
IMP(kernel32, GetProcessIdOfThread) { RET(4); }
IMP(kernel32, InitializeProcThreadAttributeList) { if (ARG(3)) MP(ARG(3)) = 64; SET_LAST_ERROR(50); RET(0); }
IMP(kernel32, UpdateProcThreadAttribute) { SET_LAST_ERROR(50); RET(0); }
IMP(kernel32, DeleteProcThreadAttributeList) {}
IMP(kernel32, CreatePipe) { SET_LAST_ERROR(50); RET(0); }
IMP(kernel32, PeekNamedPipe) { SET_LAST_ERROR(6); RET(0); }   // no pipe is ever made, so no handle is one
IMP(kernel32, CreateNamedPipeW) { SET_LAST_ERROR(50); RET(~0ull); }   // INVALID_HANDLE_VALUE
IMP(kernel32, ConnectNamedPipe) { SET_LAST_ERROR(6); RET(0); }
IMP(kernel32, CreateIoCompletionPort) { SET_LAST_ERROR(50); RET(0); }
IMP(kernel32, GetQueuedCompletionStatus) { SET_LAST_ERROR(6); RET(0); }
IMP(kernel32, PostQueuedCompletionStatus) { SET_LAST_ERROR(6); RET(0); }
IMP(kernel32, GetOverlappedResult) { SET_LAST_ERROR(6); RET(0); }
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
