// SPDX-License-Identifier: GPL-2.0-or-later
// What a 64-bit program asks of its window besides rt/gdk/window.c's and desktop.c's: painting, the clipboard, hooks, touch,
// menus and dialogs, the other windows, and the DLLs around it: the window manager's composition (dwmapi), themes
// (uxtheme), the shell's "open", UI Automation. Written for what an Unreal Engine 5 program asks up to its first frame and on a
// player's action. tests/run.sh unreal64 checks each.
#include "rt.h"
#include "vfs.h"
#define E_NOTIMPL 0x80004001u
#define E_INVALIDARG 0x80070057u
#define E_HANDLE 0x80070006u
#include "screen.h"

void rt_window_origin(u64 h, s32 *x, s32 *y);   // rt/gdk/window.c
void rt_window_size(u64 h, u32 *w, u32 *ht);
void rt_window_paint(u64 h, int on);
u64 gdi_window_dc(Cpu *c, u64 window);   // gdi32.c: a window's DC
void rt_window_post(u64 hwnd, u32 msg, u64 wp, u64 lp);
void imp_user32_IsWindow(Cpu *c); void imp_user32_GetForegroundWindow(Cpu *c); void imp_kernel32_GlobalFree(Cpu *c); void imp_kernel32_QueryPerformanceCounter(Cpu *c);
// another function's answer, with the caller's first argument and result put back
static u64 ask(Cpu *c, void (*f)(Cpu *), u64 arg) { u64 a = R[RCX], r = R[RAX]; R[RCX] = arg; f(c); u64 v = R[RAX]; R[RCX] = a; R[RAX] = r; return v; }
static int is_window(Cpu *c, u64 h) { return h && ask(c, imp_user32_IsWindow, h) != 0; }
static u64 front(Cpu *c) { return ask(c, imp_user32_GetForegroundWindow, 0); }
static int no_window(Cpu *c, u64 h) { if (is_window(c, h)) return 0; SET_LAST_ERROR(1400); return 1; }   // ERROR_INVALID_WINDOW_HANDLE
static u64 fail(Cpu *c, u32 e) { SET_LAST_ERROR(e); return 0; }

// ---- painting: the window shows Direct3D's and Vulkan's frames, so nothing here is ever to be painted again: a WM_PAINT comes
// only when the program asks for one with RDW_INTERNALPAINT, and one that paints is given the whole client area ----
IMP(user32, BeginPaint) { // (window, PAINTSTRUCT *, 72 bytes: the dc, erase (+8), the rectangle (+12))
  u64 p = ARG(1); u32 w, h; if (no_window(c, ARG(0))) { RET(0); return; }
  if (!p) { RET(fail(c, 87)); return; }
  rt_window_size(ARG(0), &w, &h); memset((void *)GP(p), 0, 72); u64 dc = gdi_window_dc(c, ARG(0)); M64(p) = dc; M32(p + 20) = w; M32(p + 24) = h; RET(dc);
}
IMP(user32, EndPaint) { RET(1); }
IMP(user32, InvalidateRect) { RET(!ARG(0) || !no_window(c, ARG(0))); }   // (window or 0 for all, RECT *, erase)
IMP(user32, ValidateRect) { RET(!ARG(0) || !no_window(c, ARG(0))); }   // (window or 0 for all, RECT *)
IMP(user32, RedrawWindow) { // (window or 0 for the desktop, RECT *, region, RDW_*: INTERNALPAINT 2, NOINTERNALPAINT 0x10)
  u32 f = (u32)ARG(3); if (!ARG(0)) { RET(1); return; }
  if (no_window(c, ARG(0))) { RET(0); return; }
  if (f & 0x12) rt_window_paint(ARG(0), (f & 2) != 0);
  RET(1);
}
IMP(user32, GetUpdateRect) { if (ARG(1)) memset((void *)GP(ARG(1)), 0, 16); RET(0); }   // (window, RECT * or 0, erase): nothing is to be painted
IMP(user32, IsRectEmpty) { u64 r = ARG(0); RET(!r || (s32)M32(r + 8) <= (s32)M32(r) || (s32)M32(r + 12) <= (s32)M32(r + 4)); }

