// SPDX-License-Identifier: GPL-2.0-or-later
// user32 for Windows desktop titles: window classes, one top-level window (the host shows its client area),
// and the messages Windows sends a window as it is created, sized, shown and closed, delivered by calling the
// title's own window procedure. Input (rt/input.c's events) becomes keyboard and mouse messages for the window
// that has the focus, as Windows posts them; an app may read DirectInput instead.
// The wide (W) forms take UTF-16 names and titles and are otherwise the ANSI ones: a message's numbers are the same
// to both, and a string a message carries is the caller's own pointer, passed on as it came.
#include "win32.h"
#include "../input.h"

enum { WM_CREATE = 1, WM_DESTROY = 2, WM_MOVE = 3, WM_SIZE = 5, WM_ACTIVATE = 6, WM_SETFOCUS = 7, WM_PAINT = 0xF, WM_CLOSE = 0x10, WM_QUIT = 0x12,
       WM_ERASEBKGND = 0x14, WM_SHOWWINDOW = 0x18, WM_ACTIVATEAPP = 0x1C, WM_GETMINMAXINFO = 0x24, WM_WINDOWPOSCHANGING = 0x46,
       WM_WINDOWPOSCHANGED = 0x47, WM_NCCREATE = 0x81, WM_NCDESTROY = 0x82, WM_NCCALCSIZE = 0x83, WM_NCACTIVATE = 0x86 };
static s32 SCREEN_W = 1024, SCREEN_H = 768;   // the desktop: what the oracle's has, until an app changes the display mode
// a captioned window's frame, as Windows XP's classic theme (and Wine) draws it: 3 px each side, a 26 px caption
enum { FRAME = 3, CAPTION = 26 };

typedef struct { char name[64]; u32 atom, proc, style, wnd_extra, instance, icon, cursor, brush; } WndClass;
typedef struct { char name[32]; u32 value; } Prop;
typedef struct Window {
  u32 hwnd, proc, style, exstyle, instance, parent, userdata, id;
  s32 x, y, w, h;          // the whole window, in screen coordinates
  int visible, alive, has_frame, disabled;
  int needs_paint;         // its client area has not been painted since it was shown: WM_PAINT is due until someone validates it
  int wide;                // made by CreateWindowExW (IsWindowUnicode)
  u32 thread;              // the id of the thread that made it, which its messages are for
  int full, back_frame; s32 back_x, back_y, back_w, back_h;   // full screen (rt_window_fullscreen): what to put back
  int holds_mode; s32 back_sw, back_sh;   // the display's mode is the one set for this window (only while `full`): the mode to put back
  char title[128]; WndClass *cls;
  Prop props[8];           // SetProp's named values
  u32 extra[10];           // the class's extra window bytes (cbWndExtra, to 40): SetWindowLong's indexes from 0
} Window;
static WndClass classes[64]; static unsigned class_count;
static Window windows[16]; static unsigned window_count;
#define DESKTOP_HWND 0x00010010u
static u32 focus_hwnd, capture_hwnd;   // the window with the keyboard focus (the one last shown, or set), the one capturing the mouse

static Window *window_of(u64 hwnd) { for (unsigned i = 0; i < window_count; i++) if (windows[i].alive && windows[i].hwnd == (u32)hwnd) return &windows[i]; return 0; }
// a guest's UTF-16 text as bytes (Latin-1; '?' for what is not)
static void narrow(char *to, size_t cap, u64 w) { size_t i = 0; if (w) for (; i + 1 < cap && M16(w + 2 * i); i++) { u16 ch = M16(w + 2 * i); to[i] = ch < 256 ? (char)ch : '?'; } to[i] = 0; }
// the text an ANSI or a wide call names, in `buf`; an atom (below 0x10000) is no text: 0
static const char *text_arg(u64 p, int wide, char *buf, size_t cap) { if (p < 0x10000) return 0; if (!wide) return GSTR(p); narrow(buf, cap, p); return buf; }
static WndClass *class_named(u64 name, int wide) {
  char buf[64]; const char *n = text_arg(name, wide, buf, sizeof buf);
  for (unsigned i = 0; i < class_count; i++) if (classes[i].atom && (n ? !strcasecmp(classes[i].name, n) : classes[i].atom == (u32)name)) return &classes[i];
  return 0;
}
static WndClass *class_of(u64 name) { return class_named(name, 0); }
static void show(Cpu *c, Window *w, int visible);
static void cursor_tell(void);
// A window's procedure runs on the thread that sends the message, not on the window's own as on Windows. What it posts to
// "its" thread is still the window's thread's: runs_for, that thread while such a call lasts, else 0
static __thread u32 runs_for;
static u64 send(Cpu *c, Window *w, u32 msg, u64 wp, u64 lp) {
  if (!w->proc) return 0;
  u32 before = runs_for; runs_for = w->thread == THREAD(c)->id ? 0 : w->thread;
  u64 r = rt_guest_call(c, w->proc, w->hwnd, msg, wp, lp); runs_for = before; return r;
}
static u32 my_thread(Cpu *c) { return runs_for ? runs_for : THREAD(c)->id; }
static Window *focus_window(void);
static void client_origin(const Window *w, s32 *x, s32 *y);
static void client_size(const Window *w, s32 *cw, s32 *ch) {
  *cw = w->w - (w->has_frame ? 2 * FRAME : 0); *ch = w->h - (w->has_frame ? 2 * FRAME + CAPTION : 0);
  if (*cw < 0) *cw = 0; if (*ch < 0) *ch = 0;
}
void win32_screen_size(s32 *w, s32 *h) { *w = SCREEN_W; *h = SCREEN_H; }
int win32_client_size(u32 hwnd, s32 *cw, s32 *ch) { Window *w = window_of(hwnd); if (!w) return 0; client_size(w, cw, ch); return 1; }
static void put_rect(u64 p, s32 l, s32 t, s32 r, s32 b) { M32(p) = (u32)l; M32(p + 4) = (u32)t; M32(p + 8) = (u32)r; M32(p + 12) = (u32)b; }

IMP(user32, LoadIconA) { RET(0x00020000u + ((u32)ARG(1) & 0xFFFF)); }
IMP(user32, LoadCursorA) { RET(0x00030000u + ((u32)ARG(1) & 0xFFFF)); }
// WNDCLASSA at `p`: style, lpfnWndProc, cbClsExtra, cbWndExtra, hInstance, hIcon, hCursor, hbrBackground,
// lpszMenuName, lpszClassName (WNDCLASSEXA is the same after its cbSize, with hIconSm at the end)
static u32 register_class(Cpu *c, u64 p, int wide) {
  if (!M32(p + 36)) { SET_LAST_ERROR(87); return 0; }
  if (class_count == 64) { rt_log("user32: more than 64 window classes"); SET_LAST_ERROR(8); return 0; }
  if (class_named(M32(p + 36), wide)) { SET_LAST_ERROR(1410); return 0; } // ERROR_CLASS_ALREADY_EXISTS
  WndClass *k = &classes[class_count]; memset(k, 0, sizeof *k);
  { char buf[64]; const char *n = text_arg(M32(p + 36), wide, buf, sizeof buf); if (n) strncpy(k->name, n, sizeof k->name - 1); }
  k->atom = 0xC000 + class_count; k->style = M32(p); k->proc = M32(p + 4); k->wnd_extra = M32(p + 12); k->instance = M32(p + 16);
  k->icon = M32(p + 20); k->cursor = M32(p + 24); k->brush = M32(p + 28);
  if (rt_trace) rt_log("window class \"%s\" (atom 0x%x)", k->name, k->atom);
  class_count++; return k->atom;
}
IMP(user32, RegisterClassA) { RET(register_class(c, ARG(0), 0)); }
IMP(user32, RegisterClassW) { RET(register_class(c, ARG(0), 1)); }
IMP(user32, RegisterClassExA) { u64 p = ARG(0); if (!p || M32(p) < 48) { SET_LAST_ERROR(87); RET(0); return; } RET(register_class(c, p + 4, 0)); }
IMP(user32, RegisterClassExW) { u64 p = ARG(0); if (!p || M32(p) < 48) { SET_LAST_ERROR(87); RET(0); return; } RET(register_class(c, p + 4, 1)); }
IMP(user32, UnregisterClassA) { WndClass *k = class_of(ARG(0)); if (k) k->name[0] = 0, k->atom = 0; RET(k != 0); }
IMP(user32, UnregisterClassW) { WndClass *k = class_named(ARG(0), 1); if (k) k->name[0] = 0, k->atom = 0; RET(k != 0); }
// (instance, class, WNDCLASSEX *): a class this process registered, its name the caller's own pointer; the system's
// classes (BUTTON, EDIT...) are not here: ERROR_CLASS_DOES_NOT_EXIST
static void class_info(Cpu *c, int wide) {
  WndClass *k = class_named(ARG(1), wide); u64 p = ARG(2);
  if (!k || !p) { SET_LAST_ERROR(1411); RET(0); return; }
  M32(p + 4) = k->style; M32(p + 8) = k->proc; M32(p + 12) = 0; M32(p + 16) = k->wnd_extra; M32(p + 20) = k->instance;
  M32(p + 24) = k->icon; M32(p + 28) = k->cursor; M32(p + 32) = k->brush; M32(p + 36) = 0; M32(p + 40) = (u32)ARG(1); M32(p + 44) = 0;
  RET(k->atom);
}
// (instance, class, WNDCLASS *): the same without the size before it and the small icon after it
static void class_info_old(Cpu *c, int wide) {
  WndClass *k = class_named(ARG(1), wide); u64 p = ARG(2);
  if (!k || !p) { SET_LAST_ERROR(1411); RET(0); return; }
  M32(p) = k->style; M32(p + 4) = k->proc; M32(p + 8) = 0; M32(p + 12) = k->wnd_extra; M32(p + 16) = k->instance;
  M32(p + 20) = k->icon; M32(p + 24) = k->cursor; M32(p + 28) = k->brush; M32(p + 32) = 0; M32(p + 36) = (u32)ARG(1);
  RET(k->atom);
}
IMP(user32, GetClassInfoA) { class_info_old(c, 0); }
IMP(user32, GetClassInfoW) { class_info_old(c, 1); }
IMP(user32, GetClassInfoExA) { class_info(c, 0); }
IMP(user32, GetClassInfoExW) { class_info(c, 1); }

