// SPDX-License-Identifier: GPL-2.0-or-later
// SDL 2 (SDL2.dll, by SDL2-CS's declarations): one window, whose picture is gl.c's; the page's keyboard and mouse
// (rt/input.c) and its first gamepad as events and states; and answers for the rest a game asks at its start. From
// SDL's own headers and wiki: numbers, structures (SDL_Event is 56 bytes) and what each call returns.
// The mouse comes as motion (Pointer Lock), so the pointer is ours: kept inside the window, drawn by gl.c.
#include "dotnet.h"
#include "../gpu_ring.h"
#include "../input.h"

enum { SDL_QUIT = 0x100, SDL_WINDOWEVENT = 0x200, SDL_KEYDOWN = 0x300, SDL_KEYUP = 0x301, SDL_TEXTINPUT = 0x303, SDL_MOUSEMOTION = 0x400, SDL_MOUSEBUTTONDOWN = 0x401, SDL_MOUSEBUTTONUP = 0x402, SDL_MOUSEWHEEL = 0x403, SDL_JOYDEVICEADDED = 0x605, SDL_JOYDEVICEREMOVED = 0x606 };
enum { WINDOW_SHOWN = 1, WINDOW_RESIZED = 5, WINDOW_SIZE_CHANGED = 6, WINDOW_FOCUS_GAINED = 12 };
typedef struct { u32 w[14]; } Event;
_Static_assert(sizeof(Event) == 56, "SDL_Event");
enum { QUEUE = 512 };
static Event queue[QUEUE]; static u32 q_head, q_tail;
static Event *push(u32 type) { if (q_tail - q_head == QUEUE) q_head++; Event *e = &queue[q_tail++ % QUEUE]; memset(e, 0, sizeof *e); e->w[0] = type; e->w[1] = (u32)(rt_uptime_us() / 1000); return e; }
static char error[200];
static struct { int made, w, h, interval; } win = {0, 640, 480, 0};
static s32 mouse_x, mouse_y; static u32 seen, frame;
static int cursor_shown = 1;

// ---- the keyboard: DirectInput's scan codes as SDL's (USB HID usages) and as key codes ----
static u32 scancode_of(u32 dik) {
  static const u8 row[] = {30,31,32,33,34,35,36,37,38,39,45,46,42,43, 20,26,8,21,23,28,24,12,18,19,47,48,40,224, 4,22,7,9,10,11,13,14,15,51,52,53,225,49, 29,27,6,25,5,17,16,54,55,56,229,85,226,44,57,58,59,60,61,62,63,64,65,66,67,83,71, 95,96,97,86,92,93,94,87,89,90,91,98,99};   // 0x02 .. 0x53
  if (dik == 1) return 41;
  if (dik >= 2 && dik < 2 + sizeof row) return row[dik - 2];
  switch (dik) { case 0x56: return 100; case 0x57: return 68; case 0x58: return 69; case 0x9C: return 88; case 0x9D: return 228; case 0xB5: return 84; case 0xB7: return 70; case 0xB8: return 230; case 0xC5: return 72;
    case 0xC7: return 74; case 0xC8: return 82; case 0xC9: return 75; case 0xCB: return 80; case 0xCD: return 79; case 0xCF: return 77; case 0xD0: return 81; case 0xD1: return 78; case 0xD2: return 73; case 0xD3: return 76; case 0xDB: return 227; case 0xDC: return 231; case 0xDD: return 101; }
  return 0;
}
static u32 keycode_of(u32 dik, u32 scancode) {
  if ((dik >= 0x47 && dik <= 0x53) || dik == 0x37 || dik == 0xB5 || dik == 0x9C) return scancode | 1u << 30;   // the keypad's are named by their scan codes
  u32 ch = input_char_of(dik, 0, 0);
  return ch ? ch : dik == 0xD3 ? 127 : scancode | 1u << 30;
}
static u32 mods(void) {
  const u8 *k = input_keys(); u32 m = 0;
  if (k[0x2A]) m |= 1; if (k[0x36]) m |= 2; if (k[0x1D]) m |= 0x40; if (k[0x9D]) m |= 0x80; if (k[0x38]) m |= 0x100; if (k[0xB8]) m |= 0x200;
  return m;
}