// ---- the clipboard: the program's own, which no other program reads or fills. What is put on it is the clipboard's from then on ----
enum { CLIPS = 32, LISTENERS = 16, WM_CLIPBOARDUPDATE = 0x31D };
static struct { u32 format; u64 data; } clips[CLIPS];
static u64 listeners[LISTENERS]; static u32 clip_thread, clip_sequence; static int clip_changed;   // clip_thread: whose it is while it is open
static pthread_mutex_t clip_lock = PTHREAD_MUTEX_INITIALIZER;
static int clip_mine(Cpu *c) { if (clip_thread == THREAD(c)->id) return 1; SET_LAST_ERROR(1418); return 0; }   // ERROR_CLIPBOARD_NOT_OPEN
static void clip_free(Cpu *c, int i) { u32 f = clips[i].format; if (f != 2 && f != 9 && f != 14 && clips[i].data) ask(c, imp_kernel32_GlobalFree, clips[i].data); clips[i].format = 0; clips[i].data = 0; }   // (a bitmap, a palette and a metafile are not memory blocks)
IMP(user32, OpenClipboard) { // (window or 0): ERROR_ACCESS_DENIED while another thread has it
  if (ARG(0) && no_window(c, ARG(0))) { RET(0); return; }
  pthread_mutex_lock(&clip_lock); int ok = !clip_thread || clip_thread == THREAD(c)->id; if (ok) clip_thread = THREAD(c)->id; pthread_mutex_unlock(&clip_lock);
  RET(ok ? 1 : fail(c, 5));
}
IMP(user32, CloseClipboard) {
  pthread_mutex_lock(&clip_lock); int ok = clip_mine(c), told = ok && clip_changed; u64 to[LISTENERS]; memcpy(to, listeners, sizeof to);
  if (ok) { clip_thread = 0; clip_changed = 0; if (told) clip_sequence++; }
  pthread_mutex_unlock(&clip_lock);
  for (int i = 0; told && i < LISTENERS; i++) if (to[i]) rt_window_post(to[i], WM_CLIPBOARDUPDATE, 0, 0);
  RET(ok);
}
IMP(user32, EmptyClipboard) { pthread_mutex_lock(&clip_lock); int ok = clip_mine(c); if (ok) { for (int i = 0; i < CLIPS; i++) if (clips[i].format) clip_free(c, i); clip_changed = 1; } pthread_mutex_unlock(&clip_lock); RET(ok); }
IMP(user32, SetClipboardData) { // (format, memory block): the block, or 0. (Data promised with 0 is never asked for)
  u32 f = (u32)ARG(0); pthread_mutex_lock(&clip_lock); int ok = clip_mine(c), at = -1;
  for (int i = 0; ok && i < CLIPS; i++) if (clips[i].format == f || (!clips[i].format && at < 0)) { at = i; if (clips[i].format == f) break; }
  if (ok && at >= 0 && f) { if (clips[at].format) clip_free(c, at); clips[at].format = f; clips[at].data = ARG(1); clip_changed = 1; }
  pthread_mutex_unlock(&clip_lock);
  RET(ok && at >= 0 && f ? ARG(1) : ok ? fail(c, 87) : 0);
}
IMP(user32, GetClipboardData) { // (format): the block, which stays the clipboard's
  u64 h = 0; pthread_mutex_lock(&clip_lock); int ok = clip_mine(c); for (int i = 0; ok && i < CLIPS; i++) if (clips[i].format == (u32)ARG(0) && ARG(0)) h = clips[i].data; pthread_mutex_unlock(&clip_lock);
  RET(h);
}
IMP(user32, IsClipboardFormatAvailable) { // (format): whether there is such data; the clipboard need not be open
  int yes = 0; pthread_mutex_lock(&clip_lock); for (int i = 0; i < CLIPS; i++) yes |= ARG(0) && clips[i].format == (u32)ARG(0); pthread_mutex_unlock(&clip_lock); RET(yes);
}
IMP(user32, GetClipboardSequenceNumber) { RET(clip_sequence + 1); }   // (one more after each change; 0 would say the program may not look)
IMP(user32, AddClipboardFormatListener) { // (window): WM_CLIPBOARDUPDATE after each change
  if (no_window(c, ARG(0))) { RET(0); return; }
  int at = -1; pthread_mutex_lock(&clip_lock);
  for (int i = 0; i < LISTENERS; i++) { if (listeners[i] == ARG(0)) { at = -2; break; } if (at < 0 && !listeners[i]) at = i; }
  if (at >= 0) listeners[at] = ARG(0);
  pthread_mutex_unlock(&clip_lock);
  RET(at >= 0 ? 1 : fail(c, at == -2 ? 87 : 8));
}