// CreateWindowExA(exstyle, class, title, style, x, y, w, h, parent, menu, instance, param). The window procedure
// sees WM_GETMINMAXINFO, WM_NCCREATE, WM_NCCALCSIZE and WM_CREATE before the call returns, as on Windows.
static void create_window(Cpu *c, int wide) {
  WndClass *k = class_named(ARG(1), wide);
  if (!k || window_count == 16) { if (rt_trace && !k) { char b[64]; const char *n = text_arg(ARG(1), wide, b, sizeof b); rt_log("CreateWindowEx: no class \"%s\" (0x%x)", n ? n : "", (u32)ARG(1)); } SET_LAST_ERROR(1407); RET(0); return; } // ERROR_CANNOT_FIND_WND_CLASS
  Window *w = &windows[window_count]; memset(w, 0, sizeof *w);
  w->hwnd = 0x00010060u + 4 * window_count++; w->alive = 1; w->cls = k; w->proc = k->proc; w->instance = (u32)ARG(10); w->wide = wide; w->thread = THREAD(c)->id;
  w->exstyle = (u32)ARG(0); w->style = (u32)ARG(3) & ~0x10000000u; w->parent = (u32)ARG(8);   // (WS_VISIBLE comes when it is shown, below)
  if (w->style & 0x40000000) w->id = (u32)ARG(9);       // WS_CHILD: the menu argument is the child's id
  w->has_frame = (w->style & 0x00C00000) == 0x00C00000; // WS_CAPTION
  { char b[128]; const char *t = text_arg(ARG(2), wide, b, sizeof b); if (t) strncpy(w->title, t, sizeof w->title - 1); }
  s32 x = (s32)ARG(4), y = (s32)ARG(5), cx = (s32)ARG(6), cy = (s32)ARG(7);
  if (x == (s32)0x80000000) x = y = 0;                    // CW_USEDEFAULT
  if (cx == (s32)0x80000000) { cx = SCREEN_W * 3 / 4; cy = SCREEN_H * 3 / 4; }
  w->x = x; w->y = y; w->w = cx; w->h = cy;
  u64 mm = (uptr)calloc(1, 40 + 48 + 16), cs = mm + 40, rc = cs + 48;
  // MINMAXINFO: reserved, max size, max position, min track, max track
  M32(mm + 8) = SCREEN_W; M32(mm + 12) = SCREEN_H; M32(mm + 24) = 112; M32(mm + 28) = 27; M32(mm + 32) = SCREEN_W; M32(mm + 36) = SCREEN_H;
  // CREATESTRUCTA: lpCreateParams, hInstance, hMenu, hwndParent, cy, cx, y, x, style, lpszName, lpszClass, dwExStyle
  M32(cs) = (u32)ARG(11); M32(cs + 4) = w->instance; M32(cs + 8) = (u32)ARG(9); M32(cs + 12) = w->parent; M32(cs + 16) = (u32)cy; M32(cs + 20) = (u32)cx;
  M32(cs + 24) = (u32)y; M32(cs + 28) = (u32)x; M32(cs + 32) = (u32)ARG(3); M32(cs + 36) = (u32)ARG(2); M32(cs + 40) = (u32)ARG(1); M32(cs + 44) = w->exstyle;
  put_rect(rc, x, y, x + cx, y + cy);
  send(c, w, WM_GETMINMAXINFO, 0, mm);
  if (!send(c, w, WM_NCCREATE, 0, cs)) { w->alive = 0; free((void *)GP(mm)); RET(0); return; }
  send(c, w, WM_NCCALCSIZE, 0, rc);
  if ((s32)send(c, w, WM_CREATE, 0, cs) == -1) { w->alive = 0; free((void *)GP(mm)); RET(0); return; }
  free((void *)GP(mm));
  if (rt_trace) rt_log("window 0x%x \"%s\" class %s %dx%d style 0x%x", w->hwnd, w->title, k->name, cx, cy, (u32)ARG(3));
  if ((u32)ARG(3) & 0x10000000) show(c, w, 1); // WS_VISIBLE: shown as ShowWindow shows it, activated, with the focus
  RET(w->hwnd);
}
IMP(user32, CreateWindowExA) { create_window(c, 0); }
IMP(user32, CreateWindowExW) { create_window(c, 1); }
IMP(user32, IsWindowUnicode) { Window *w = window_of(ARG(0)); RET(w && w->wide); }
// A window that goes while it holds the display's mode takes the mode with it: the mode is put back as it was,
// which only this window's record knows. (Nothing more is said to the window: it is going.) One its full-screen
// device left behind gave the mode back at that Release: the mode there is now is not its own (another window's
// device may have set it, or the app with ChangeDisplaySettings) and stays.
static void destroy(Cpu *c, Window *w) {
  if (!w->alive) return;
  send(c, w, WM_DESTROY, 0, 0); send(c, w, WM_NCDESTROY, 0, 0);
  if (w->holds_mode) { SCREEN_W = w->back_sw; SCREEN_H = w->back_sh; if (rt_trace) rt_log("display mode %dx%d (window 0x%x destroyed in full screen)", SCREEN_W, SCREEN_H, w->hwnd); }
  w->full = w->holds_mode = 0; w->alive = 0; cursor_tell();
}
// What a window procedure passes on. WM_NCCREATE must answer TRUE for the window to be created; WM_CLOSE destroys.
IMP(user32, DefWindowProcA) {
  u32 msg = (u32)ARG(1); Window *w = window_of(ARG(0));
  switch (msg) {
  case WM_NCCREATE: case WM_ERASEBKGND: case WM_NCACTIVATE: RET(1); return;
  case WM_PAINT: if (w) w->needs_paint = 0; RET(0); return;   // BeginPaint and EndPaint: the client area is valid again
  case WM_CLOSE: if (w) destroy(c, w); RET(0); return;
  default: RET(0); return;
  }
}
IMP(user32, DefWindowProcW) { imp_user32_DefWindowProcA(c); }
IMP(user32, IsWindow) { RET(window_of(ARG(0)) != 0 || (u32)ARG(0) == DESKTOP_HWND); }
IMP(user32, GetDesktopWindow) { RET(DESKTOP_HWND); }
IMP(user32, GetClientRect) {
  Window *w = window_of(ARG(0)); s32 cw = SCREEN_W, ch = SCREEN_H;
  if (!w && (u32)ARG(0) != DESKTOP_HWND) { SET_LAST_ERROR(1400); RET(0); return; } // ERROR_INVALID_WINDOW_HANDLE
  if (w) client_size(w, &cw, &ch);
  put_rect(ARG(1), 0, 0, cw, ch); RET(1);
}
// WINDOWINFO (60 bytes; its size, +0, is the caller's and stays): the window's rectangle (+4), its client area on the
// screen (+20), style (+36), extended style (+40), whether it is active (+44), the frame's width and height (+48, +52), its
// class's atom (+56), the Windows it was made for (+58)
IMP(user32, GetWindowInfo) {
  u64 p = ARG(1); Window *w = window_of(ARG(0)), *front = focus_window(); s32 x, y, cw, ch;
  if (!w && (u32)ARG(0) != DESKTOP_HWND) { SET_LAST_ERROR(1400); RET(0); return; }
  if (!p) { SET_LAST_ERROR(87); RET(0); return; }
  if (M32(p) != 60) SET_LAST_ERROR(87);   // (and it is filled all the same)
  memset((void *)GP(p + 4), 0, 56); M16(p + 58) = 0x0501;
  if (!w) { put_rect(p + 4, 0, 0, SCREEN_W, SCREEN_H); put_rect(p + 20, 0, 0, SCREEN_W, SCREEN_H); M32(p + 36) = 0x96000000u; RET(1); return; }   // the desktop: WS_POPUP, WS_VISIBLE, WS_CLIPSIBLINGS, WS_CLIPCHILDREN
  for (int i = 0; front && front->style & 0x40000000 && i < 16; i++) front = window_of(front->parent);   // the active window is the one above a child (WS_CHILD) with the focus
  client_origin(w, &x, &y); client_size(w, &cw, &ch);
  s32 px = 0, py = 0;   // a child's place is kept within its parent's client area
  Window *up = w; for (int i = 0; i < 16 && up->style & 0x40000000 && (up = window_of(up->parent)); i++) { s32 ux, uy; client_origin(up, &ux, &uy); px += ux; py += uy; }
  put_rect(p + 4, px + w->x, py + w->y, px + w->x + w->w, py + w->y + w->h); put_rect(p + 20, px + x, py + y, px + x + cw, py + y + ch);
  M32(p + 36) = w->style; M32(p + 40) = w->exstyle; M32(p + 44) = front == w;
  M32(p + 48) = M32(p + 52) = w->has_frame ? FRAME : 0; M16(p + 56) = (u16)w->cls->atom; RET(1);
}
IMP(user32, GetWindowRect) {
  Window *w = window_of(ARG(0));
  if (!w && (u32)ARG(0) != DESKTOP_HWND) { SET_LAST_ERROR(1400); RET(0); return; }
  if (w) put_rect(ARG(1), w->x, w->y, w->x + w->w, w->y + w->h); else put_rect(ARG(1), 0, 0, SCREEN_W, SCREEN_H);
  RET(1);
}
// SetWindowPos(hwnd, after, x, y, cx, cy, flags): SWP_NOSIZE 1, SWP_NOMOVE 2, SWP_SHOWWINDOW 0x40, SWP_HIDEWINDOW 0x80
static void moved_or_sized(Cpu *c, Window *w, s32 x, s32 y, s32 cx, s32 cy, u32 flags) {
  u64 wp = (uptr)calloc(1, 28 + 40 + 16), mm = wp + 28, rc = mm + 40; // WINDOWPOS: hwnd, hwndInsertAfter, x, y, cx, cy, flags
  M32(wp) = w->hwnd; M32(wp + 8) = (u32)x; M32(wp + 12) = (u32)y; M32(wp + 16) = (u32)cx; M32(wp + 20) = (u32)cy; M32(wp + 24) = flags;
  send(c, w, WM_WINDOWPOSCHANGING, 0, wp);
  int sized = cx != w->w || cy != w->h, moved = x != w->x || y != w->y;
  if (sized) {
    M32(mm + 8) = SCREEN_W; M32(mm + 12) = SCREEN_H; M32(mm + 24) = 112; M32(mm + 28) = 27; M32(mm + 32) = SCREEN_W; M32(mm + 36) = SCREEN_H;
    send(c, w, WM_GETMINMAXINFO, 0, mm);
    put_rect(rc, x, y, x + cx, y + cy); send(c, w, WM_NCCALCSIZE, 0, rc);
  }
  w->x = x; w->y = y; w->w = cx; w->h = cy;
  send(c, w, WM_WINDOWPOSCHANGED, 0, wp);
  s32 cw, ch; client_size(w, &cw, &ch);
  if (sized) send(c, w, WM_SIZE, 0, (u32)(cw & 0xFFFF) | (u32)(ch & 0xFFFF) << 16);
  if (moved) send(c, w, WM_MOVE, 0, (u32)((w->x + (w->has_frame ? FRAME : 0)) & 0xFFFF) | (u32)((w->y + (w->has_frame ? FRAME + CAPTION : 0)) & 0xFFFF) << 16);
  free((void *)GP(wp)); cursor_tell();
}
// ---- for DXGI's swap chains (rt/windows/dxgi_swapchain.c): a window's client area, the display's mode, full screen ----
void rt_window_size(u64 hwnd, u32 *w, u32 *h) { s32 cw = SCREEN_W, ch = SCREEN_H; Window *x = window_of(hwnd); if (x) client_size(x, &cw, &ch); *w = (u32)cw; *h = (u32)ch; }
void rt_screen_size(u32 *w, u32 *h) { *w = (u32)SCREEN_W; *h = (u32)SCREEN_H; }
// the client area made w x h where the window is (IDXGISwapChain::ResizeTarget in a window), with the messages
// SetWindowPos sends (SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE)
int rt_window_resize(Cpu *c, u64 hwnd, u32 w, u32 h) {
  Window *x = window_of(hwnd); if (!x) return 0;
  moved_or_sized(c, x, x->x, x->y, (s32)w + (x->has_frame ? 2 * FRAME : 0), (s32)h + (x->has_frame ? 2 * FRAME + CAPTION : 0), 0x16);
  return 1;
}
// full screen (IDXGISwapChain::SetFullscreenState, and ResizeTarget while it is on): the display's mode becomes w x h
// and the window covers it without its frame; off: the mode and the window's place and frame as they were before.
// The mode to put back is the one there was when the window took the display's mode. A window its released device
// left behind (rt_window_fullscreen_mode) has given the mode back: taking the display again, it saves the mode there
// is then, and its place and frame to put back stay those from before; leaving full screen, it puts no mode back.
int rt_window_fullscreen(Cpu *c, u64 hwnd, int on, u32 w, u32 h) {
  Window *x = window_of(hwnd); if (!x) return 0;
  if (on) {
    if (!x->full) { x->full = 1; x->back_x = x->x; x->back_y = x->y; x->back_w = x->w; x->back_h = x->h; x->back_frame = x->has_frame; }
    if (!x->holds_mode) { x->holds_mode = 1; x->back_sw = SCREEN_W; x->back_sh = SCREEN_H; }
    SCREEN_W = (s32)w; SCREEN_H = (s32)h; x->has_frame = 0;
    if (rt_trace) rt_log("display mode %dx%d (full screen, window 0x%x)", SCREEN_W, SCREEN_H, x->hwnd);
    moved_or_sized(c, x, 0, 0, (s32)w, (s32)h, 0x14);
  } else if (x->full) {
    if (x->holds_mode) { SCREEN_W = x->back_sw; SCREEN_H = x->back_sh; }
    x->full = x->holds_mode = 0; x->has_frame = x->back_frame;
    if (rt_trace) rt_log("display mode %dx%d (out of full screen, window 0x%x)", SCREEN_W, SCREEN_H, x->hwnd);
    moved_or_sized(c, x, x->back_x, x->back_y, x->back_w, x->back_h, 0x14);
  }
  return 1;
}
// The display's mode alone, for a window that is in full screen, with no word to the window (Direct3D 9: d3d9.c).
// Off: the mode as it was before the window took it. The device that set it is released, and no window procedure
// runs from there. The window stays over where the mode was, without its frame, and keeps its place and frame to put
// back for when it leaves full screen (rt_window_fullscreen); the mode is no longer its own, so nothing later puts
// "its" mode back over one set since. On: the mode is w x h again, for a full-screen device made since on the window
// as it stayed, and the mode to put back is the one there is now.
void rt_window_fullscreen_mode(u64 hwnd, int on, u32 w, u32 h) {
  Window *x = window_of(hwnd); if (!x || !x->full || (!on && !x->holds_mode)) return;
  if (on && !x->holds_mode) { x->back_sw = SCREEN_W; x->back_sh = SCREEN_H; }
  s32 sw = on ? (s32)w : x->back_sw, sh = on ? (s32)h : x->back_sh;
  x->holds_mode = on;
  if (sw == SCREEN_W && sh == SCREEN_H) return;
  SCREEN_W = sw; SCREEN_H = sh;
  if (rt_trace) rt_log("display mode %dx%d (%s, window 0x%x still in full screen)", SCREEN_W, SCREEN_H, on ? "a full-screen device again" : "its full-screen device released", x->hwnd);
}
static void show(Cpu *c, Window *w, int visible) {
  u32 bit = visible ? 0x10000000u : 0;   // WS_VISIBLE: SetWindowLong may have set the style without it, or with it
  if (w->visible == visible) { w->style = (w->style & ~0x10000000u) | bit; return; }
  send(c, w, WM_SHOWWINDOW, (u64)visible, 0);
  w->visible = visible; w->style = (w->style & ~0x10000000u) | bit; w->needs_paint = visible;
  if (visible) { // it becomes the active window with the keyboard focus
    focus_hwnd = w->hwnd;
    send(c, w, WM_ACTIVATEAPP, 1, 0); send(c, w, WM_NCACTIVATE, 1, 0); send(c, w, WM_ACTIVATE, 1, 0); send(c, w, WM_SETFOCUS, 0, 0);
    s32 cw, ch; client_size(w, &cw, &ch);
    send(c, w, WM_SIZE, 0, (u32)(cw & 0xFFFF) | (u32)(ch & 0xFFFF) << 16);
  }
  cursor_tell();
}
void imp_user32_SetForegroundWindow(Cpu *c);
IMP(user32, SetWindowPos) {
  Window *w = window_of(ARG(0)); u32 flags = (u32)ARG(6);
  if (!w) { SET_LAST_ERROR(1400); RET(0); return; }
  s32 x = (flags & 2) ? w->x : (s32)ARG(2), y = (flags & 2) ? w->y : (s32)ARG(3), cx = (flags & 1) ? w->w : (s32)ARG(4), cy = (flags & 1) ? w->h : (s32)ARG(5);
  moved_or_sized(c, w, x, y, cx, cy, flags);
  if (flags & 0x40) show(c, w, 1); else if (flags & 0x80) show(c, w, 0);
  RET(1);
}
IMP(user32, ShowWindow) { // SW_HIDE is 0; every other command shows
  Window *w = window_of(ARG(0));
  if (!w) { RET(0); return; }
  int was = w->visible; show(c, w, (u32)ARG(1) != 0); RET(was);
}
IMP(user32, ShowWindowAsync) { imp_user32_ShowWindow(c); }
IMP(user32, SwitchToThisWindow) { imp_user32_SetForegroundWindow(c); }
IMP(user32, AllowSetForegroundWindow) { RET(1); }
IMP(user32, FlashWindow) { Window *w = window_of(ARG(0)); RET(w && w->hwnd == focus_hwnd); }   // whether it was active before: there is no caption to flash
IMP(user32, UpdateWindow) { RET(1); }
// (window, x, y, width, height, repaint)
IMP(user32, MoveWindow) {
  Window *w = window_of(ARG(0)); if (!w) { SET_LAST_ERROR(1400); RET(0); return; }
  moved_or_sized(c, w, (s32)ARG(1), (s32)ARG(2), (s32)ARG(3), (s32)ARG(4), 0x14);   // SWP_NOZORDER | SWP_NOACTIVATE
  RET(1);
}
IMP(user32, DestroyWindow) { Window *w = window_of(ARG(0)); if (w) destroy(c, w); RET(w != 0); }
// A thread's message queue holds WM_QUIT once it is posted, and WM_PAINT for a window that was shown and not painted
// since: that one stays due until the window is validated (DefWindowProcA does it), as on Windows. Input does
// not arrive as messages yet. PeekMessageA(MSG *, window, first, last, flags). MSG: hwnd, message, wParam, lParam, time, pt.x, pt.y
static int wanted(Cpu *c, u32 msg) { u32 lo = (u32)ARG(2), hi = (u32)ARG(3); return (!lo && !hi) || (msg >= lo && msg <= hi); }