// ---- the gamepad ----

HOST("input_open") void host_input_open(uptr block);

// (the block's layout is in rt/gdk/gameinput.c: 18 connected, 19 buttons, 20..25 floats: the triggers, the left stick,
// the right one)
static u32 *pad_block; static int pad_there;
static void pad_read(u32 *snap) {
  if (!pad_block) { u32 *b = aligned_alloc(64, 128); memset(b, 0, 128); host_input_open((uptr)b); pad_block = b; }
  for (int tries = 0; tries < 8; tries++) {
    u32 s = __atomic_load_n(&pad_block[0], __ATOMIC_ACQUIRE); memcpy(snap, pad_block, 128);
    if (!(s & 1) && __atomic_load_n(&pad_block[0], __ATOMIC_ACQUIRE) == s) return;
  }
}
static int pad_axis(int axis) {
  u32 s[32]; pad_read(s); float f[6]; memcpy(f, &s[20], sizeof f);
  static const u8 from[6] = {2, 3, 4, 5, 0, 1}; if (axis < 0 || axis > 5) return 0;
  float v = f[from[axis]]; if (axis == 1 || axis == 3) v = -v;   // (SDL's y grows downwards)
  v = v < -1 ? -1 : v > 1 ? 1 : v; return (int)(v * 32767);
}
static int pad_button(int b) {   // SDL_GameControllerButton: A B X Y back guide start, the sticks, the shoulders, the pad
  static const u32 bit[15] = {4, 8, 0x10, 0x20, 2, 0, 1, 0x1000, 0x2000, 0x400, 0x800, 0x40, 0x80, 0x100, 0x200};   // GameInputGamepadButtons
  u32 s[32]; pad_read(s); return b >= 0 && b < 15 && (s[19] & bit[b]) != 0;
}