// ---- the other windows and what is around: the program's front window is the only one a search finds ----
IMP(user32, EnumWindows) { u64 w = front(c); RET(w && ARG(0) ? rt_guest_call(c, ARG(0), w, ARG(1), 0, 0) != 0 : 1); }   // (callback (window, parameter), parameter)
IMP(user32, EnumChildWindows) { RET(1); }   // (its answer is not used, as documented)
IMP(user32, WindowFromPoint) { // (POINT by value)
  s32 px = (s32)ARG(0), py = (s32)(ARG(0) >> 32), x, y; u32 w, h; u64 f = front(c); if (!f) { RET(0); return; }
  rt_window_origin(f, &x, &y); rt_window_size(f, &w, &h); RET(px >= x && py >= y && px < x + (s32)w && py < y + (s32)h ? f : 0);
}
// (from, to, POINTs, count): 0 is the screen. The move made: across in the low half, down in the high one
IMP(user32, MapWindowPoints) {
  s32 ax = 0, ay = 0, bx = 0, by = 0; if ((ARG(0) && ARG(0) != 0x10010 && no_window(c, ARG(0))) || (ARG(1) && ARG(1) != 0x10010 && no_window(c, ARG(1)))) { RET(0); return; }
  if (is_window(c, ARG(0))) rt_window_origin(ARG(0), &ax, &ay); if (is_window(c, ARG(1))) rt_window_origin(ARG(1), &bx, &by);
  for (u32 i = 0; i < (u32)ARG(3); i++) { M32(ARG(2) + 8 * i) += (u32)(ax - bx); M32(ARG(2) + 8 * i + 4) += (u32)(ay - by); }
  SET_LAST_ERROR(0); RET((u16)(ax - bx) | (u32)(u16)(ay - by) << 16);
}
IMP(user32, AllowSetForegroundWindow) { RET(1); }
IMP(user32, FlashWindowEx) { RET(ARG(0) && M64(ARG(0) + 8) == front(c)); }   // (FLASHWINFO *): whether the window was the active one; there is no caption to flash
IMP(user32, DisableProcessWindowsGhosting) {}   // no window is ever shown as "not responding"
// (window, region or 0, redraw): the region is the system's from now on, and clips nothing here: the window is the canvas
int rt_region_taken(u64 h);   // gdi32.c
IMP(user32, SetWindowRgn) { if (no_window(c, ARG(0))) { RET(0); return; } if (ARG(1) && !rt_region_taken(ARG(1))) { RET(fail(c, 6)); return; } RET(1); }
// (window, colour, alpha, flags): needs a layered window, as documented; the page shows it opaque
void imp_user32_GetWindowLongPtrW(Cpu *c);
static u32 exstyle(Cpu *c, u64 h) { u64 d = R[RDX]; R[RDX] = (u64)-20; u32 v = (u32)ask(c, imp_user32_GetWindowLongPtrW, h); R[RDX] = d; return v; }
IMP(user32, SetLayeredWindowAttributes) { if (no_window(c, ARG(0))) { RET(0); return; } RET(exstyle(c, ARG(0)) & 0x80000 ? 1 : fail(c, 87)); }
// Whether screenshots may show the window: always (WDA_NONE 0). Nothing here can keep it from them: ERROR_NOT_SUPPORTED
IMP(user32, GetWindowDisplayAffinity) { if (no_window(c, ARG(0))) { RET(0); return; } if (!ARG(1)) { RET(fail(c, 87)); return; } M32(ARG(1)) = 0; RET(1); }
IMP(user32, SetWindowDisplayAffinity) { if (no_window(c, ARG(0))) { RET(0); return; } RET((u32)ARG(1) ? fail(c, 50) : 1); }
// The session's window station (GetProcessWindowStation, GetUserObjectInformationW) is the shared file's (rt/windows/station.c)