// Posted messages: input, WM_CHAR from TranslateMessage, timers. MSG: hwnd, message, wParam, lParam, time, pt.x, pt.y
typedef struct { u32 hwnd, msg, wp, lp, time; s32 x, y; int input; } Msg;   // input: the mouse's, not a program's own
enum { QUEUE = 256 };
// Each thread has a queue of its own, as on Windows: of the messages posted to it and to the windows it made, and of its
// WM_QUIT. It is made when the thread makes a window, looks for a message or posts one to itself; a thread without one is posted none
typedef struct Queue { struct Queue *next; u32 thread; Msg q[QUEUE]; unsigned head, tail; int quit; u32 quit_code; } Queue;   // head: the next to take
static Queue *queues;
static pthread_mutex_t q_lock = PTHREAD_MUTEX_INITIALIZER;
Object *rt_thread_object(u32 id);   // process.c
static int thread_runs(u32 id) { if (id == rt_main_thread->id) return 1; Object *o = rt_thread_object(id); return o && !o->signaled; }
static Queue *queue_of(u32 thread, int make) {   // (q_lock is held)
  Queue *q = queues, *old = 0;
  for (; q; q = q->next) if (q->thread == thread) return q;
  if (!make) return 0;
  for (q = queues; q && !old; q = q->next) if (!thread_runs(q->thread)) old = q;   // (one an ended thread left)
  if (old) { old->head = old->tail = 0; old->quit = 0; old->thread = thread; return old; }
  q = calloc(1, sizeof *q); if (!q) return 0;
  q->thread = thread; q->next = queues; return queues = q;
}
static s32 cursor_x = 512, cursor_y = 384;                 // the cursor, in screen coordinates
static int queue_message(u32 thread, u32 hwnd, u32 msg, u32 wp, u32 lp, int input) {   // whether the queue had room
  if (rt_trace > 2) rt_log("post 0x%x to 0x%x (thread %u): 0x%x 0x%x", msg, hwnd, thread, wp, lp);
  pthread_mutex_lock(&q_lock);
  Queue *q = queue_of(thread, 1);
  int room = q && q->tail - q->head < QUEUE;
  if (room) q->q[q->tail++ % QUEUE] = (Msg){hwnd, msg, wp, lp, (u32)(rt_uptime_us() / 1000), cursor_x, cursor_y, input};   // full: Windows drops input too when a queue is not read
  pthread_mutex_unlock(&q_lock);
  return room;
}
static u32 thread_of(u32 hwnd) { Window *w = window_of(hwnd); return w ? w->thread : rt_main_thread->id; }
static int post(u32 hwnd, u32 msg, u32 wp, u32 lp) { return queue_message(thread_of(hwnd), hwnd, msg, wp, lp, 0); }
static void post_mouse(u32 hwnd, u32 msg, u32 wp, u32 lp) { queue_message(thread_of(hwnd), hwnd, msg, wp, lp, 1); }
// messages posted from elsewhere in the runtime (winmm's MM_WOM_DONE): to a window, and to a thread
void rt_window_post(u64 hwnd, u32 msg, u64 wp, u64 lp) { post((u32)hwnd, msg, (u32)wp, (u32)lp); }
void rt_thread_post(u32 thread, u32 msg, u64 wp, u64 lp) { if (thread_runs(thread)) queue_message(thread, 0, msg, (u32)wp, (u32)lp, 0); }
int win32_post(u32 hwnd, u32 msg, u32 wp, u32 lp) { return post(hwnd, msg, wp, lp); }   // whether there was room for it
static Window *focus_window(void) {
  Window *w = window_of(focus_hwnd);
  if (!w) for (unsigned i = 0; i < window_count; i++) if (windows[i].alive && windows[i].visible) { w = &windows[i]; break; }
  return w;
}
static void client_origin(const Window *w, s32 *x, s32 *y) { *x = w->x + (w->has_frame ? FRAME : 0); *y = w->y + (w->has_frame ? FRAME + CAPTION : 0); }
// the virtual key a message carries: the generic one for the shifts, controls and alts, as Windows sends
static u32 message_vk(u32 scan) { u32 vk = input_vk_of_scan(scan); return vk == 0xA0 || vk == 0xA1 ? 0x10 : vk == 0xA2 || vk == 0xA3 ? 0x11 : vk == 0xA4 || vk == 0xA5 ? 0x12 : vk; }
// ClipCursor's rectangle, in screen coordinates, which the cursor does not leave; else the screen's
// (ClipCursor's ends when the display's mode changes, as on Windows)
static s32 clip[4], clip_mode[2]; static int clipped;
void win32_clip_rect(s32 r[4]) {
  s32 all[4] = {0, 0, SCREEN_W, SCREEN_H}; memcpy(r, all, sizeof all); if (!clipped || clip_mode[0] != SCREEN_W || clip_mode[1] != SCREEN_H) return;
  for (int i = 0; i < 4; i++) { s32 most = i & 1 ? SCREEN_H : SCREEN_W; r[i] = clip[i] < 0 ? 0 : clip[i] > most ? most : clip[i]; }
  for (int i = 0; i < 2; i++) if (r[i + 2] <= r[i]) { if (r[i] >= all[i + 2]) r[i] = all[i + 2] - 1; r[i + 2] = r[i] + 1; }   // (an empty one holds it in one place)
}
static void cursor_clamp(void) {
  if (clip_mode[0] != SCREEN_W || clip_mode[1] != SCREEN_H) clipped = 0;
  s32 r[4]; win32_clip_rect(r);
  if (cursor_x < r[0]) cursor_x = r[0]; if (cursor_x >= r[2]) cursor_x = r[2] - 1;
  if (cursor_y < r[1]) cursor_y = r[1]; if (cursor_y >= r[3]) cursor_y = r[3] - 1;
}
// The pointer the page draws (rt/input.c's input_pointer), as in rt/windows-x64/desktop.c: an arrow at the cursor over the
// window in front, while SetCursor's last cursor is one, ShowCursor's count is 0 or more and no DirectInput mouse is
// exclusive. A class's cursor is not looked at. What it is told is what the log says: whether it is drawn, and where in the
// window (each place with SW_TRACE=2)
static u32 cursor_now; static int cursor_drawn; static s32 cursor_count;   // SetCursor's last, and whether it shows anything; ShowCursor's count
static pthread_mutex_t cursor_lock = PTHREAD_MUTEX_INITIALIZER;   // those, ClipCursor's rectangle, and what the page is told of them
static void cursor_tell(void) {
  pthread_mutex_lock(&cursor_lock); cursor_clamp();
  Window *w = focus_window(); s32 ox = 0, oy = 0, cw = 0, ch = 0;
  if (w) { client_origin(w, &ox, &oy); client_size(w, &cw, &ch); }
  static u32 told; u32 p = input_pointer(cursor_drawn && cursor_count >= 0 && !input_mouse_exclusive, cursor_x - ox, cursor_y - oy, (u32)cw, (u32)ch), was = told;
  told = p; pthread_mutex_unlock(&cursor_lock);
  if (!rt_trace || p == was) return;
  if (!p) rt_log("the pointer is not drawn");   // (the word's two parts of 14 bits: x and y of 16384 of the window's size)
  else if (!was || rt_trace > 1) rt_log("the pointer is drawn at %u,%u", ((p & 0x3FFF) * (u32)cw + 0x3FFF) >> 14, ((p >> 14 & 0x3FFF) * (u32)ch + 0x3FFF) >> 14);
}
static u32 input_seen;
// The keys (by scan code) and buttons down once the event being looked at happened. rt/input.c says what is down now, after
// every event it has taken: a key let go in the same look would count for what came before it
static u8 held_keys[256], held_buttons[5];
static u8 pressed_with[256];   // each key's last press: 1, with Shift down | 2, with Ctrl | 4 (TranslateMessage's character)
static u32 mouse_keys(void) { // MK_*
  const u8 *b = held_buttons, *k = held_keys;
  return (b[0] ? 1 : 0) | (b[1] ? 2 : 0) | (b[2] ? 0x10 : 0) | (b[3] ? 0x20 : 0) | (b[4] ? 0x40 : 0) | (k[0x2A] || k[0x36] ? 4 : 0) | (k[0x1D] || k[0x9D] ? 8 : 0);
}
// rt/input.c's events since the last look, as the messages Windows would post for them
static void take_input(void) {
  input_poll(); win32_look_at_devices();
  if (input_close_asked()) { Window *w = focus_window(); if (w) post(w->hwnd, WM_CLOSE, 0, 0); }
  u32 n = input_event_count();
  if (n - input_seen > 1024) {   // (events were lost: what is down is what it is now)
    input_seen = n - 1024; memcpy(held_keys, input_keys(), sizeof held_keys); memcpy(held_buttons, input_mouse_buttons(), sizeof held_buttons);
  }
  for (; input_seen < n; input_seen++) {
    const InputEvent *e = input_event(input_seen); if (!e) continue;
    if (e->kind == INPUT_KEY) held_keys[e->code & 0xFF] = e->value != 0; else if (e->kind == INPUT_BUTTON && e->code < 5) held_buttons[e->code] = e->value != 0;
    Window *w = focus_window();
    if (rt_trace > 2) rt_log("input event %u: kind %u code %u value %d (window 0x%x)", input_seen, e->kind, e->code, e->value, w ? w->hwnd : 0);
    if (!w) continue;
    int alt = held_keys[0x38] || held_keys[0xB8];
    if (e->kind == INPUT_KEY) {
      u32 scan = e->code, vk = message_vk(scan);
      if (e->value) pressed_with[scan & 0xFF] = 1 | (held_keys[0x2A] || held_keys[0x36] ? 2 : 0) | (held_keys[0x1D] || held_keys[0x9D] ? 4 : 0);
      u32 lp = 1 | (scan & 0x7F) << 16 | (scan & 0x80 ? 1u << 24 : 0) | (alt ? 1u << 29 : 0) | (e->value ? 0 : 3u << 30);
      int sys = alt || vk == 0x12 || vk == 0x79;   // with Alt down, Alt itself, and F10: WM_SYSKEYDOWN / WM_SYSKEYUP
      u32 msg = (e->value ? 0x100 : 0x101) + (sys ? 4 : 0);
      if (win32_raw_key(scan, vk, msg, e->value != 0, w->hwnd)) post(w->hwnd, msg, vk, lp);
    } else if (e->kind != INPUT_KEY && input_mouse_exclusive) {
      continue;   // a mouse DirectInput holds exclusively: no messages, and the cursor does not move
    } else if (e->kind == INPUT_AXIS && e->code < 2) {
      static s32 motion[2];   // what one motion's raw input says: the x and the y events' together
      if (e->code == 0) cursor_x += e->value; else cursor_y += e->value;
      motion[e->code] = e->value;
      pthread_mutex_lock(&cursor_lock); cursor_clamp(); pthread_mutex_unlock(&cursor_lock);
      s32 ox, oy; client_origin(w, &ox, &oy);
      // one WM_MOUSEMOVE for the x and y of one motion: the y event's
      const InputEvent *next = input_event(input_seen + 1);
      if (e->code == 0 && next && next->kind == INPUT_AXIS && next->code == 1 && next->sequence == e->sequence) continue;
      u32 wp = mouse_keys();
      int legacy = win32_raw_mouse(0, 0, motion[0], motion[1], w->hwnd); motion[0] = motion[1] = 0;
      if (legacy) post_mouse(w->hwnd, 0x200, wp, (u32)((cursor_x - ox) & 0xFFFF) | (u32)((cursor_y - oy) & 0xFFFF) << 16);
    } else if (e->kind == INPUT_AXIS && e->code == 2) {
      // WM_MOUSEWHEEL: screen coordinates; raw: RI_MOUSE_WHEEL, the notches (120 each) as the data
      if (win32_raw_mouse(0x400, (u32)e->value, 0, 0, w->hwnd)) post_mouse(w->hwnd, 0x20A, mouse_keys() | (u32)(e->value & 0xFFFF) << 16, (u32)(cursor_x & 0xFFFF) | (u32)(cursor_y & 0xFFFF) << 16);
    } else if (e->kind == INPUT_BUTTON) {
      static const u32 down[5] = {0x201, 0x204, 0x207, 0x20B, 0x20B};
      s32 ox, oy; client_origin(w, &ox, &oy);
      // wParam: the buttons and keys down once this happened (MK_*), as for WM_MOUSEMOVE; an X button's number in the high word
      u32 msg = down[e->code < 5 ? e->code : 0] + (e->value ? 0 : 1), wp = mouse_keys() | (e->code >= 3 ? (e->code - 2) << 16 : 0);
      // (raw: RI_MOUSE_BUTTON_1_DOWN 1, _1_UP 2; then 2, 3 (middle), 4, 5)
      if (win32_raw_mouse(e->code < 5 ? 1u << (2 * e->code + (e->value ? 0 : 1)) : 0, 0, 0, 0, w->hwnd)) post_mouse(w->hwnd, msg, wp, (u32)((cursor_x - ox) & 0xFFFF) | (u32)((cursor_y - oy) & 0xFFFF) << 16);
    }
  }
  cursor_tell();
}
// (one thread at a time: what one takes in goes to the queue of the window it is for, whoever looks)
static void pump_input(void) { static pthread_mutex_t one = PTHREAD_MUTEX_INITIALIZER; if (pthread_mutex_trylock(&one)) return; take_input(); pthread_mutex_unlock(&one); }
// SetTimer: a window's timers post WM_TIMER (0x113) when due, or call their procedure
typedef struct { u32 hwnd, id, ms, proc; u64 due; int used; u32 thread; } Timer;   // thread: whose queue it is said in
static Timer timers[16];
static u32 last_message_time; static s32 last_message_x, last_message_y;
IMP(user32, GetMessageTime) { RET(last_message_time); }   // of the message last taken from the queue
IMP(user32, GetMessagePos) { RET((u32)(last_message_x & 0xFFFF) | (u32)(last_message_y & 0xFFFF) << 16); }   // where the cursor was at that message
static void put_msg(u64 m, const Msg *q) { last_message_time = q->time; last_message_x = q->x; last_message_y = q->y; M32(m) = q->hwnd; M32(m + 4) = q->msg; M32(m + 8) = q->wp; M32(m + 12) = q->lp; M32(m + 16) = q->time; M32(m + 20) = (u32)q->x; M32(m + 24) = (u32)q->y; }
// Before a message of the mouse is given to the program, the window it is for is asked for its cursor (WM_SETCURSOR 0x20,
// HTCLIENT and the message), unless the mouse is captured: a game that draws its own pointer may hide Windows' there. What
// DefWindowProc does on Windows, set the class's cursor, is not done
static void ask_cursor(Cpu *c, const Msg *q) {
  Window *w = q->input && !window_of(capture_hwnd) ? window_of(q->hwnd) : 0; if (w) send(c, w, 0x20, w->hwnd, 1 | q->msg << 16);
}
// The calling thread's next message for PeekMessageA / GetMessageA (MSG *, window, first, last, flags): posted ones first,
// then WM_PAINT, then timers; WM_QUIT when nothing else is there
static int next_message(Cpu *c, u64 m, int remove) {
  u32 me = THREAD(c)->id;
  pump_input();
  pthread_mutex_lock(&q_lock);
  Queue *mine = queue_of(me, 1);
  if (mine) for (unsigned k = mine->head; k != mine->tail; k++) {
    Msg *q = &mine->q[k % QUEUE];
    if (!wanted(c, q->msg) || (ARG(1) && (u32)ARG(1) != q->hwnd)) continue;
    Msg got = *q;
    if (remove) { for (unsigned j = k; j != mine->head; j--) mine->q[j % QUEUE] = mine->q[(j - 1) % QUEUE]; mine->head++; }
    pthread_mutex_unlock(&q_lock);
    if (remove) ask_cursor(c, &got);
    put_msg(m, &got); return 1;
  }
  pthread_mutex_unlock(&q_lock);
  if (wanted(c, WM_PAINT)) for (unsigned i = 0; i < window_count; i++) {
    Window *w = &windows[i];
    if (!w->alive || w->thread != me || !w->visible || !w->needs_paint || (ARG(1) && (u32)ARG(1) != w->hwnd)) continue;
    Msg p = {w->hwnd, WM_PAINT, 0, 0, (u32)(rt_uptime_us() / 1000), cursor_x, cursor_y}; put_msg(m, &p);
    return 1;
  }
  u64 now = rt_uptime_us();
  if (wanted(c, 0x113)) for (unsigned i = 0; i < 16; i++) {
    Timer *t = &timers[i];
    if (!t->used || t->thread != me || now < t->due || (ARG(1) && (u32)ARG(1) != t->hwnd)) continue;
    if (remove) t->due = now + 1000ull * t->ms;
    Msg p = {t->hwnd, 0x113, t->id, t->proc, (u32)(now / 1000), cursor_x, cursor_y}; put_msg(m, &p);
    return 1;
  }
  if (mine && wanted(c, WM_QUIT)) {   // (a queue is never freed, and another thread may post to this one)
    pthread_mutex_lock(&q_lock); int quit = mine->quit; Msg p = {0, WM_QUIT, mine->quit_code, 0, (u32)(now / 1000), cursor_x, cursor_y}; if (remove) mine->quit = 0; pthread_mutex_unlock(&q_lock);
    if (quit) put_msg(m, &p);
    return quit;
  }
  return 0;
}
IMP(user32, PostQuitMessage) {
  pthread_mutex_lock(&q_lock); Queue *q = queue_of(my_thread(c), 1); if (q) { q->quit = 1; q->quit_code = (u32)ARG(0); } pthread_mutex_unlock(&q_lock);
}
// The app is at its message queue, and waits there or not: a DirectDraw front buffer it drew into is shown (directdraw.c)
__attribute__((weak)) void rt_ddraw_pump(int idle);
static void at_queue(int idle) { if (rt_ddraw_pump) rt_ddraw_pump(idle); }
IMP(user32, PeekMessageA) { at_queue(0); RET(next_message(c, ARG(0), (u32)ARG(4) & 1)); }   // PM_REMOVE
IMP(user32, PeekMessageW) { at_queue(0); RET(next_message(c, ARG(0), (u32)ARG(4) & 1)); }
// GetMessageA waits for a message; FALSE for WM_QUIT
IMP(user32, GetMessageA) {
  while (!next_message(c, ARG(0), 1)) { at_queue(1); if (rt_clock_virtual()) rt_clock_sleep(1000); else { struct timespec t = {0, 1000000}; nanosleep(&t, 0); } }
  RET(M32(ARG(0) + 4) != WM_QUIT);
}
IMP(user32, GetMessageW) { imp_user32_GetMessageA(c); }
// MsgWaitForMultipleObjects(count, handles, all, ms, QS_* mask): as WaitForMultipleObjects, and count for a message of any
// kind for the calling thread (the mask is taken as QS_ALLINPUT), waiting, posted or due
static int message_waiting(Cpu *c) {
  u32 me = THREAD(c)->id;
  pump_input(); pthread_mutex_lock(&q_lock); Queue *q = queue_of(me, 1); int some = q && (q->head != q->tail || q->quit); pthread_mutex_unlock(&q_lock);
  for (unsigned i = 0; i < window_count; i++) some |= windows[i].alive && windows[i].thread == me && windows[i].visible && windows[i].needs_paint;
  u64 now = rt_uptime_us(); for (unsigned i = 0; i < 16; i++) some |= timers[i].used && timers[i].thread == me && now >= timers[i].due;
  return some;
}
IMP(user32, MsgWaitForMultipleObjects) {
  u32 n = (u32)ARG(0), all = ARG(2) != 0, ms = (u32)ARG(3); u64 hs[64], start = rt_uptime_us();
  if (n > 63) { SET_LAST_ERROR(87); RET(0xFFFFFFFFu); return; }
  for (u32 i = 0; i < n; i++) hs[i] = M32(ARG(1) + 4 * i);
  for (;;) {
    if (message_waiting(c)) { RET(n); return; }
    if (n) { u32 r = rt_wait(c, n, hs, (int)all, 0); if (r != 0x102) { RET(r); return; } }   // WAIT_TIMEOUT
    if (ms != 0xFFFFFFFFu && rt_uptime_us() - start >= 1000ull * ms) { RET(0x102); return; }
    at_queue(1);
    if (rt_clock_virtual()) rt_clock_sleep(1000); else { struct timespec t = {0, 1000000}; nanosleep(&t, 0); }
  }
}
// (window, message, wParam, lParam): at the end of its thread's queue, the caller's for no window; a window that is not there (or a full queue) fails
static void post_message(Cpu *c) {
  u32 hwnd = (u32)ARG(0);
  if (hwnd && hwnd != 0xFFFF && !window_of(hwnd)) { SET_LAST_ERROR(1400); RET(0); return; }
  if (!queue_message(hwnd ? thread_of(hwnd) : my_thread(c), hwnd, (u32)ARG(1), (u32)ARG(2), (u32)ARG(3), 0)) { SET_LAST_ERROR(1816); RET(0); return; }   // ERROR_NOT_ENOUGH_QUOTA
  RET(1);
}
IMP(user32, PostMessageA) { post_message(c); }
IMP(user32, PostMessageW) { post_message(c); }
// (thread, message, wParam, lParam): ERROR_INVALID_THREAD_ID for no thread, and for one that has no queue yet
IMP(user32, PostThreadMessageW) {
  u32 id = (u32)ARG(0); int has = id == THREAD(c)->id || id == rt_main_thread->id;
  if (!has && thread_runs(id)) {
    pthread_mutex_lock(&q_lock); has = queue_of(id, 0) != 0; pthread_mutex_unlock(&q_lock);
    static int told; if (!has && !told++) rt_log("user32: PostThreadMessage to thread %u, which has no message queue yet (no window, no look for a message): message 0x%x is refused, as on Windows", id, (u32)ARG(1));
  }
  if (!has) { SET_LAST_ERROR(1444); RET(0); return; }
  if (!queue_message(id, 0, (u32)ARG(1), (u32)ARG(2), (u32)ARG(3), 0)) { SET_LAST_ERROR(1816); RET(0); return; }   // ERROR_NOT_ENOUGH_QUOTA
  RET(1);
}
IMP(user32, PostThreadMessageA) { imp_user32_PostThreadMessageW(c); }
IMP(user32, SetTimer) { // (window, id, ms, procedure): the id (a new one for a window of 0)
  u32 hwnd = (u32)ARG(0), id = (u32)ARG(1);
  int k = -1; for (int i = 0; i < 16; i++) if (timers[i].used && timers[i].hwnd == hwnd && timers[i].id == id && hwnd) k = i;
  if (k < 0) for (int i = 0; i < 16; i++) if (!timers[i].used) { k = i; break; }
  if (k < 0) { RET(0); return; }
  if (!hwnd) id = 0x7000 + (u32)k;
  timers[k] = (Timer){hwnd, id, (u32)ARG(2) ? (u32)ARG(2) : 10, (u32)ARG(3), rt_uptime_us() + 1000ull * ((u32)ARG(2) ? (u32)ARG(2) : 10), 1, hwnd ? thread_of(hwnd) : my_thread(c)};
  RET(id);
}
IMP(user32, KillTimer) { for (int i = 0; i < 16; i++) if (timers[i].used && timers[i].hwnd == (u32)ARG(0) && timers[i].id == (u32)ARG(1)) { timers[i].used = 0; RET(1); return; } RET(0); }
// TranslateMessage: a key that makes a character posts WM_CHAR after it (rt/input.c's input_char_of: a US keyboard,
// Caps Lock off). As Windows does, it returns nonzero for any key message (WM_KEYDOWN, WM_KEYUP, WM_SYSKEYDOWN,
// WM_SYSKEYUP), with a character or not, and zero for the others.
IMP(user32, TranslateMessage) {
  u64 m = ARG(0); u32 msg = M32(m + 4);
  if (msg < 0x100 || msg > 0x105 || msg == 0x102 || msg == 0x103) { RET(0); return; }
  if (msg == 0x101 || msg == 0x105) { RET(1); return; }
  u32 scan = (M32(m + 12) >> 16 & 0x7F) | (M32(m + 12) & (1u << 24) ? 0x80 : 0), with = pressed_with[scan]; const u8 *k = input_keys();
  if (!with) with = 1 | (k[0x2A] || k[0x36] ? 2 : 0) | (k[0x1D] || k[0x9D] ? 4 : 0);   // (a key the app made up)
  u32 ch = input_char_of(scan, with >> 1 & 1, with >> 2 & 1);
  if (!ch) { RET(1); return; }
  pthread_mutex_lock(&q_lock); Queue *q = queue_of(THREAD(c)->id, 1);
  // first in the queue: the character comes before anything posted after the key
  if (q && q->tail - q->head < QUEUE) { q->head--; q->q[q->head % QUEUE] = (Msg){M32(m), msg == 0x104 ? 0x106u : 0x102u, ch, M32(m + 12), M32(m + 16), cursor_x, cursor_y}; }
  pthread_mutex_unlock(&q_lock);
  RET(1);
}
IMP(user32, DispatchMessageA) {
  u64 m = ARG(0); u32 msg = M32(m + 4);
  if (msg == 0x113 && M32(m + 12)) { RET(rt_guest_call(c, M32(m + 12), M32(m), 0x113, M32(m + 8), (u32)(rt_uptime_us() / 1000))); return; }   // a timer's procedure
  Window *w = window_of(M32(m)); RET(w ? send(c, w, msg, M32(m + 8), M32(m + 12)) : 0);
}
IMP(user32, DispatchMessageW) { imp_user32_DispatchMessageA(c); }
IMP(user32, SendMessageA) { Window *w = window_of(ARG(0)); RET(w ? send(c, w, (u32)ARG(1), ARG(2), ARG(3)) : 0); }
IMP(user32, SendMessageW) { imp_user32_SendMessageA(c); }
// (window, message, wParam, lParam, flags, timeout, &result): the windows are this process's, so it is a call
IMP(user32, SendMessageTimeoutW) {
  Window *w = window_of(ARG(0)); if (!w) { SET_LAST_ERROR(1400); RET(0); return; }
  u64 out = ARG(6); u32 r = (u32)send(c, w, (u32)ARG(1), ARG(2), ARG(3));
  if (out) M32(out) = r;
  RET(1);
}
IMP(user32, CallWindowProcA) { RET(ARG(0) ? rt_guest_call(c, ARG(0), ARG(1), ARG(2), ARG(3), ARG(4)) : 0); }
IMP(user32, CallWindowProcW) { imp_user32_CallWindowProcA(c); }
// a message number for a name of 1 to 255 characters: the same number for the same name, as other windows would learn
// it. The names lie one after another in the runtime's own data (a block for each would move the app's)
static u32 registered_message(Cpu *c, const char *name) {
  static char names[16384]; static u32 count, end; static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
  u32 n = (u32)strlen(name), i = 0;
  if (!n || n > 255) { SET_LAST_ERROR(n ? 87 : 123); return 0; }   // ERROR_INVALID_PARAMETER, ERROR_INVALID_NAME
  pthread_mutex_lock(&lock);
  const char *p = names;
  for (; i < count && strcasecmp(p, name); i++) p += strlen(p) + 1;
  int full = i == count && (count == 256 || end + n + 1 > sizeof names);
  if (i == count && !full) { memcpy(names + end, name, n + 1); end += n + 1; count++; }
  pthread_mutex_unlock(&lock);
  if (full) { rt_log("user32: no room for one more registered message or clipboard format: \"%s\"", name); SET_LAST_ERROR(8); return 0; }
  return 0xC100 + i;
}
IMP(user32, RegisterWindowMessageA) { RET(registered_message(c, GSTR(ARG(0)))); }
IMP(user32, RegisterWindowMessageW) { char b[257]; narrow(b, sizeof b, ARG(0)); RET(registered_message(c, b)); }
// a clipboard format's number comes from the same table of names as a message's, as on Windows (MFC registers its own)
IMP(user32, RegisterClipboardFormatA) { RET(registered_message(c, GSTR(ARG(0)))); }
// ---- painting: a window's whole client area is what is to paint, from the time it is shown or invalidated until
// it is validated (BeginPaint, ValidateRect, DefWindowProc's WM_PAINT) ----
IMP(user32, ValidateRect) { Window *w = window_of(ARG(0)); if (w) w->needs_paint = 0; RET(w != 0); }
// (window, RECT *, erase): whether there is anything to paint, and the rectangle
IMP(user32, GetUpdateRect) {
  Window *w = window_of(ARG(0)); s32 cw = 0, ch = 0; int due = w && w->visible && w->needs_paint;
  if (due) client_size(w, &cw, &ch);
  if (ARG(1)) put_rect(ARG(1), 0, 0, cw, ch);
  RET(due);
}
// (window, PAINTSTRUCT *: hdc, fErase, rcPaint, fRestore, fIncUpdate, 32 reserved bytes): the window's DC
IMP(user32, BeginPaint) {
  Window *w = window_of(ARG(0)); u64 ps = ARG(1); if (!w || !ps) { RET(0); return; }
  s32 cw = 0, ch = 0; if (w->needs_paint) client_size(w, &cw, &ch);
  u32 dc = 0x01000000u | (w->hwnd & 0xFFFFFF);
  memset((void *)GP(ps), 0, 64); M32(ps) = dc; put_rect(ps + 8, 0, 0, cw, ch);
  w->needs_paint = 0; RET(dc);
}
IMP(user32, EndPaint) { RET(1); }
IMP(user32, InvalidateRect) { Window *w = window_of(ARG(0)); if (w) w->needs_paint = 1; RET(1); }
// ---- focus, activation, the cursor ----
IMP(user32, GetForegroundWindow) { Window *w = focus_window(); RET(w ? w->hwnd : 0); }
IMP(user32, GetActiveWindow) { Window *w = focus_window(); RET(w ? w->hwnd : 0); }
IMP(user32, SetForegroundWindow) { if (window_of(ARG(0))) focus_hwnd = (u32)ARG(0); RET(window_of(ARG(0)) != 0); }
IMP(user32, SetFocus) { u32 old = focus_hwnd; if (window_of(ARG(0))) focus_hwnd = (u32)ARG(0); RET(old); }
IMP(user32, GetFocus) { RET(window_of(focus_hwnd) ? focus_hwnd : 0); }
IMP(user32, GetCapture) { RET(window_of(capture_hwnd) ? capture_hwnd : 0); }
// (window): the window that was active before; the window gets the keyboard focus, as an activated window does
IMP(user32, SetActiveWindow) { Window *o = focus_window(); u32 old = o ? o->hwnd : 0; if (window_of(ARG(0))) focus_hwnd = (u32)ARG(0); RET(window_of(ARG(0)) ? old : 0); }
IMP(user32, BringWindowToTop) { RET(window_of(ARG(0)) != 0); }   // the page shows one window's client area: no order to change
// (thread, thread, attach): the threads of this process share one input state already
IMP(user32, AttachThreadInput) { RET(1); }
IMP(user32, SetCapture) { u32 old = capture_hwnd; capture_hwnd = (u32)ARG(0); RET(old); }
IMP(user32, ReleaseCapture) { capture_hwnd = 0; RET(1); }
IMP(user32, ClipCursor) { pthread_mutex_lock(&cursor_lock); clipped = 0; if (ARG(0)) { for (int i = 0; i < 4; i++) clip[i] = (s32)M32(ARG(0) + 4 * i); clip_mode[0] = SCREEN_W; clip_mode[1] = SCREEN_H; clipped = 1; } pthread_mutex_unlock(&cursor_lock); cursor_tell(); RET(1); }   // (RECT * or 0)
IMP(user32, IsIconic) { RET(0); }
IMP(user32, CloseWindow) { RET(window_of(ARG(0)) != 0); }   // minimizes: the page has nothing to minimize to
IMP(user32, GetCursorPos) { pump_input(); if (rt_trace > 2) rt_log("GetCursorPos %d,%d", cursor_x, cursor_y); M32(ARG(0)) = (u32)cursor_x; M32(ARG(0) + 4) = (u32)cursor_y; RET(1); }
IMP(user32, GetKeyState) { // the key's state as of the messages read; bit 0 toggles (left at 0)
  pump_input(); int s = input_scan_of_vk((u32)ARG(0) & 0xFF);
  if ((u32)ARG(0) >= 1 && (u32)ARG(0) <= 6) { const u8 *b = input_mouse_buttons(); u32 v = (u32)ARG(0); int i = v == 1 ? 0 : v == 2 ? 1 : v == 4 ? 2 : -1; RET(i >= 0 && b[i] ? 0xFF80u : 0); return; }
  RET(s >= 0 && input_keys()[s] ? 0xFF80u : 0);
}
IMP(user32, GetKeyboardLayout) { RET(0x04090409); }   // US English
// (code, type): MAPVK_VK_TO_VSC 0, MAPVK_VSC_TO_VK 1, MAPVK_VK_TO_CHAR 2, MAPVK_VSC_TO_VK_EX 3, MAPVK_VK_TO_VSC_EX 4,
// whose scan code has 0xE0 above it for an extended key, as type 3 takes them. 0 for a key the layout does not have
static void map_key(Cpu *c) {
  u32 code = (u32)ARG(0), type = (u32)ARG(1);
  if (type == 0 || type == 4) {
    int s = input_scan_of_vk(code == 0x10 ? 0xA0 : code == 0x11 ? 0xA2 : code == 0x12 ? 0xA4 : code);
    RET(s < 0 ? 0 : ((u32)s & 0x7F) | (type == 4 && (s & 0x80) ? 0xE000u : 0)); return;
  }
  if (type == 1 || type == 3) {
    // the keypad's keys are the arrows and their neighbours to the layout (Num Lock is what makes digits of them)
    static const u8 keypad[13] = {0x24, 0x26, 0x21, 0, 0x25, 0x0C, 0x27, 0, 0x23, 0x28, 0x22, 0x2D, 0x2E};   // 0x47 to 0x53: HOME UP PRIOR - LEFT CLEAR RIGHT + END DOWN NEXT INSERT DELETE
    u32 s = (code & 0xFF00) == 0xE000 ? (code & 0x7F) | 0x80 : code < 0x80 ? code : 0;
    if (s >= 0x47 && s <= 0x53 && keypad[s - 0x47]) { RET(keypad[s - 0x47]); return; }
    RET(!s ? 0 : type == 1 ? message_vk(s) : input_vk_of_scan(s)); return;
  }
  if (type == 2) { int s = input_scan_of_vk(code); u32 ch = s < 0 ? 0 : input_char_of((u32)s, 0, 0); RET(ch >= 'a' && ch <= 'z' ? ch - 32 : ch); return; }
  RET(0);
}
IMP(user32, MapVirtualKeyA) { map_key(c); }
IMP(user32, MapVirtualKeyW) { map_key(c); }
IMP(user32, MapVirtualKeyExW) { map_key(c); }   // (code, type, layout): there is one layout
// (key): bit 15 while the key (or mouse button) is down now; bit 0 (pressed since the last call) is not kept
IMP(user32, GetAsyncKeyState) {
  pump_input(); u32 vk = (u32)ARG(0) & 0xFF;
  if (vk >= 1 && vk <= 6 && vk != 3) { const u8 *b = input_mouse_buttons(); int i = vk == 1 ? 0 : vk == 2 ? 1 : vk == 4 ? 2 : vk == 5 ? 3 : 4; RET(b[i] ? 0x8000u : 0); return; }
  const u8 *k = input_keys(); int down;
  if (vk == 0x10) down = k[0x2A] || k[0x36]; else if (vk == 0x11) down = k[0x1D] || k[0x9D]; else if (vk == 0x12) down = k[0x38] || k[0xB8];   // either Shift, Ctrl, Alt
  else { int sc = input_scan_of_vk(vk); down = sc >= 0 && k[sc]; }
  RET(down ? 0x8000u : 0);
}
// (BYTE[256]): the keyboard's state is the host's keys; what an app writes over it (to clear Caps Lock...) is not kept
IMP(user32, SetKeyboardState) { RET(1); }
// (key, scan code, flags, extra): a key press made up by the app is not put into the host's input
IMP(user32, keybd_event) {}
IMP(user32, GetMessageExtraInfo) { RET(0); }      // no pen and no touch made a message
IMP(user32, GetDoubleClickTime) { RET(500); }     // ms, the system's default
IMP(user32, DisableProcessWindowsGhosting) {}     // no window is ever drawn over as one that does not answer
// (procedure (window, value), value): this process's top-level windows, until the procedure says 0
IMP(user32, EnumWindows) {
  for (unsigned i = 0; i < window_count; i++) if (windows[i].alive && !(windows[i].style & 0x40000000) && !rt_guest_call(c, ARG(0), windows[i].hwnd, ARG(1), 0, 0)) { RET(0); return; }
  RET(1);
}
// (TRACKMOUSEEVENT *, 16 bytes: size, TME_* flags, window, time): the cursor never leaves the page's canvas for the app
IMP(user32, TrackMouseEvent) {
  u64 t = ARG(0); if (!t || M32(t) != 16) { SET_LAST_ERROR(87); RET(0); return; }
  if (M32(t + 4) & 0x40000000u) { M32(t + 4) = 0; M32(t + 8) = 0; M32(t + 12) = 0; RET(1); return; }   // TME_QUERY: nothing is tracked
  if (!window_of(M32(t + 8))) { SET_LAST_ERROR(1400); RET(0); return; }
  RET(1);
}
// (window, region, redraw): the page shows the whole client area whatever its shape. The region is the system's from then on
int rt_region_taken(u64 h);   // gdi32.c
IMP(user32, SetWindowRgn) {
  if (!window_of(ARG(0))) { SET_LAST_ERROR(1400); RET(0); return; }
  if (ARG(1) && !rt_region_taken(ARG(1))) { SET_LAST_ERROR(6); RET(0); return; }
  RET(1);
}
IMP(user32, GetTopWindow) { Window *w = focus_window(); RET(!ARG(0) && w ? w->hwnd : 0); }
IMP(user32, GetWindow) { RET(0); }   // no window has another next to it, above it or inside it
IMP(user32, GetParent) { Window *w = window_of(ARG(0)); RET(w ? w->parent : 0); }   // the parent or the owner the window was made with
IMP(user32, SetParent) { Window *w = window_of(ARG(0)); if (!w) { SET_LAST_ERROR(1400); RET(0); return; } u32 old = w->parent; w->parent = (u32)ARG(1); RET(old ? old : DESKTOP_HWND); }
IMP(user32, IsWindowEnabled) { Window *w = window_of(ARG(0)); RET(w && !w->disabled); }
// (window, enable): whether it was disabled before (WS_DISABLED, 0x08000000)
IMP(user32, EnableWindow) {
  Window *w = window_of(ARG(0)); if (!w) { RET(0); return; }
  int was = w->disabled; w->disabled = !ARG(1); w->style = (w->style & ~0x08000000u) | (w->disabled ? 0x08000000u : 0);
  if (was != w->disabled) send(c, w, 0x0A, ARG(1) != 0, 0);   // WM_ENABLE
  RET(was);
}
IMP(user32, IsWindowVisible) { Window *w = window_of(ARG(0)); RET(w && w->visible); }
// Menus are not made here (no CreateMenu, no LoadMenu), so no window has one and no handle is a menu's: a window
// that drops its menu to go full screen (SetMenu(hwnd, 0)) is told it worked
IMP(user32, GetMenu) { RET(0); }
IMP(user32, SetMenu) {
  if (!window_of(ARG(0))) { SET_LAST_ERROR(1400); RET(0); return; }   // ERROR_INVALID_WINDOW_HANDLE
  if (ARG(1)) { SET_LAST_ERROR(1401); RET(0); return; }                // ERROR_INVALID_MENU_HANDLE
  RET(1);
}
IMP(user32, DestroyMenu) { SET_LAST_ERROR(1401); RET(0); }
// (hwnd, WINDOWPLACEMENT *: its size 44, flags, show command, minimised and maximised places, normal rectangle): a
// window is shown as it is, or maximised, never minimised; its rectangle now is the normal one
IMP(user32, GetWindowPlacement) {
  Window *w = window_of(ARG(0)); u64 p = ARG(1);
  if (!w) { SET_LAST_ERROR(1400); RET(0); return; }
  if (!p || M32(p) != 44) { SET_LAST_ERROR(87); RET(0); return; }
  M32(p + 4) = 0; M32(p + 8) = w->style & 0x01000000 ? 3 : 1;   // shown maximised, shown normal
  for (u32 i = 12; i < 28; i += 4) M32(p + i) = 0xFFFFFFFFu;     // (-1, -1): no minimised nor maximised place kept
  put_rect(p + 28, w->x, w->y, w->x + w->w, w->y + w->h); RET(1);
}
IMP(user32, IsZoomed) { Window *w = window_of(ARG(0)); RET(w && (w->style & 0x01000000) != 0); }   // WS_MAXIMIZE
IMP(user32, GetDlgCtrlID) { Window *w = window_of(ARG(0)); RET(w ? w->id : 0); }
IMP(user32, GetWindowThreadProcessId) { if (ARG(1)) M32(ARG(1)) = 4; RET(window_of(ARG(0)) ? 1 : 0); }   // the first thread of process 4 (rt/process.c's TEB)
// A window of this process by its class and title (either may be 0): the windows of other programs are not there
// to find. `parent` 0 is the desktop: its top-level windows; `after` is the child the search goes on from.
static u32 find_window(u32 parent, u32 after, u64 cls, u64 title, int wide) {
  char cb[64], tb[128]; const char *cn = text_arg(cls, wide, cb, sizeof cb), *tn = text_arg(title, wide, tb, sizeof tb);
  int started = !after;
  if (parent == DESKTOP_HWND) parent = 0;
  for (unsigned i = 0; i < window_count; i++) {
    Window *w = &windows[i]; if (!w->alive) continue;
    if (!started) { started = w->hwnd == after; continue; }
    if ((w->style & 0x40000000 ? w->parent : 0) != parent) continue;   // WS_CHILD: a child of its parent, else top-level
    if (cls && (cn ? strcasecmp(w->cls->name, cn) != 0 : w->cls->atom != (u32)cls)) continue;
    if (tn && strcmp(w->title, tn)) continue;
    return w->hwnd;
  }
  return 0;
}
IMP(user32, FindWindowA) { RET(find_window(0, 0, ARG(0), ARG(1), 0)); }   // (class, title)
IMP(user32, FindWindowW) { RET(find_window(0, 0, ARG(0), ARG(1), 1)); }
IMP(user32, FindWindowExA) { RET(find_window((u32)ARG(0), (u32)ARG(1), ARG(2), ARG(3), 0)); }   // (parent, after, class, title)
IMP(user32, FindWindowExW) { RET(find_window((u32)ARG(0), (u32)ARG(1), ARG(2), ARG(3), 1)); }
IMP(user32, GetWindowTextA) { Window *w = window_of(ARG(0)); u32 cap = (u32)ARG(2); if (!w || !cap) { RET(0); return; } snprintf(GSTR(ARG(1)), cap, "%s", w->title); RET(strlen(GSTR(ARG(1)))); }
IMP(user32, GetWindowTextW) { Window *w = window_of(ARG(0)); u32 cap = (u32)ARG(2), n = 0; if (!w || !cap) { RET(0); return; } for (; n + 1 < cap && w->title[n]; n++) M16(ARG(1) + 2 * n) = (u8)w->title[n]; M16(ARG(1) + 2 * n) = 0; RET(n); }
IMP(user32, GetWindowTextLengthW) { Window *w = window_of(ARG(0)); RET(w ? strlen(w->title) : 0); }
IMP(user32, SetWindowTextW) { Window *w = window_of(ARG(0)); if (!w) { RET(0); return; } narrow(w->title, sizeof w->title, ARG(1)); if (rt_trace) rt_log("window title \"%s\"", w->title); RET(1); }
IMP(user32, SetWindowTextA) { Window *w = window_of(ARG(0)); if (!w) { RET(0); return; } snprintf(w->title, sizeof w->title, "%s", ARG(1) ? GSTR(ARG(1)) : ""); if (rt_trace) rt_log("window title \"%s\"", w->title); RET(1); }
// (RECT *, style, menu): the window's rectangle around that client area, so that CreateWindowEx with it makes that
// client area: the frame a window of that style has here, which is a caption's (both bits of WS_CAPTION) or none.
// (Windows gives WS_BORDER alone "a thin-line border" and WS_DLGFRAME alone a dialog box's border, in both
// functions; here neither is a frame, in both.)
IMP(user32, AdjustWindowRect) {
  if (((u32)ARG(1) & 0x00C00000) == 0x00C00000) { u64 r = ARG(0); M32(r) -= FRAME; M32(r + 4) -= FRAME + CAPTION; M32(r + 8) += FRAME; M32(r + 12) += FRAME; }
  RET(1);
}
IMP(user32, AdjustWindowRectEx) { imp_user32_AdjustWindowRect(c); }   // (RECT *, style, menu, extended style): the same frame
// ---- points between a window's client area and the screen ----
static int origin_of(u32 hwnd, s32 *x, s32 *y) { Window *w = window_of(hwnd); *x = *y = 0; if (w) client_origin(w, x, y); return w || !hwnd || hwnd == DESKTOP_HWND; }
IMP(user32, ClientToScreen) { s32 x, y; if (!origin_of((u32)ARG(0), &x, &y) || !ARG(0)) { RET(0); return; } M32(ARG(1)) += (u32)x; M32(ARG(1) + 4) += (u32)y; RET(1); }
IMP(user32, ScreenToClient) { s32 x, y; if (!origin_of((u32)ARG(0), &x, &y) || !ARG(0)) { RET(0); return; } M32(ARG(1)) -= (u32)x; M32(ARG(1) + 4) -= (u32)y; RET(1); }
// (from, to, POINT *, count): 0 is the screen; the distance moved, x in the low word and y in the high one
IMP(user32, MapWindowPoints) {
  s32 fx, fy, tx, ty;
  if (!origin_of((u32)ARG(0), &fx, &fy) || !origin_of((u32)ARG(1), &tx, &ty)) { SET_LAST_ERROR(1400); RET(0); return; }
  s32 dx = fx - tx, dy = fy - ty;
  for (u32 i = 0; i < (u32)ARG(3); i++) { M32(ARG(2) + 8 * i) += (u32)dx; M32(ARG(2) + 8 * i + 4) += (u32)dy; }
  RET((u32)(dx & 0xFFFF) | (u32)(dy & 0xFFFF) << 16);
}
// (POINT, by value): the visible window at that point of the screen, the last made first
IMP(user32, WindowFromPoint) {
  s32 x = (s32)ARG(0), y = (s32)ARG(1);
  for (unsigned i = window_count; i-- > 0;) { Window *w = &windows[i]; if (w->alive && w->visible && x >= w->x && y >= w->y && x < w->x + w->w && y < w->y + w->h) { RET(w->hwnd); return; } }
  RET(x >= 0 && y >= 0 && x < SCREEN_W && y < SCREEN_H ? DESKTOP_HWND : 0);
}
IMP(user32, SetRectEmpty) { if (!ARG(0)) { RET(0); return; } put_rect(ARG(0), 0, 0, 0, 0); RET(1); }
IMP(user32, PtInRect) { // (RECT *, POINT by value)
  u64 r = ARG(0); s32 x = (s32)ARG(1), y = (s32)ARG(2); RET(r && x >= (s32)M32(r) && x < (s32)M32(r + 8) && y >= (s32)M32(r + 4) && y < (s32)M32(r + 12));
}
IMP(user32, IsRectEmpty) { u64 r = ARG(0); RET(!r || (s32)M32(r + 8) <= (s32)M32(r) || (s32)M32(r + 12) <= (s32)M32(r + 4)); }
// (window, 0 or the desktop for the top-level ones; procedure, data): each child (WS_CHILD, which an owned window is not), then the
// children it has, until the procedure says 0
static u32 children(u32 of, u32 *list, u32 n) {
  for (unsigned i = 0; i < window_count && n < 16; i++) if (windows[i].alive && (windows[i].style & 0x40000000 ? windows[i].parent : 0) == of) { u32 h = list[n++] = windows[i].hwnd; if (of) n = children(h, list, n); }
  return n;
}
IMP(user32, EnumChildWindows) {
  u32 of = (u32)ARG(0), list[16]; u64 proc = ARG(1), data = ARG(2); if (of == DESKTOP_HWND) of = 0;
  if (of && !window_of(of)) { SET_LAST_ERROR(1400); RET(0); return; }
  u32 n = children(of, list, 0);
  for (u32 i = 0; i < n; i++) if (window_of(list[i]) && !(u32)rt_guest_call(c, proc, list[i], data, 0, 0)) break;
  RET(1);
}
IMP(user32, UpdateLayeredWindow) { if (!window_of(ARG(0))) { SET_LAST_ERROR(1400); RET(0); return; } RET(1); }   // a splash picture's window: the page shows only what a graphics API presents
IMP(user32, SetRect) { if (!ARG(0)) { RET(0); return; } put_rect(ARG(0), (s32)ARG(1), (s32)ARG(2), (s32)ARG(3), (s32)ARG(4)); RET(1); }
// ---- hooks and hot keys: kept, never called (no other program's input passes through this one) ----
IMP(user32, SetWindowsHookExA) { static u32 next = 0x00050000; RET(next += 4); }
IMP(user32, UnhookWindowsHookEx) { RET(1); }
IMP(user32, CallNextHookEx) { RET(0); }
IMP(user32, RegisterHotKey) { RET(1); }
IMP(user32, UnregisterHotKey) { RET(1); }
// ---- the display: the modes a 2001 monitor offers, 32 bits a pixel; a mode change makes it the screen's size. A recipe
// that names its display (run.display) has that display's modes, as DXGI's list does (rt/windows/dxgi_swapchain.c): those
// that fit it, and its own size last when that is none of them. Super Meat Boy draws at the largest it is offered ----
static const u16 modes[][2] = {{640, 480}, {800, 600}, {1024, 768}, {1152, 864}, {1280, 960}, {1280, 1024}, {1600, 1200}};
static int mode_at(u32 i, u32 *w, u32 *h) {
  u32 n = 0, has = 0;
  for (u32 k = 0; k < sizeof modes / sizeof modes[0]; k++) if (!rt_display_w || (modes[k][0] <= rt_display_w && modes[k][1] <= rt_display_h)) {
    if (n++ == i) { *w = modes[k][0]; *h = modes[k][1]; return 1; }
    has |= modes[k][0] == rt_display_w && modes[k][1] == rt_display_h;
  }
  if (!rt_display_w || has || n != i) return 0;
  *w = (u32)rt_display_w; *h = (u32)rt_display_h; return 1;
}
// DEVMODEA: dmSize at 36, dmFields at 40, dmBitsPerPel at 104, dmPelsWidth 108, dmPelsHeight 112, dmDisplayFlags 116, dmDisplayFrequency 120
static int display_mode(u32 i, u32 *w, u32 *h) {
  if (i == 0xFFFFFFFFu || i == 0xFFFFFFFEu) { *w = (u32)SCREEN_W; *h = (u32)SCREEN_H; return 1; }   // ENUM_CURRENT_SETTINGS, ENUM_REGISTRY_SETTINGS
  return mode_at(i, w, h);
}
IMP(user32, EnumDisplaySettingsA) {
  u64 d = ARG(2); u32 w, h; if (!display_mode((u32)ARG(1), &w, &h)) { RET(0); return; }
  memset((void *)GP(d), 0, 124); strcpy(GSTR(d), "PISCO WebGPU display"); M16(d + 36) = 124;
  M32(d + 40) = 0x40000 | 0x80000 | 0x100000 | 0x400000; M32(d + 104) = 32; M32(d + 108) = w; M32(d + 112) = h; M32(d + 120) = 60;
  RET(1);
}
// DEVMODEW: dmSize at 68, dmFields at 72, dmBitsPerPel at 168, dmPelsWidth 172, dmPelsHeight 176, dmDisplayFrequency 184. A program's
// has 220 bytes, or 212 or 188 in older ones; Windows writes 188 and says so in dmSize, whatever the caller's says
IMP(user32, EnumDisplaySettingsW) {
  u64 d = ARG(2); u32 w, h; if (!display_mode((u32)ARG(1), &w, &h)) { RET(0); return; }
  static const char name[] = "PISCO WebGPU display";
  memset((void *)GP(d), 0, 188); for (u32 i = 0; name[i]; i++) M16(d + 2 * i) = (u8)name[i];
  M16(d + 68) = 188; M32(d + 72) = 0x40000 | 0x80000 | 0x100000 | 0x400000; M32(d + 168) = 32; M32(d + 172) = w; M32(d + 176) = h; M32(d + 184) = 60;
  RET(1);
}
// (device, DEVMODEW * or 0 for the registry's mode, window, flags: CDS_TEST 2 only asks, parameter): DISP_CHANGE_SUCCESSFUL
static void change_mode_w(u64 d, u32 flags) {
  if (flags & 2) return;
  s32 w = 1024, h = 768; if (d) { u32 f = M32(d + 72); w = f & 0x80000 ? (s32)M32(d + 172) : SCREEN_W; h = f & 0x100000 ? (s32)M32(d + 176) : SCREEN_H; }
  SCREEN_W = w; SCREEN_H = h; if (rt_trace) rt_log("display mode %dx%d", SCREEN_W, SCREEN_H);
}
IMP(user32, ChangeDisplaySettingsExW) { change_mode_w(ARG(1), (u32)ARG(3)); RET(0); }
IMP(user32, ChangeDisplaySettingsW) { change_mode_w(ARG(0), (u32)ARG(1)); RET(0); }   // (DEVMODEW * or 0, flags)
IMP(user32, EnumDisplaySettingsExW) { imp_user32_EnumDisplaySettingsW(c); }
// ---- the one monitor, whose handle Direct3D 9 gives too (IDirect3D9::GetAdapterMonitor) ----
enum { HMONITOR1 = 0x00010001 };
// (dc, clip rectangle, procedure (monitor, dc, RECT *, value), value): the procedure is called once
IMP(user32, EnumDisplayMonitors) {
  static u64 r; if (!r) r = (uptr)calloc(1, 16);
  put_rect(r, 0, 0, SCREEN_W, SCREEN_H);
  if (ARG(2)) rt_guest_call(c, ARG(2), HMONITOR1, ARG(0), r, ARG(3));
  RET(1);
}
IMP(user32, MonitorFromWindow) { RET(HMONITOR1); }
IMP(user32, MonitorFromPoint) { RET(HMONITOR1); }
IMP(user32, MonitorFromRect) { RET(HMONITOR1); }
// MONITORINFO(EXA): size, the monitor's rectangle (+4), its work area (+20), flags (+36: MONITORINFOF_PRIMARY), device name (+40)
IMP(user32, GetMonitorInfoA) {
  u64 m = ARG(1); u32 size = m ? M32(m) : 0;
  if ((u32)ARG(0) != HMONITOR1 || (size != 40 && size != 72)) { SET_LAST_ERROR(size == 40 || size == 72 ? 1461 : 87); RET(0); return; }   // ERROR_INVALID_MONITOR_HANDLE
  memset((void *)GP(m + 4), 0, size - 4);
  put_rect(m + 4, 0, 0, SCREEN_W, SCREEN_H); put_rect(m + 20, 0, 0, SCREEN_W, SCREEN_H); M32(m + 36) = 1;
  if (size == 72) strcpy(GSTR(m + 40), "\\\\.\\DISPLAY1");
  RET(1);
}
IMP(user32, ChangeDisplaySettingsA) { // (DEVMODEA * or 0 for the registry's mode, flags): DISP_CHANGE_SUCCESSFUL
  u64 d = ARG(0);
  if (!d) { SCREEN_W = 1024; SCREEN_H = 768; RET(0); return; }
  u32 fields = M32(d + 40);
  if (fields & 0x80000) SCREEN_W = (s32)M32(d + 108);
  if (fields & 0x100000) SCREEN_H = (s32)M32(d + 112);
  if (rt_trace) rt_log("display mode %dx%d", SCREEN_W, SCREEN_H);
  RET(0);
}
IMP(user32, SystemParametersInfoA) { // (action, uint, pointer, flags): what is asked is answered with nothing set
  u32 a = (u32)ARG(0); u64 p = ARG(2);
  if (a == 3 && p) { M32(p) = 6; M32(p + 4) = 10; M32(p + 8) = 1; }   // SPI_GETMOUSE: thresholds and acceleration
  else if (a == 0x30 && p) put_rect(p, 0, 0, SCREEN_W, SCREEN_H);     // SPI_GETWORKAREA: the screen (no task bar)
  else if (a == 0x68 && p) M32(p) = 3;                                // SPI_GETWHEELSCROLLLINES
  else if ((a == 0x10 || a == 0x2A) && p) M32(p) = 0;                 // the screen saver is off...
  // STICKYKEYS (0x3A), FILTERKEYS (0x32), TOGGLEKEYS (0x34): a structure (cbSize, dwFlags...); the flags say none is on
  else if ((a == 0x3A || a == 0x34 || a == 0x32) && p) { M32(p) = 0; if ((u32)ARG(1) >= 8) M32(p + 4) = 0; }
  RET(1);
}
IMP(user32, SystemParametersInfoW) { imp_user32_SystemParametersInfoA(c); }   // (none of these answers is text)
// ---- icons and cursors made by the app: handles, as LoadIcon's and LoadCursor's, that nothing draws ----
static u32 made_icon(void) { static u32 next = 0x00060000; return next += 4; }
// (ICONINFO *: icon or cursor, the hot spot, the mask (+12), the colours (+16)). A blank one, as SDL 2 makes to hide the pointer, is
// kept beside CreateCursor's, which are known as blank
IMP(user32, CreateIconIndirect) {
  u64 i = ARG(0); if (!i || !M32(i + 12)) { SET_LAST_ERROR(87); RET(0); return; }
  u32 blank = gdi_cursor_blank(M32(i + 12), M32(i + 16)) ? win32_cursor_blank() : 0; RET(blank ? blank : made_icon());
}
IMP(user32, CreateIconFromResource) { if (!ARG(0) || !(u32)ARG(1)) { SET_LAST_ERROR(87); RET(0); return; } RET(made_icon()); }   // (bits, size, icon, version)
// (module, name, IMAGE_BITMAP 0, _ICON 1 or _CURSOR 2, width, height, LR_* flags): as LoadBitmap, LoadIcon and LoadCursor;
// none from a file (LR_LOADFROMFILE 0x10)
IMP(user32, LoadImageW) {
  u32 kind = (u32)ARG(2); if (kind > 2 || ((u32)ARG(5) & 0x10)) { SET_LAST_ERROR(kind > 2 ? 87 : 2); RET(0); return; }
  RET((kind == 0 ? 0x00040000u : kind == 1 ? 0x00020000u : 0x00030000u) + ((u32)ARG(1) & 0xFFFF));
}
IMP(user32, LoadBitmapA) { RET(0x00040000u + ((u32)ARG(1) & 0xFFFF)); }
// ---- the clipboard: empty, and what is put on it is not kept ----
IMP(user32, OpenClipboard) { RET(1); }
IMP(user32, CloseClipboard) { RET(1); }
IMP(user32, EmptyClipboard) { RET(1); }
IMP(user32, GetClipboardData) { RET(0); }
IMP(user32, IsClipboardFormatAvailable) { RET(0); }
IMP(user32, GetClipboardSequenceNumber) { RET(1); }   // what is on it never changes
IMP(user32, SetClipboardData) { RET(ARG(1)); }
// ---- device contexts: a window's is its handle with the DC bit (gdi32 draws into it) ----
IMP(user32, GetDC) { RET(window_of(ARG(0)) || !ARG(0) ? 0x01000000u | ((u32)ARG(0) & 0xFFFFFF) : 0); }
IMP(user32, ReleaseDC) { RET(1); }
IMP(user32, FillRect) { RET(ARG(1) ? gdi_fill_rect((u32)ARG(0), (const s32 *)GP(ARG(1)), (u32)ARG(2)) : 0); } // (dc, RECT *, brush)