// ---- events ----
// A press and its release that both came since the last frame are given to the app a frame apart: a game that asks for
// the state once a frame (SDL_GetMouseState) would not see the press at all, and a short frame is not always had here
static u32 frames, held_until; static u8 buttons_down;   // frames: presented; held_until: nothing more is given before that many
static void pump(void) {
  input_poll(); if (frames < held_until) return;
  u8 fresh_keys[256] = {0}, fresh_buttons[8] = {0};
  u32 n = input_event_count(); if (n - seen > 1024) seen = n - 1024;
  s32 wheel = 0;
  for (; seen < n; seen++) {
    const InputEvent *e = input_event(seen); if (!e) continue;
    if (e->kind == INPUT_KEY || e->kind == INPUT_BUTTON) { u8 *fresh = e->kind == INPUT_KEY ? &fresh_keys[e->code] : &fresh_buttons[e->code & 7]; if (e->value) *fresh = 1; else if (*fresh) { held_until = frames + 1; break; } }
    if (e->kind == INPUT_KEY) {
      u32 sc = scancode_of(e->code); if (!sc) continue;
      Event *v = push(e->value ? SDL_KEYDOWN : SDL_KEYUP); v->w[2] = 1; v->w[3] = e->value ? 1 : 0; v->w[4] = sc; v->w[5] = keycode_of(e->code, sc); v->w[6] = mods();
      u32 ch = e->value && !(mods() & 0x3C0) ? input_char_of(e->code, (mods() & 3) != 0, 0) : 0;
      if (ch >= 32 && ch != 127) { v = push(SDL_TEXTINPUT); v->w[2] = 1; ((u8 *)v)[12] = (u8)ch; }
    } else if (e->kind == INPUT_AXIS && e->code < 2) {
      s32 *at = e->code ? &mouse_y : &mouse_x, most = e->code ? win.h : win.w; *at += e->value; if (*at < 0) *at = 0; if (*at >= most) *at = most - 1;
      Event *v = push(SDL_MOUSEMOTION); v->w[2] = 1; v->w[5] = (u32)mouse_x; v->w[6] = (u32)mouse_y; v->w[7 + (e->code ? 1 : 0)] = (u32)e->value;
    } else if (e->kind == INPUT_AXIS) { wheel += e->value; while (wheel >= 120 || wheel <= -120) { s32 d = wheel > 0 ? 1 : -1; wheel -= 120 * d; Event *v = push(SDL_MOUSEWHEEL); v->w[2] = 1; v->w[5] = (u32)d; } }
    else if (e->kind == INPUT_BUTTON) {
      static const u8 name[] = {1, 3, 2, 4, 5}; if (e->code > 4) continue;
      if (e->value) buttons_down |= (u8)(1u << name[e->code]); else buttons_down &= (u8)~(1u << name[e->code]);
      Event *v = push(e->value ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP); v->w[2] = 1; ((u8 *)v)[16] = name[e->code]; ((u8 *)v)[17] = e->value ? 1 : 0; ((u8 *)v)[18] = 1; v->w[5] = (u32)mouse_x; v->w[6] = (u32)mouse_y;
    }
  }
  u32 s[32]; pad_read(s);
  if ((s[18] != 0) != pad_there) { pad_there = s[18] != 0; push(pad_there ? SDL_JOYDEVICEADDED : SDL_JOYDEVICEREMOVED); }
}
NATIVE(SDL2, int, SDL_PollEvent, (Event *out)) { if (q_head == q_tail) pump(); if (q_head == q_tail) return 0; if (out) *out = queue[q_head++ % QUEUE]; return 1; }
NATIVE(SDL2, void, SDL_PumpEvents, (void)) { pump(); }
NATIVE(SDL2, u32, SDL_GetMouseState, (s32 *x, s32 *y)) {
  if (x) *x = mouse_x; if (y) *y = mouse_y;
  return (u32)buttons_down >> 1;   // (SDL_BUTTON(n): 1 << (n - 1))
}

