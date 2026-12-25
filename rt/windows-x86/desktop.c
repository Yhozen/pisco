// SPDX-License-Identifier: GPL-2.0-or-later
// What a 32-bit desktop program asks of the system around its window: the monitor and its modes, the keyboard's
// layout and state, raw input, notices of devices, icons and regions, mains power, a console it does not have. SDL 2
// asks nearly all of it before its first frame (VVVVVV). The window itself and its messages are user32.c's; the
// 64-bit runtime answers the same things in rt/windows-x64/ (desktop.c, user32.c, system.c), its structures being larger.
#include "win32.h"
#include "../input.h"
#include "../pad.h"

enum { HMONITOR1 = 0x00010001 };
static u32 fail(Cpu *c, u32 e) { SET_LAST_ERROR(e); return 0; }
static void put_wide(u64 to, const char *s) { u32 i = 0; for (; s[i]; i++) M16(to + 2 * i) = (u8)s[i]; M16(to + 2 * i) = 0; }

// ---- the monitor: one, the screen (user32.c: win32_screen_size) ----
static void screen_rect(u64 r) { s32 w, h; win32_screen_size(&w, &h); M32(r) = M32(r + 4) = 0; M32(r + 8) = (u32)w; M32(r + 12) = (u32)h; }
// (dc, clip rectangle, procedure (monitor, dc, RECT *, data), data): called once
IMP(user32, EnumDisplayMonitors) {
  if (!ARG(2)) { RET(fail(c, 87)); return; }
  u64 r = (uptr)calloc(1, 16); screen_rect(r);
  rt_guest_call(c, ARG(2), HMONITOR1, ARG(0), r, ARG(3)); free((void *)GP(r));
  RET(1);
}
IMP(user32, MonitorFromWindow) { RET(HMONITOR1); }
IMP(user32, MonitorFromPoint) { RET(HMONITOR1); }   // (POINT by value, flags)
IMP(user32, MonitorFromRect) { RET(HMONITOR1); }
// (monitor, MONITORINFO (40 bytes) or MONITORINFOEXW (104) *): its rectangle (+4), the work area (+20: all of it, there
// is no task bar), MONITORINFOF_PRIMARY (+36), the device's name (+40)
IMP(user32, GetMonitorInfoW) {
  u64 m = ARG(1); u32 size = m ? M32(m) : 0;
  if ((u32)ARG(0) != HMONITOR1) { RET(fail(c, 1461)); return; }   // ERROR_INVALID_MONITOR_HANDLE
  if (size != 40 && size != 104) { RET(fail(c, 87)); return; }
  screen_rect(m + 4); screen_rect(m + 20); M32(m + 36) = 1;
  if (size == 104) put_wide(m + 40, "\\\\.\\DISPLAY1");
  RET(1);
}