// ---- window longs: GWL_WNDPROC -4, GWL_HINSTANCE -6, GWL_ID -12, GWL_STYLE -16, GWL_EXSTYLE -20, GWL_USERDATA -21 ----
static u32 *window_long(Window *w, s32 i) {
  switch (i) {
  case -4: return &w->proc; case -6: return &w->instance; case -8: return &w->parent; case -12: return &w->id; case -16: return &w->style; case -20: return &w->exstyle; case -21: return &w->userdata;
  default: return i >= 0 && (i & 3) == 0 && (u32)i + 4 <= w->cls->wnd_extra && i < 40 ? &w->extra[i / 4] : 0;   // the class's extra bytes
  }
}
IMP(user32, GetWindowLongA) { Window *w = window_of(ARG(0)); u32 *v = w ? window_long(w, (s32)ARG(1)) : 0; if (!v) { SET_LAST_ERROR(w ? 1413 : 1400); RET(0); return; } RET(*v); }
// The style's frame bits change what the client area is, at once (on Windows, at the next SetWindowPos with
// SWP_FRAMECHANGED). A window that holds the display's mode covers it whatever its style says: the frame of a style
// written then is the one it has when it leaves full screen. One its full-screen device left behind holds nothing:
// the style's frame is its frame at once, as in a window, and the one put back with its place.
IMP(user32, SetWindowLongA) {
  Window *w = window_of(ARG(0)); u32 *v = w ? window_long(w, (s32)ARG(1)) : 0;
  if (!v) { SET_LAST_ERROR(w ? 1413 : 1400); RET(0); return; }
  u32 old = *v; *v = (u32)ARG(2);
  if ((s32)ARG(1) == -16) { int frame = (w->style & 0x00C00000) == 0x00C00000; if (w->full) w->back_frame = frame; if (!w->holds_mode) w->has_frame = frame; }
  RET(old);
}
// ---- class longs: GCL_HBRBACKGROUND -10, GCL_HCURSOR -12, GCL_HICON -14, GCL_HMODULE -16, GCL_CBWNDEXTRA -18, GCL_WNDPROC -24, GCL_STYLE -26, GCW_ATOM -32 ----
static u32 *class_long(WndClass *k, s32 i) {
  switch (i) { case -10: return &k->brush; case -12: return &k->cursor; case -14: return &k->icon; case -16: return &k->instance; case -18: return &k->wnd_extra; case -24: return &k->proc; case -26: return &k->style; case -32: return &k->atom; default: return 0; }
}
IMP(user32, GetClassLongA) { Window *w = window_of(ARG(0)); u32 *v = w ? class_long(w->cls, (s32)ARG(1)) : 0; if (!v) { SET_LAST_ERROR(w ? 1413 : 1400); RET(0); return; } RET(*v); }
IMP(user32, SetClassLongA) { // the atom is not to be set
  Window *w = window_of(ARG(0)); u32 *v = w && (s32)ARG(1) != -32 ? class_long(w->cls, (s32)ARG(1)) : 0;
  if (!v) { SET_LAST_ERROR(w ? 1413 : 1400); RET(0); return; }
  u32 old = *v; *v = (u32)ARG(2); RET(old);
}
IMP(user32, GetClassLongW) { imp_user32_GetClassLongA(c); }
IMP(user32, SetClassLongW) { imp_user32_SetClassLongA(c); }
IMP(user32, GetWindowLongW) { imp_user32_GetWindowLongA(c); }
IMP(user32, SetWindowLongW) { imp_user32_SetWindowLongA(c); }
IMP(user32, LoadIconW) { imp_user32_LoadIconA(c); }
IMP(user32, LoadCursorW) { imp_user32_LoadCursorA(c); }
// ---- the screen and the cursor ----
IMP(user32, GetSystemMetrics) {
  switch ((s32)ARG(0)) {
  case 0: case 16: case 78: RET(SCREEN_W); return;   // SM_CXSCREEN, SM_CXFULLSCREEN, SM_CXVIRTUALSCREEN
  case 1: case 79: RET(SCREEN_H); return;             // SM_CYSCREEN, SM_CYVIRTUALSCREEN
  case 17: RET(SCREEN_H - CAPTION); return;           // SM_CYFULLSCREEN
  case 4: RET(CAPTION); return;                       // SM_CYCAPTION
  case 5: case 6: case 32: case 33: RET(FRAME); return; // borders and frames
  case 13: case 14: RET(32); return;                  // SM_CXCURSOR, SM_CYCURSOR: what CreateCursor is to be given
  case 19: RET(1); return;                            // SM_MOUSEPRESENT
  case 43: RET(3); return;                            // SM_CMOUSEBUTTONS
  case 80: RET(1); return;                            // SM_CMONITORS
  default: RET(0); return;
  }
}
// (device name or 0, index, DISPLAY_DEVICEA*, flags): one display, the page's canvas
IMP(user32, EnumDisplayDevicesA) {
  u64 d = ARG(2);
  if (ARG(0) || ARG(1) != 0 || !d || M32(d) < 424) { RET(0); return; }
  memset((void *)GP(d + 4), 0, 420);
  strcpy(GSTR(d + 4), "\\\\.\\DISPLAY1"); strcpy(GSTR(d + 36), "PISCO WebGPU display");
  M32(d + 164) = 0x1 | 0x4;                           // DISPLAY_DEVICE_ATTACHED_TO_DESKTOP | PRIMARY_DEVICE
  strcpy(GSTR(d + 168), "PCI\\VEN_0000&DEV_0000");
  RET(1);
}
// (cursor, 0 for none): the cursor before; one that was destroyed is refused, and the one that is set stays. The page draws an
// arrow for any that shows something: asked here, as the program may destroy it while it is set
IMP(user32, SetCursor) {
  u32 cursor = (u32)ARG(0); if (win32_cursor_gone(cursor)) { SET_LAST_ERROR(1402); RET(0); return; }   // ERROR_INVALID_CURSOR_HANDLE
  int shows = win32_cursor_shows(cursor);
  pthread_mutex_lock(&cursor_lock); u32 old = cursor_now; cursor_now = cursor; cursor_drawn = shows; pthread_mutex_unlock(&cursor_lock);
  cursor_tell(); RET(old);
}
IMP(user32, MessageBeep) { RET(1); }   // no sound is made for it
// the same in UTF-16 (DISPLAY_DEVICEW: 840 bytes, the name at 4, the description at 68, the flags at 324, the id at 328)
IMP(user32, EnumDisplayDevicesW) {
  u64 d = ARG(2);
  if (ARG(0) || ARG(1) != 0 || !d || M32(d) < 840) { RET(0); return; }
  memset((void *)GP(d + 4), 0, 836);
  const char *name = "\\\\.\\DISPLAY1", *text = "PISCO WebGPU display", *id = "PCI\\VEN_0000&DEV_0000";
  for (u32 i = 0; name[i]; i++) M16(d + 4 + 2 * i) = (u8)name[i];
  for (u32 i = 0; text[i]; i++) M16(d + 68 + 2 * i) = (u8)text[i];
  M32(d + 324) = 0x1 | 0x4;
  for (u32 i = 0; id[i]; i++) M16(d + 328 + 2 * i) = (u8)id[i];
  RET(1);
}
IMP(user32, SetCursorPos) { if (rt_trace > 2) rt_log("SetCursorPos %d,%d", (s32)ARG(0), (s32)ARG(1)); cursor_x = (s32)ARG(0); cursor_y = (s32)ARG(1); cursor_tell(); RET(1); }   // ours to move: the page's pointer gives motion (Pointer Lock)
IMP(user32, ShowCursor) { pthread_mutex_lock(&cursor_lock); s32 n = cursor_count += ARG(0) ? 1 : -1; pthread_mutex_unlock(&cursor_lock); cursor_tell(); RET((u32)n); }
IMP(user32, CharNextW) { u64 p = ARG(0); RET(M16(p) ? p + 2 : p); }   // (text): the character after, or the zero at the end
IMP(user32, CharLowerBuffA) { char *s = GSTR(ARG(0)); u32 n = (u32)ARG(1); for (u32 i = 0; i < n; i++) if (s[i] >= 'A' && s[i] <= 'Z') s[i] = (char)(s[i] + 32); RET(n); }
// ---- dialogs: not made. A dialog is its template (a resource), the system's control classes (STATIC, BUTTON,
// EDIT...) and a modal loop: none of them is here. Creating one fails as Windows fails for a template that is
// not found (ERROR_RESOURCE_NAME_NOT_FOUND, 1814): a modeless dialog is no window (0), a modal one ends with -1.
// (BioShock Remastered's start asks for its splash window this way and goes on without one.) ----
static void no_dialog(Cpu *c, u32 answer) { if (rt_trace) rt_log("user32: a dialog is asked for (template 0x%x): dialogs are not made", (u32)ARG(1)); SET_LAST_ERROR(1814); RET(answer); }
IMP(user32, CreateDialogParamA) { no_dialog(c, 0); }
IMP(user32, CreateDialogParamW) { no_dialog(c, 0); }
IMP(user32, CreateDialogIndirectParamA) { no_dialog(c, 0); }
IMP(user32, DialogBoxParamA) { no_dialog(c, 0xFFFFFFFFu); }
IMP(user32, DialogBoxParamW) { no_dialog(c, 0xFFFFFFFFu); }
// A dialog whose template the app made in memory (DLGTEMPLATE, or DLGTEMPLATEEX: version 1, 0xFFFF) is most often a
// message box of its own (SDL's, before it closes with an error): its title and its controls' texts are said, as
// MessageBox's text is, and then it is not made
static u64 dialog_text(u64 p, char *out, u32 room) {   // a string, or 0xFFFF and a number; the place after it
  u32 n = 0, len = (u32)strlen(out);
  if (M16(p) == 0xFFFF) return p + 4;
  for (; M16(p); p += 2) if (len + n + 1 < room) out[len + n++] = M16(p) < 0x80 ? (char)M16(p) : '?';
  out[len + n] = 0;
  return p + 2;
}
static void dialog_said(u64 t) {
  char text[1024] = "", none[4] = ""; int ex = M16(t) == 1 && M16(t + 2) == 0xFFFF;
  u32 style = M32(ex ? t + 12 : t), items = M16(ex ? t + 16 : t + 8); u64 p = t + (ex ? 26 : 18);
  p = dialog_text(p, none, 1); p = dialog_text(p, none, 1); p = dialog_text(p, text, sizeof text);   // its menu, class, title
  if (style & 0x40) p = dialog_text(p + (ex ? 6 : 2), none, 1);                                     // DS_SETFONT: size (weight, italic, character set), face
  for (u32 i = 0; i < items && i < 64; i++) {
    u32 len = (u32)strlen(text); p = ((p + 3) & ~3ull) + (ex ? 24 : 18);
    p = dialog_text(p, none, 1);
    if (len + 3 < sizeof text) strcpy(text + len, i ? " | " : ": ");
    u32 before = (u32)strlen(text); p = dialog_text(p, text, sizeof text);
    if (strlen(text) == before) text[len] = 0;   // no text (an icon)
    p += 2 + M16(p);
  }
  rt_log("message box: %s", text);
}
IMP(user32, DialogBoxIndirectParamA) { if (ARG(1)) dialog_said(ARG(1)); no_dialog(c, 0xFFFFFFFFu); }
IMP(user32, DialogBoxIndirectParamW) { if (ARG(1)) dialog_said(ARG(1)); no_dialog(c, 0xFFFFFFFFu); }
// (there is no dialog, so its functions are given a window that is none: ERROR_INVALID_WINDOW_HANDLE)
IMP(user32, EndDialog) { SET_LAST_ERROR(1400); RET(0); }
IMP(user32, IsDlgButtonChecked) { SET_LAST_ERROR(1400); RET(0); }
IMP(user32, GetDlgItem) { SET_LAST_ERROR(window_of(ARG(0)) ? 1421 : 1400); RET(0); }   // ERROR_CONTROL_ID_NOT_FOUND: a window has no controls
// ---- the system's colours: Windows' classic scheme (COLOR_SCROLLBAR 0 ... COLOR_MENUBAR 30), as 0x00bbggrr ----
static const u32 sys_colors[31] = {
  0xC8D0D4, 0xA56E3A, 0x6A240A, 0x808080, 0xC8D0D4, 0xFFFFFF, 0x000000, 0x000000, 0x000000, 0xFFFFFF,
  0xC8D0D4, 0xC8D0D4, 0x808080, 0x6A240A, 0xFFFFFF, 0xC8D0D4, 0x808080, 0x808080, 0x000000, 0xC8D0D4,
  0xFFFFFF, 0x404040, 0xC8D0D4, 0x000000, 0xE1FFFF, 0xB5B5B5, 0x800000, 0xF0CAA6, 0xC0C0C0, 0x6A240A, 0xC8D0D4};