// ---- the window ----
NATIVE(SDL2, int, SDL_Init, (u32 flags)) { (void)flags; return 0; }
NATIVE(SDL2, int, SDL_InitSubSystem, (u32 flags)) { (void)flags; u32 s[32]; pad_read(s); pad_there = s[18] != 0; return 0; }
NATIVE(SDL2, void, SDL_Quit, (void)) { rt_gpu_drain_if_open(); }
NATIVE(SDL2, void *, SDL_GetError, (void)) { return error; }
NATIVE(SDL2, void, SDL_ClearError, (void)) { error[0] = 0; }
NATIVE(SDL2, void *, SDL_GetPlatform, (void)) { return "Windows"; }   // (the build is Windows')
static void size_to(int w, int h) {
  if (w < 1) w = 1; if (h < 1) h = 1; if (w > 4096) w = 4096; if (h > 4096) h = 4096;
  if (win.made && w == win.w && h == win.h) return;
  mouse_x = w / 2; mouse_y = h / 2; win.w = w; win.h = h; gl_window((u32)w, (u32)h);
  if (win.made) { Event *e = push(SDL_WINDOWEVENT); e->w[2] = 1; ((u8 *)e)[12] = WINDOW_SIZE_CHANGED; e->w[4] = (u32)w; e->w[5] = (u32)h; }
}
// SDL_WINDOW_FULLSCREEN and _DESKTOP: the window is as large as the desktop, which is 1280x720 here (the page shows it at
// the size it has room for), and has its size of before when it is a window again
static void fullscreen(int on) {
  static int was, w, h; if (on == was) return;
  was = on; if (on) { w = win.w; h = win.h; size_to(1280, 720); } else size_to(w, h);
}
NATIVE(SDL2, void *, SDL_CreateWindow, (const char *title, int x, int y, int w, int h, u32 flags)) {
  (void)x; (void)y; size_to(w, h); if (flags & 1) fullscreen(1); rt_log("window: %s, %dx%d", title, win.w, win.h); win.made = 1;
  Event *e = push(SDL_WINDOWEVENT); e->w[2] = 1; ((u8 *)e)[12] = WINDOW_FOCUS_GAINED; return &win;
}
NATIVE(SDL2, void, SDL_DestroyWindow, (void *w)) { (void)w; }
NATIVE(SDL2, void, SDL_SetWindowSize, (void *w, int width, int height)) { (void)w; size_to(width, height); }
NATIVE(SDL2, void, SDL_SetWindowPosition, (void *w, int x, int y)) { (void)w; (void)x; (void)y; }
NATIVE(SDL2, void, SDL_SetWindowBordered, (void *w, int bordered)) { (void)w; (void)bordered; }
NATIVE(SDL2, int, SDL_SetWindowFullscreen, (void *w, u32 flags)) { (void)w; fullscreen((flags & 1) != 0); return 0; }
NATIVE(SDL2, void, SDL_SetWindowIcon, (void *w, void *icon)) { (void)w; (void)icon; }
NATIVE(SDL2, void, SDL_DisableScreenSaver, (void)) { }
NATIVE(SDL2, void, SDL_EnableScreenSaver, (void)) { }
NATIVE(SDL2, int, SDL_SetHint, (const char *name, const char *value)) { (void)name; (void)value; return 1; }
NATIVE(SDL2, int, SDL_SetHintWithPriority, (const char *name, const char *value, int priority)) { (void)name; (void)value; (void)priority; return 1; }
NATIVE(SDL2, int, SDL_ShowSimpleMessageBox, (u32 flags, const char *title, const char *message, void *w)) { (void)flags; (void)w; rt_log("message box: %s: %s", title, message); return 0; }
NATIVE(SDL2, int, SDL_HasClipboardText, (void)) { return 0; }
NATIVE(SDL2, void *, SDL_GetClipboardText, (void)) { return strdup(""); }
NATIVE(SDL2, void, SDL_free, (void *p)) { free(p); }

// ---- surfaces and the cursor ----
typedef struct { int w, h; u8 *rgba; int hot_x, hot_y; } Surface;   // (hot: a cursor's point)
static u32 field(u32 v, u32 mask) { return mask ? (v & mask) / (mask & -mask) * 255 / (mask / (mask & -mask)) : 255; }
NATIVE(SDL2, void *, SDL_CreateRGBSurfaceFrom, (const u8 *pixels, int w, int h, int depth, int pitch, u32 r, u32 g, u32 b, u32 a)) {
  if (w < 1 || h < 1 || w > 4096 || h > 4096 || !pixels) return 0;
  Surface *s = calloc(1, sizeof *s); s->w = w; s->h = h; s->rgba = calloc((size_t)w * (size_t)h, 4);
  if (depth == 32 && r) for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { u32 v; memcpy(&v, pixels + y * pitch + 4 * x, 4); u8 *o = s->rgba + 4 * (y * w + x); o[0] = (u8)field(v, r); o[1] = (u8)field(v, g); o[2] = (u8)field(v, b); o[3] = (u8)field(v, a); }
  return s;
}
NATIVE(SDL2, void, SDL_FreeSurface, (Surface *s)) { if (s) { free(s->rgba); free(s); } }
static Surface arrow, *cursor = &arrow;
NATIVE(SDL2, void *, SDL_CreateColorCursor, (Surface *s, int hot_x, int hot_y)) { if (!s) return 0; Surface *c = calloc(1, sizeof *c); *c = *s; c->hot_x = hot_x; c->hot_y = hot_y; c->rgba = malloc((size_t)(4 * s->w * s->h)); memcpy(c->rgba, s->rgba, (size_t)(4 * s->w * s->h)); return c; }
NATIVE(SDL2, void *, SDL_GetCursor, (void)) { return cursor; }
NATIVE(SDL2, void, SDL_SetCursor, (Surface *c)) { if (c) cursor = c; }
NATIVE(SDL2, void, SDL_FreeCursor, (Surface *c)) { if (!c || c == &arrow) return; if (cursor == c) cursor = &arrow; free(c->rgba); free(c); }
NATIVE(SDL2, int, SDL_ShowCursor, (int toggle)) { int was = cursor_shown; if (toggle >= 0) cursor_shown = toggle; return was; }