// ---- the keyboard: one layout, US English (rt/input.c's) ----
static u32 generic_vk(u32 scan) { u32 vk = input_vk_of_scan(scan); return vk == 0xA0 || vk == 0xA1 ? 0x10 : vk == 0xA2 || vk == 0xA3 ? 0x11 : vk == 0xA4 || vk == 0xA5 ? 0x12 : vk; }
// (code, type): MAPVK_VK_TO_VSC 0, MAPVK_VSC_TO_VK 1, MAPVK_VK_TO_CHAR 2, MAPVK_VSC_TO_VK_EX 3, MAPVK_VK_TO_VSC_EX 4.
// A scan code with the E0 prefix is 0xE0xx; 0 for a key the layout does not have
IMP(user32, MapVirtualKeyW) {
  u32 code = (u32)ARG(0), type = (u32)ARG(1);
  if (type == 0 || type == 4) {
    int s = input_scan_of_vk(code == 0x10 ? 0xA0 : code == 0x11 ? 0xA2 : code == 0x12 ? 0xA4 : code);   // the generic keys: the left ones
    RET(s < 0 ? 0 : (u32)(s & 0x7F) | (type == 4 && (s & 0x80) ? 0xE000u : 0)); return;
  }
  if (type == 1 || type == 3) {
    u32 s = (code & 0xFF00) == 0xE000 ? (code & 0x7F) | 0x80 : code; if (s > 0xFF) { RET(0); return; }
    // the keypad's keys are the arrows and their neighbours to the layout (Num Lock is what makes digits of them)
    static const u8 keypad[13] = {0x24, 0x26, 0x21, 0, 0x25, 0x0C, 0x27, 0, 0x23, 0x28, 0x22, 0x2D, 0x2E};   // 0x47 to 0x53: HOME UP PRIOR - LEFT CLEAR RIGHT + END DOWN NEXT INSERT DELETE
    if (s >= 0x47 && s <= 0x53 && keypad[s - 0x47]) { RET(keypad[s - 0x47]); return; }
    RET(type == 1 ? generic_vk(s) : input_vk_of_scan(s)); return;
  }
  if (type == 2) { int s = input_scan_of_vk(code); u32 ch = s < 0 ? 0 : input_char_of((u32)s, 0, 0); RET(ch >= 'a' && ch <= 'z' ? ch - 32 : ch); return; }
  RET(0);
}
// (BYTE[256]): each virtual key's state, 0x80 when it is down (the toggles' low bits are not kept)
IMP(user32, GetKeyboardState) {
  if (!ARG(0)) { RET(fail(c, 998)); return; }   // ERROR_NOACCESS
  input_poll(); const u8 *k = input_keys(), *b = input_mouse_buttons(); u8 *out = (u8 *)GP(ARG(0)); memset(out, 0, 256);
  for (u32 s = 0; s < 256; s++) if (k[s]) { u32 vk = input_vk_of_scan(s); if (vk) { out[vk] = 0x80; out[generic_vk(s)] = 0x80; } }   // VK_LSHIFT and VK_SHIFT
  for (u32 i = 0; i < 5; i++) if (b[i]) out[i < 2 ? i + 1 : i + 2] = 0x80;   // VK_LBUTTON 1, RBUTTON 2, MBUTTON 4, XBUTTON1 5, XBUTTON2 6
  RET(1);
}
// (virtual key, scan code, BYTE[256] key state, buffer, characters, flags): the character the key makes with that
// state's Shift, Ctrl and Caps Lock: 1, or 0 for none (a US keyboard has no dead keys). A key going up (0x8000) makes none
IMP(user32, ToUnicode) {
  u32 vk = (u32)ARG(0) & 0xFF; const u8 *ks = (const u8 *)GP(ARG(2)); u64 to = ARG(3); s32 n = (s32)ARG(4);
  int s = input_scan_of_vk(vk == 0x10 ? 0xA0 : vk == 0x11 ? 0xA2 : vk == 0x12 ? 0xA4 : vk);
  if (s < 0 || ((u32)ARG(1) & 0x8000) || !ARG(2) || n <= 0) { RET(0); return; }
  int shift = ((ks[0x10] | ks[0xA0] | ks[0xA1]) & 0x80) != 0, ctrl = ((ks[0x11] | ks[0xA2] | ks[0xA3]) & 0x80) != 0;
  if ((ks[0x14] & 1) && vk >= 'A' && vk <= 'Z') shift = !shift;   // Caps Lock: letters only
  u32 ch = input_char_of((u32)s, shift, ctrl); if (!ch) { RET(0); return; }
  M16(to) = (u16)ch; if (n > 1) M16(to + 2) = 0;
  RET(1);
}
IMP(user32, GetMessageExtraInfo) { RET(0); }
IMP(user32, GetDoubleClickTime) { RET(500); }
// (TRACKMOUSEEVENT *, 16 bytes: size, TME_* flags, window, time): the cursor never leaves the page's canvas for the program
IMP(user32, TrackMouseEvent) {
  u64 t = ARG(0); if (!t || M32(t) != 16) { RET(fail(c, 87)); return; }
  if (M32(t + 4) & 0x40000000u) { M32(t + 4) = M32(t + 8) = M32(t + 12) = 0; RET(1); return; }   // TME_QUERY: nothing is tracked
  RET(1);
}
IMP(user32, GetClipCursor) { if (!ARG(0)) { RET(fail(c, 998)); return; } screen_rect(ARG(0)); RET(1); }   // (ClipCursor confines nothing)
// (hook, procedure, module, thread): kept, never called, as SetWindowsHookExA's
void imp_user32_SetWindowsHookExA(Cpu *c);
IMP(user32, SetWindowsHookExW) { imp_user32_SetWindowsHookExA(c); }