IMP(user32, GetSysColor) { u32 i = (u32)ARG(0); RET(i < 31 ? sys_colors[i] : 0); }
IMP(user32, GetSysColorBrush) { u32 i = (u32)ARG(0); RET(i < 31 ? gdi_system_brush(sys_colors[i]) : 0); }
IMP(user32, SetSysColors) { RET(1); }   // (nothing here is drawn in them)
IMP(user32, GetKeyboardType) { u32 k = (u32)ARG(0); RET(k == 0 ? 4 : k == 1 ? 0 : k == 2 ? 12 : 0); }   // an enhanced keyboard with 101 or 102 keys, 12 function keys
IMP(user32, WinHelpA) { rt_log("user32: WinHelp \"%s\": there is no help program here", ARG(1) ? GSTR(ARG(1)) : ""); RET(0); }
// ---- properties: a window's named values (SetProp). The name is text or an atom ----
static void prop_name(char *to, size_t cap, u64 name, int wide) { char b[64]; const char *n = text_arg(name, wide, b, sizeof b); if (n) snprintf(to, cap, "%s", n); else snprintf(to, cap, "#%u", (u32)name); }
static Prop *prop_of(Window *w, u64 name, int wide, int make) {
  char n[32]; prop_name(n, sizeof n, name, wide); Prop *free_one = 0;
  for (unsigned i = 0; i < 8; i++) { if (!w->props[i].name[0]) { if (!free_one) free_one = &w->props[i]; } else if (!strcasecmp(w->props[i].name, n)) return &w->props[i]; }
  if (make && free_one) strcpy(free_one->name, n);
  return make ? free_one : 0;
}
static void set_prop(Cpu *c, int wide) { Window *w = window_of(ARG(0)); Prop *p = w ? prop_of(w, ARG(1), wide, 1) : 0; if (p) p->value = (u32)ARG(2); RET(p != 0); }
static void get_prop(Cpu *c, int wide, int remove) { Window *w = window_of(ARG(0)); Prop *p = w ? prop_of(w, ARG(1), wide, 0) : 0; u32 v = p ? p->value : 0; if (p && remove) p->name[0] = 0; RET(v); }
IMP(user32, SetPropA) { set_prop(c, 0); }
IMP(user32, SetPropW) { set_prop(c, 1); }
IMP(user32, GetPropA) { get_prop(c, 0, 0); }
IMP(user32, GetPropW) { get_prop(c, 1, 0); }
IMP(user32, RemovePropA) { get_prop(c, 0, 1); }
IMP(user32, RemovePropW) { get_prop(c, 1, 1); }
IMP(user32, SetLayeredWindowAttributes) {   // of a layered window: taken, and the page shows the whole window
  Window *w = window_of(ARG(0)); if (!w) { SET_LAST_ERROR(1400); RET(0); return; }
  if (!(w->exstyle & 0x80000)) { SET_LAST_ERROR(87); RET(0); return; }   // WS_EX_LAYERED
  RET(1);
}
// ---- window stations: the app has the user's own (WinSta0) and may make more, which hold nothing and are never shown ----
// (name or 0, flags, access, security): a handle. Super Meat Boy makes one at its start and closes it at its end
static u32 stations;   // the handles given and not closed, a bit each
IMP(user32, CreateWindowStationA) {
  for (u32 i = 0; i < 32; i++) if (!(__atomic_fetch_or(&stations, 1u << i, __ATOMIC_SEQ_CST) >> i & 1)) { RET(0x10040 + 4 * i); return; }
  SET_LAST_ERROR(8); RET(0);   // ERROR_NOT_ENOUGH_MEMORY
}
IMP(user32, CloseWindowStation) {
  u32 i = ((u32)ARG(0) - 0x10040) / 4;
  if ((u32)ARG(0) < 0x10040 || ((u32)ARG(0) & 3) || i >= 32 || !(__atomic_fetch_and(&stations, ~(1u << i), __ATOMIC_SEQ_CST) >> i & 1)) { SET_LAST_ERROR(6); RET(0); return; }
  RET(1);
}