// ---- input: one keyboard layout, US English (desktop.c's GetKeyboardLayout); no touch screen; hooks are kept and never called, since no
// other program's input passes through this one ----
IMP(user32, GetKeyboardLayoutList) { if ((s32)ARG(0) > 0 && ARG(1)) M64(ARG(1)) = 0x04090409; RET(1); }   // (room, layouts)
IMP(user32, ActivateKeyboardLayout) { u64 h = ARG(0); RET(h <= 1 || h == 0x04090409 ? 0x04090409 : fail(c, 87)); }   // (layout, or HKL_PREV 0, HKL_NEXT 1): the one before
IMP(user32, GetMessageExtraInfo) { RET(0); }
IMP(user32, SetWindowsHookExW) { // (kind, procedure, module, thread)
  static u32 next = 0x00050000; s32 k = (s32)ARG(0); if (k < -1 || k > 14) { RET(fail(c, 1426)); return; }   // ERROR_INVALID_HOOK_FILTER
  if (!ARG(1)) { RET(fail(c, 1427)); return; }   // ERROR_INVALID_FILTER_PROC
  rt_log("user32: SetWindowsHookEx: the hook of kind %d is kept and never called", k); RET(__atomic_add_fetch(&next, 4, __ATOMIC_RELAXED));
}
IMP(user32, SetWindowsHookExA) { imp_user32_SetWindowsHookExW(c); }
IMP(user32, UnhookWindowsHookEx) { RET((ARG(0) & 0xFFFF0003u) == 0x00050000 && (u32)ARG(0) != 0x00050000 ? 1 : fail(c, 1404)); }   // ERROR_INVALID_HOOK_HANDLE
IMP(user32, CallNextHookEx) { RET(0); }
IMP(user32, TrackMouseEvent) { // (TRACKMOUSEEVENT *, 24 bytes: size, TME_* flags, window, time): the cursor never leaves the page's canvas for the program
  u64 t = ARG(0); if (!t || M32(t) != 24) { RET(fail(c, 87)); return; }
  if (M32(t + 4) & 0x40000000u) { M32(t + 4) = 0; M64(t + 8) = 0; M32(t + 16) = 0; RET(1); return; }   // TME_QUERY: nothing is tracked
  RET(!no_window(c, M64(t + 8)));
}
IMP(user32, RegisterTouchWindow) { RET(!no_window(c, ARG(0))); }   // as on a PC without a touch screen: accepted, and no WM_TOUCH comes
IMP(user32, GetTouchInputInfo) { RET(fail(c, 6)); }
IMP(user32, CloseTouchInputHandle) { RET(fail(c, 6)); }

// ---- icons and cursors: handles nothing draws, as LoadIcon's and LoadCursor's (rt/gdk/window.c); DestroyIcon is in rt/windows/user32_more.c ----
IMP(user32, CreateIconIndirect) { u64 i = ARG(0); if (!i || !M64(i + 16)) { RET(fail(c, 87)); return; } RET(M32(i) ? 0x10001 : 0x10002); }   // (ICONINFO *: icon or cursor, the hot spot, the mask (+16), the colours (+24))
IMP(user32, CreateIconFromResource) { RET(ARG(0) && ARG(1) ? (u32)ARG(2) ? 0x10001 : 0x10002 : fail(c, 87)); }   // (bytes, how many, icon or cursor, version)
IMP(shell32, ExtractIconExW) { RET(0); }   // (file, index, large, small, count): none is taken out
IMP(user32, LoadCursorFromFileW) { // (name): one when the file is there
  char *n = ARG(0) ? rt_narrow(GWSTR(ARG(0))) : strdup(""); u32 k = *n ? vfs_stat(n, 0) : 0; free(n); RET(k == 1 ? 0x10002 : fail(c, 2));
}