// ---- raw input: no WM_INPUT is sent. A program that asks for the mouse's or the keyboard's (the generic desktop page,
// usages 2 and 6) is refused, and takes the window's messages (SDL 2 then moves the pointer back itself). One that asks
// for controllers is accepted: none is there. RAWINPUTDEVICE: page, usage (16 bits each), flags, window; 12 bytes ----
IMP(user32, RegisterRawInputDevices) {
  u64 p = ARG(0); u32 n = (u32)ARG(1);
  if (!p || !n || (u32)ARG(2) != 12) { RET(fail(c, 87)); return; }
  for (u32 i = 0; i < n; i++) if (!(M32(p + 12 * i + 4) & 1) && M16(p + 12 * i) == 1 && (M16(p + 12 * i + 2) == 2 || M16(p + 12 * i + 2) == 6)) {   // (RIDEV_REMOVE 1)
    static int told; if (!told++) rt_log("user32: RegisterRawInputDevices: the %s's raw input is not here", M16(p + 12 * i + 2) == 2 ? "mouse" : "keyboard");
    RET(fail(c, 50)); return;   // ERROR_NOT_SUPPORTED
  }
  RET(1);
}
IMP(user32, GetRawInputData) { SET_LAST_ERROR(6); RET(0xFFFFFFFFu); }          // no record was given out
IMP(user32, GetRawInputDeviceInfoA) { SET_LAST_ERROR(6); RET(0xFFFFFFFFu); }   // nor a device
IMP(user32, GetRawInputDeviceList) { if (!ARG(1) || (u32)ARG(2) != 8) { SET_LAST_ERROR(87); RET(0xFFFFFFFFu); return; } M32(ARG(1)) = 0; RET(0); }   // (list, &count, 8): none

// ---- notices of devices: the one that comes and goes is the host's gamepad. A window that asked is told of it with
// WM_DEVICECHANGE (0x219), which its program answers by looking at XInput again (SDL 2 looks at no other time) ----
enum { NOTICES = 8, HDEVNOTIFY0 = 0x00060000 };
static struct { u32 hwnd; u64 said; } notices[NOTICES];   // said: a DEV_BROADCAST_DEVICEINTERFACE_W in guest memory
static pthread_mutex_t notice_lock = PTHREAD_MUTEX_INITIALIZER; static u32 pad_there;
// (window, DEV_BROADCAST_HDR *: size, type, reserved, then the interface's class GUID (+12); flags: a window 0, every class 4)
IMP(user32, RegisterDeviceNotificationW) {
  u64 f = ARG(1); int all = ((u32)ARG(2) & 4) != 0; int k = 0;
  if (!f || M32(f) < 12 || ((u32)ARG(2) & 1)) { RET(fail(c, 87)); return; }   // (a service's handle, 1: no service is here)
  pthread_mutex_lock(&notice_lock);
  while (k < NOTICES && notices[k].said) k++;
  if (k < NOTICES) {
    u64 d = notices[k].said = (uptr)calloc(1, 32); notices[k].hwnd = (u32)ARG(0);
    M32(d) = 32; M32(d + 4) = 5;   // DBT_DEVTYP_DEVICEINTERFACE, with an empty name
    if (!all && M32(f + 4) == 5 && M32(f) >= 28) memcpy((void *)GP(d + 12), (void *)GP(f + 12), 16);
  }
  pthread_mutex_unlock(&notice_lock);
  if (k < NOTICES) rt_pad_block();   // (opened: from now on the host says whether there is one)
  RET(k < NOTICES ? HDEVNOTIFY0 + 4 * (u32)(k + 1) : fail(c, 8));
}
IMP(user32, UnregisterDeviceNotification) {
  u32 k = ((u32)ARG(0) - HDEVNOTIFY0) / 4 - 1; int had = 0;
  pthread_mutex_lock(&notice_lock); if (k < NOTICES && notices[k].said) { had = 1; notices[k].hwnd = 0; free((void *)GP(notices[k].said)); notices[k].said = 0; } pthread_mutex_unlock(&notice_lock);
  RET(had ? 1 : fail(c, 6));
}
void rt_window_post(u64 hwnd, u32 msg, u64 wp, u64 lp);
void win32_look_at_devices(void) {   // user32.c, whenever it looks for messages
  if (!rt_pad_opened()) return;
  u32 there = __atomic_load_n(&rt_pad_block()[18], __ATOMIC_ACQUIRE) != 0;
  if (there == __atomic_load_n(&pad_there, __ATOMIC_RELAXED) || there == __atomic_exchange_n(&pad_there, there, __ATOMIC_ACQ_REL)) return;
  if (rt_trace) rt_log("user32: the gamepad is %s", there ? "there" : "gone");
  pthread_mutex_lock(&notice_lock);
  for (int k = 0; k < NOTICES; k++) if (notices[k].said) rt_window_post(notices[k].hwnd, 0x219, there ? 0x8000 : 0x8004, notices[k].said);   // DBT_DEVICEARRIVAL, DBT_DEVICEREMOVECOMPLETE
  pthread_mutex_unlock(&notice_lock);
}

