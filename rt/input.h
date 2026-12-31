// SPDX-License-Identifier: GPL-2.0-or-later
// rt/input.c: the one keyboard and mouse state of a Windows app (desktop and console runtimes) and the session player.
#pragma once
#include "rt.h"
// ---- the one input state DirectInput and user32 (GetAsyncKeyState) read ----
// Keys are DirectInput scan codes (DIK_*); mouse buttons 0 left, 1 right, 2 middle, ...
// Whoever has input to give (the session player, the page's keyboard and mouse) calls the first three.
void input_key(u32 scan, int down);
void input_mouse_move(s32 dx, s32 dy, s32 wheel);       // relative motion
void input_mouse_button(u32 button, int down);
// What the page sent since the last call (its keyboard, the mouse under Pointer Lock: web/browser/main.js), into
// the state: DirectInput calls it before it reads. The first call opens the page's event ring.
void input_poll(void);
// The system's pointer, for the page to draw: whether it is shown, and where in a picture of w x h
u32 input_pointer(int shown, s32 x, s32 y, u32 w, u32 h);
// Whether the person closed the app's window since the last call (the native host's window: web/gpu/window.mjs). The app's
// window gets a WM_CLOSE for it
int input_close_asked(void);
// The state: 256 keys and 8 buttons, 0x80 where one is down; the mouse's position as the sum of all motion
const u8 *input_keys(void);
const u8 *input_mouse_buttons(void);
void input_mouse_position(s32 *x, s32 *y, s32 *wheel);
// The same as events, numbered from 0 in the order they happened; the last 1024 are kept. Events made by one
// act (the x and y of one motion) share a sequence number.
enum { INPUT_KEY = 1, INPUT_AXIS, INPUT_BUTTON };
typedef struct { u8 kind, code; s32 value, position; u32 time_ms, sequence; } InputEvent;   // code: the scan code, the axis (0 x, 1 y, 2 wheel) or the button; value: 1 / 0 down / up, or the motion (position: where the axis is after it)
u32 input_event_count(void);
// Mice acquired through DirectInput with exclusive access: while there is one, Windows sends the title's windows no
// mouse messages and its cursor stays where it was (user32 reads this; dinput8 counts)
extern int input_mouse_exclusive;
const InputEvent *input_event(u32 number);              // null when it is too old to have been kept

// ---- the session player (input.c; the host's SW_SESSION) ----
// Plays the steps of a session script that are due on the app's clock: called once a frame, after the frame was
// presented. When the script ends it logs "session done" and the process exits with code 0.
void session_frame(u32 frame);
// What a `shot` step does besides marking the time: each runtime that presents frames says (rt_session_shot: the
// checkpoint line with its statistics, and the frame just presented saved by the host); without one, the line alone
void rt_session_shot(const char *name, u32 frame);
// or, for a front end that is one library among others (OpenGL), the hook it sets when it starts, which the default calls
extern void (*rt_session_shot_hook)(const char *name, u32 frame);
// The virtual key (VK_*) of a scan code, 0 for none; and the scan code of a virtual key, -1 for none
u32 input_vk_of_scan(u32 scan);
int input_scan_of_vk(u32 vk);
// The character a key going down makes (TranslateMessage's WM_CHAR, a US keyboard), 0 for none: from its scan code
// and whether a Shift and a Ctrl are down
u32 input_char_of(u32 scan, int shift, int ctrl);