// ---- menus, dialogs and shortcuts: a window here has no bar to show a menu in, and no controls ----
IMP(user32, CreatePopupMenu) { RET(fail(c, 120)); }        // ERROR_CALL_NOT_IMPLEMENTED
IMP(user32, InsertMenuItemW) { RET(fail(c, 1401)); }       // ERROR_INVALID_MENU_HANDLE: GetMenu and GetSystemMenu give none either
IMP(user32, DeleteMenu) { RET(fail(c, 1401)); }
IMP(user32, EnableMenuItem) { SET_LAST_ERROR(1401); RET(0xFFFFFFFFu); }   // (-1: there is no such item)
IMP(user32, TrackPopupMenu) { RET(fail(c, 1401)); }
IMP(user32, CreateDialogParamW) { static int told; if (!told++) rt_log("user32: CreateDialogParam: dialogs are not made here"); RET(fail(c, 120)); }
IMP(user32, CreateDialogParamA) { imp_user32_CreateDialogParamW(c); }
IMP(user32, GetDlgItem) { RET(no_window(c, ARG(0)) ? 0 : fail(c, 1421)); }   // ERROR_CONTROL_ID_NOT_FOUND
IMP(user32, GetDlgItemTextW) { if (ARG(2) && (s32)ARG(3) > 0) M16(ARG(2)) = 0; RET(no_window(c, ARG(0)) ? 0 : fail(c, 1421)); }
IMP(user32, SetDlgItemTextW) { RET(no_window(c, ARG(0)) ? 0 : fail(c, 1421)); }
IMP(user32, GetDlgItemTextA) { if (ARG(2) && (s32)ARG(3) > 0) M8(ARG(2)) = 0; RET(no_window(c, ARG(0)) ? 0 : fail(c, 1421)); }
IMP(user32, SetDlgItemTextA) { RET(no_window(c, ARG(0)) ? 0 : fail(c, 1421)); }
IMP(user32, DialogBoxParamA) { static int told; if (!told++) rt_log("user32: DialogBoxParam: dialogs are not made here"); SET_LAST_ERROR(120); RET((u64)-1); }   // (instance, template, owner, procedure, parameter)
IMP(user32, EndDialog) { RET(no_window(c, ARG(0)) ? 0 : fail(c, 1400)); }   // no window here is a dialog
IMP(user32, IsDialogMessageW) { RET(0); }
IMP(user32, LoadAcceleratorsW) { RET(fail(c, 1814)); }     // ERROR_RESOURCE_NAME_NOT_FOUND
IMP(user32, TranslateAcceleratorW) { RET(0); }
IMP(user32, DestroyAcceleratorTable) { RET(0); }