// ---- icons, cursors and regions: handles nothing draws (user32.c's LoadIcon and LoadCursor) ----
IMP(user32, CreateIconFromResource) { RET(ARG(0) && (u32)ARG(1) ? 0x0002FFF0u : fail(c, 87)); }   // (bits, bytes, icon or cursor, version)
IMP(user32, CreateIconIndirect) { u64 i = ARG(0); RET(i && M32(i + 12) ? (M32(i) ? 0x0002FFF0u : 0x0003FFF0u) : fail(c, 87)); }   // (ICONINFO *: icon or cursor, the hot spot, the mask (+12), the colours)
IMP(user32, DestroyIcon) { RET(1); }
// (handle, IMAGE_BITMAP 0, ICON 1 or CURSOR 2, width, height, LR_*): an icon's or a cursor's copy is itself. A bitmap's is not made
IMP(user32, CopyImage) {
  if ((u32)ARG(1) == 1 || (u32)ARG(1) == 2) { RET(ARG(0)); return; }
  rt_log("user32: CopyImage of a bitmap is not here"); RET(fail(c, 120));   // ERROR_CALL_NOT_IMPLEMENTED
}
IMP(user32, FlashWindowEx) { RET(1); }   // (FLASHWINFO *): there is no caption to flash; the window is the active one

// ---- rectangles ----
IMP(user32, PtInRect) { // (RECT *, POINT by value)
  u64 r = ARG(0); s32 x = (s32)ARG(1), y = (s32)ARG(2);
  RET(r && x >= (s32)M32(r) && x < (s32)M32(r + 8) && y >= (s32)M32(r + 4) && y < (s32)M32(r + 12));
}
IMP(user32, IntersectRect) { // (RECT *out, RECT *a, RECT *b): what both cover; all zero and FALSE when they share nothing
  u64 o = ARG(0), a = ARG(1), b = ARG(2); s32 r[4]; if (!o || !a || !b) { RET(0); return; }
  for (int i = 0; i < 4; i++) { s32 p = (s32)M32(a + 4 * i), q = (s32)M32(b + 4 * i); r[i] = i < 2 ? (p > q ? p : q) : (p < q ? p : q); }
  int some = r[0] < r[2] && r[1] < r[3];
  for (int i = 0; i < 4; i++) M32(o + 4 * i) = some ? (u32)r[i] : 0;
  RET(some);
}

// ---- the clipboard (user32.c: empty, and what is put on it is not kept) ----
IMP(user32, IsClipboardFormatAvailable) { RET(0); }
IMP(user32, GetClipboardSequenceNumber) { RET(1); }   // it never changes

// ---- files dragged onto the window: none ever is ----
IMP(shell32, DragAcceptFiles) {}
IMP(shell32, DragQueryFileW) { RET(0); }
IMP(shell32, DragFinish) {}
// (window, verb, file, parameters, folder, show): SE_ERR_FNF, as ShellExecuteA
IMP(shell32, ShellExecuteW) {
  char *v = ARG(1) ? rt_narrow(GWSTR(ARG(1))) : 0, *f = ARG(2) ? rt_narrow(GWSTR(ARG(2))) : 0;
  rt_log("shell32: ShellExecute %s \"%s\": other programs are not started", v ? v : "open", f ? f : ""); free(v); free(f); RET(2);
}
// (file, index, large icons, small icons, count): the program's icons are not read: none
IMP(shell32, ExtractIconExW) { if (ARG(2)) M32(ARG(2)) = 0; if (ARG(3)) M32(ARG(3)) = 0; RET(0); }

// ---- the machine: on mains power, with no battery; its screen does not sleep ----
// SYSTEM_POWER_STATUS: on mains 1, BATTERY_FLAG_NO_BATTERY 128, the charge not known 255, the seconds left not known
IMP(kernel32, GetSystemPowerStatus) { u64 p = ARG(0); if (!p) { RET(fail(c, 87)); return; } M8(p) = 1; M8(p + 1) = 128; M8(p + 2) = 255; M8(p + 3) = 0; M32(p + 4) = M32(p + 8) = 0xFFFFFFFFu; RET(1); }
// (ES_* flags): the state before; a continuous one (0x80000000) stays until another continuous one replaces it
IMP(kernel32, SetThreadExecutionState) {
  static u32 state = 0x80000000u; u32 f = (u32)ARG(0), old = state;
  if (f & 0x80000000u) state = f;
  RET(old);
}
// ---- the console: a windowed program has none, no parent's to take and none to make ----
IMP(kernel32, AllocConsole) { rt_log("kernel32: AllocConsole: there is no console window here"); RET(fail(c, 5)); }
IMP(kernel32, AttachConsole) { RET(fail(c, 6)); }
IMP(kernel32, SetConsoleMode) { RET(fail(c, 6)); }
// ---- devices: a file is none ----
IMP(kernel32, DeviceIoControl) { RET(fail(c, 1)); }   // ERROR_INVALID_FUNCTION
IMP(kernel32, CancelIo) { RET(fail(c, 6)); }
