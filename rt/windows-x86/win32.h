// SPDX-License-Identifier: GPL-2.0-or-later
// What the parts of the Windows desktop layer (rt/windows-x86/) ask of one another.
#pragma once
#include "../rt.h"

// user32.c: the client area of a window; 0 if there is no such window
int win32_client_size(u32 hwnd, s32 *width, s32 *height);
// user32.c: the screen's size in the display mode it is in
void win32_screen_size(s32 *width, s32 *height);
void win32_clip_rect(s32 r[4]);                // what the cursor is kept in: ClipCursor's rectangle, or the screen
// rt/windows/user32_more.c: whether a cursor shows anything: 0 for no cursor (0) and for one made blank
int win32_cursor_shows(u32 cursor);
int win32_cursor_gone(u32 cursor);   // whether it is a made one (CreateCursor's, or win32_cursor_blank's) that was destroyed
u32 win32_cursor_copy(u32 cursor);   // CopyImage's: its copy; 0 of one that is gone
u32 win32_cursor_blank(void);        // a new one that shows nothing; 0 when there is no place for one more
// rawinput.c: an input event for the window in front (0: none) as raw input, if the app asked for it; whether the
// legacy message goes to the window too. A key: its scan code (bit 7: E0), virtual key, legacy message and whether it
// went down; the mouse: RAWMOUSE's button flags and data, and the motion
int win32_raw_key(u32 scan, u32 vk, u32 msg, int down, u32 front);
int win32_raw_mouse(u32 flags, u32 data, s32 dx, s32 dy, u32 front);
// gdi32.c: FillRect's work (user32 exports the function)
int gdi_fill_rect(u32 hdc, const s32 *rect, u32 brush);
// gdi32.c: whether a cursor made of these bitmaps (ICONINFO's) shows nothing
int gdi_cursor_blank(u32 mask, u32 colors);
// gdi32.c: a brush of a system colour (GetSysColorBrush), which lives as long as the process
u32 gdi_system_brush(u32 color);

#include "../input.h"
int win32_post(u32 hwnd, u32 msg, u32 wp, u32 lp);   // user32.c: whether the queue had room for the message
// desktop.c: whether the host's gamepad came or went since the last look, said to the windows that asked for notices
void win32_look_at_devices(void);