// ---- the window manager: composition is on, as on every Windows since 8, with a refresh 60 times a second, counted from the clock's 0 ----
static u64 counter(Cpu *c) { static __thread u64 at; if (!at) at = (uptr)calloc(1, 8); ask(c, imp_kernel32_QueryPerformanceCounter, at); return M64(at); }   // microseconds (kernel32.c)
IMP(dwmapi, DwmIsCompositionEnabled) { if (!ARG(0)) { RET(E_INVALIDARG); return; } M32(ARG(0)) = 1; RET(0); }
// (0: a window is refused since Windows 8.1; DWM_TIMING_INFO *, 292 bytes, packed): the rates (60/1), the period (+12), the last refresh (+28) and its number (+36,
// and +68 as the last frame shown, +56), the last composition (+48), which is at it. What was dropped, missed or waits is 0
IMP(dwmapi, DwmGetCompositionTimingInfo) {
  u64 p = ARG(1); if (ARG(0) || !p || M32(p) != 292) { RET(E_INVALIDARG); return; }
  u64 n = counter(c) * 60 / 1000000, at = (n * 1000000 + 59) / 60; memset((void *)GP(p + 4), 0, 288);
  M32(p + 4) = 60; M32(p + 8) = 1; M64(p + 12) = 16667; M32(p + 20) = 60; M32(p + 24) = 1; M64(p + 28) = at; M64(p + 36) = n; M64(p + 48) = at; M64(p + 56) = n; M64(p + 68) = n;
  RET(0);
}
IMP(dwmapi, DwmFlush) { // until the next refresh
  u64 now = counter(c), next = ((now * 60 / 1000000 + 1) * 1000000 + 59) / 60, us = next > now ? next - now : 0;
  if (rt_clock_virtual()) rt_clock_sleep(us); else { nanosleep(&(struct timespec){0, (long)us * 1000}, 0); rt_clock_slept(us); }   // (a held clock: as Sleep)
  RET(0);
}
// (window, DWMWA_*, value, bytes): the frame's looks, and the window has no frame: accepted. DwmGetWindowAttribute's own (1, 5, 9, 14) are not set
IMP(dwmapi, DwmSetWindowAttribute) {
  u32 a = (u32)ARG(1); if (!is_window(c, ARG(0))) { RET(E_HANDLE); return; }
  RET(!ARG(2) || !a || a > 38 || a == 1 || a == 5 || a == 9 || a == 14 ? E_INVALIDARG : 0);
}
IMP(uxtheme, SetWindowTheme) { RET(is_window(c, ARG(0)) ? 0 : E_HANDLE); }   // (window, program, classes): there are no controls to theme

// ---- timers, dialogs and devices ----
// No WM_TIMER is sent: SetTimer says it failed, once in the log (SDL2 asks for one only while the user drags the window's frame)
IMP(user32, SetTimer) { static int told; if (!told++) rt_log("user32: SetTimer: no timer is set for a window here"); RET(fail(c, 8)); }
IMP(user32, KillTimer) { RET(fail(c, 1400)); }
// The texts of a dialog's template (DLGTEMPLATE, or DLGTEMPLATEEX, whose first words are 1 and 0xFFFF): a message box of SDL2 is one,
// and what it says is why the program ends. Read as Windows reads it: strings of UTF-16, an ordinal after 0xFFFF, items at 4 bytes
static u64 dialog_text(u64 p, char *to, size_t room) {
  if (M16(p) == 0xFFFF) return p + 4;
  if (to && M16(p)) { char *t = rt_narrow(GWSTR(p)); size_t n = strlen(to); snprintf(to + n, room - n, "%s%s", n ? " | " : "", t); free(t); }
  while (M16(p)) p += 2;
  return p + 2;
}
IMP(user32, DialogBoxIndirectParamW) { // (instance, the template, owner, procedure, its value): it is not shown, and the log has its texts. -1: it was not made
  char said[1024] = ""; u64 p = ARG(1);
  if (p) {
    int ex = M16(p) == 1 && M16(p + 2) == 0xFFFF; u32 style = M32(p + (ex ? 12 : 0)), items = M16(p + (ex ? 16 : 8)); p += ex ? 26 : 18;
    p = dialog_text(p, 0, 0); p = dialog_text(p, 0, 0); p = dialog_text(p, said, sizeof said);   // the menu, the class, the title
    if (style & 0x40) p = dialog_text(p + (ex ? 6 : 2), 0, 0);                                  // DS_SETFONT: its size, then its name
    for (u32 i = 0; i < items && i < 32; i++) {
      p = ((p + 3) & ~3ull) + (ex ? 24 : 18); p = dialog_text(p, 0, 0); p = dialog_text(p, said, sizeof said); p += 2 + M16(p);   // the class, the text, what its procedure is given
    }
  }
  rt_log("user32: DialogBoxIndirectParam: a dialog of the program's own is not shown: \"%s\"", said); RET(fail(c, 50) - 1);
}
// (window, what to be told of, flags): accepted, and nothing comes: no device is added or taken away here (setupapi.c)
IMP(user32, RegisterDeviceNotificationW) { RET(ARG(0) && ARG(1) ? 0x5E710000 : fail(c, 87)); }
IMP(user32, UnregisterDeviceNotification) { RET(ARG(0) == 0x5E710000 ? 1 : fail(c, 6)); }