// ---- OpenGL's context: made with the window, there is one ----
NATIVE(SDL2, int, SDL_GL_SetAttribute, (int attribute, int value)) { (void)attribute; (void)value; return 0; }
NATIVE(SDL2, void *, SDL_GL_CreateContext, (void *w)) { (void)w; return &queue; }
NATIVE(SDL2, void, SDL_GL_DeleteContext, (void *c)) { (void)c; }
NATIVE(SDL2, void *, SDL_GL_GetProcAddress, (const char *name)) { (void)name; return 0; }   // (the bindings then take opengl32.dll's own, gl.c)
NATIVE(SDL2, int, SDL_GL_GetSwapInterval, (void)) { return win.interval; }
NATIVE(SDL2, int, SDL_GL_SetSwapInterval, (int interval)) { win.interval = interval; return 0; }
NATIVE(SDL2, void, SDL_GL_SwapWindow, (void *w)) {
  (void)w; if (cursor_shown && cursor->rgba) gl_cursor(cursor->rgba, (u32)cursor->w, (u32)cursor->h, mouse_x - cursor->hot_x, mouse_y - cursor->hot_y); else gl_cursor(0, 0, 0, 0, 0);
  gl_swap(win.interval); dn_pump(); session_frame(frames = ++frame);
  static s64 last = -1; if (last < 0) { const char *e = getenv("SW_EXIT_FRAMES"); last = e ? atoll(e) : 0; }
  if (last && frame >= last) { rt_log("dotnet: exit after %u frames (SW_EXIT_FRAMES)", frame); rt_gpu_drain_if_open(); rt_exit_process(0); }
}

// ---- joysticks and game controllers: the page's first gamepad ----
NATIVE(SDL2, int, SDL_NumJoysticks, (void)) { return pad_there; }
NATIVE(SDL2, int, SDL_IsGameController, (int i)) { return i == 0 && pad_there; }
NATIVE(SDL2, void *, SDL_JoystickOpen, (int i)) { return i == 0 && pad_there ? &pad_there : 0; }
NATIVE(SDL2, void, SDL_JoystickClose, (void *j)) { (void)j; }
NATIVE(SDL2, int, SDL_JoystickNumAxes, (void *j)) { return j ? 6 : 0; }
NATIVE(SDL2, int, SDL_JoystickNumButtons, (void *j)) { return j ? 15 : 0; }
NATIVE(SDL2, int, SDL_JoystickGetAxis, (void *j, int axis)) { return j ? pad_axis(axis) : 0; }
NATIVE(SDL2, int, SDL_JoystickGetButton, (void *j, int b)) { return j ? pad_button(b) : 0; }
NATIVE(SDL2, void *, SDL_GameControllerOpen, (int i)) { return i == 0 && pad_there ? &pad_there : 0; }
NATIVE(SDL2, void, SDL_GameControllerClose, (void *g)) { (void)g; }
NATIVE(SDL2, void *, SDL_GameControllerGetJoystick, (void *g)) { return g; }
NATIVE(SDL2, void, SDL_GameControllerUpdate, (void)) { pump(); }
NATIVE(SDL2, int, SDL_GameControllerGetAxis, (void *g, int axis)) { return g ? pad_axis(axis) : 0; }
NATIVE(SDL2, int, SDL_GameControllerGetButton, (void *g, int b)) { return g ? pad_button(b) : 0; }