// ---- the shell ----
// no program and no web page is opened. What was asked for is said without what follows a '?', which may be the user's own
static void not_opened(Cpu *c, u64 verb, u64 file) {
  char *v = verb ? rt_narrow(GWSTR(verb)) : strdup("open"), *f = file ? rt_narrow(GWSTR(file)) : strdup(""); f[strcspn(f, "?")] = 0;
  rt_log("shell32: ShellExecute %s \"%s\": other programs are not started", v, f); free(v); free(f); SET_LAST_ERROR(2);
}
IMP(shell32, ShellExecuteW) { not_opened(c, ARG(1), ARG(2)); RET(2); }   // (window, verb, file, parameters, folder, show): SE_ERR_FNF
IMP(shell32, ShellExecuteA) {
  char *v = ARG(1) ? GSTR(ARG(1)) : "open", *f = strdup(ARG(2) ? GSTR(ARG(2)) : ""); f[strcspn(f, "?")] = 0;
  rt_log("shell32: ShellExecute %s \"%s\": other programs are not started", v, f); free(f); SET_LAST_ERROR(2); RET(2);
}
// files dropped on the window: it may say that it takes them, and none ever comes
IMP(shell32, DragAcceptFiles) {}
IMP(shell32, DragQueryFileA) { if (ARG(2) && (u32)ARG(3)) M8(ARG(2)) = 0; RET(0); }   // (drop, index, name, characters)
IMP(shell32, DragQueryPoint) { if (ARG(1)) M64(ARG(1)) = 0; RET(0); }
// the system's "open" and "save as" dialogs: not shown, and answered as when the person cancels them (0, and no error for CommDlgExtendedError)
IMP(comdlg32, GetOpenFileNameW) { rt_log("comdlg32: GetOpenFileName: answered as cancelled"); RET(0); }
IMP(comdlg32, GetSaveFileNameW) { rt_log("comdlg32: GetSaveFileName: answered as cancelled"); RET(0); }
IMP(shell32, ShellExecuteExW) { // (SHELLEXECUTEINFOW *, 112 bytes: the verb (+16), the file (+24), the result (+56), a process (+104))
  u64 p = ARG(0); if (!p || M32(p) != 112) { RET(fail(c, 87)); return; }
  not_opened(c, M64(p + 16), M64(p + 24)); M64(p + 56) = 2; M64(p + 104) = 0; RET(0);
}
IMP(shlwapi, PathFileExistsW) { // (name): a file or a folder
  char *n = ARG(0) ? rt_narrow(GWSTR(ARG(0))) : strdup(""); u32 k = *n ? vfs_stat(n, 0) : 0; free(n); RET(k ? 1 : fail(c, 2));
}

// ---- UI Automation: no screen reader or other client listens, and there are no providers of the system's for a window ----
IMP(uiautomationcore, UiaClientsAreListening) { RET(0); }
IMP(uiautomationcore, UiaHostProviderFromHwnd) { if (!ARG(1)) { RET(E_INVALIDARG); return; } M64(ARG(1)) = 0; RET(E_NOTIMPL); }   // (window, &provider)
IMP(uiautomationcore, UiaReturnRawElementProvider) { RET(0); }   // (window, wParam, lParam, provider): what WM_GETOBJECT answers: none
IMP(uiautomationcore, UiaRaiseAutomationEvent) { RET(0); }
IMP(uiautomationcore, UiaRaiseAutomationPropertyChangedEvent) { RET(0); }
