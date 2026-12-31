// SPDX-License-Identifier: GPL-2.0-or-later
// DirectInput 8 for Windows desktop apps: the system mouse and the system keyboard, read from the runtime's
// input state (input.c) as immediate data (GetDeviceState: DIMOUSESTATE, DIMOUSESTATE2, the 256-byte keyboard)
// and as buffered data (GetDeviceData, once the app has set a buffer size: the events since its last read). In the
// browser the page's keyboard and the mouse under Pointer Lock feed that state (input_poll, before each read).
// The title's window always has the focus, so a device is never lost. No game controller is attached.
// The data formats understood are the three standard ones (by their size); others are refused.
// DirectInput 7 (dinput.dll's DirectInputCreateA) is the same objects through the older interfaces, IDirectInput7A
// and IDirectInputDevice7A, whose methods are the first ones of DirectInput 8's with the same arguments; only the
// IDirectInput's tenth differs (7's CreateDeviceEx where 8 has EnumDevicesBySemantics).
// The Unicode interfaces (IDirectInput8W, IDirectInputDevice8W) are the ANSI ones' objects: the two differ only
// in the methods that carry text (device and object names), none of which is implemented for either, so an
// object remembers which it was asked as and answers QueryInterface for that one. (A method that is not
// implemented is named by its ANSI interface in the log.)
#include "com.h"
#include "../input.h"
#include "dinput8_layout.gen.h"

// a guest pointer written where the app asked for one, and the sizes of the structures that hold pointers
#if PTR_SIZE == 4
#define PUT(at, v) (M32(at) = (u32)(v))
enum { FORMAT_SIZE = 24, FORMAT_OBJECT = 16, EVENT_SIZE = 20 };   // DIDATAFORMAT, DIOBJECTDATAFORMAT, DIDEVICEOBJECTDATA
#else
#define PUT(at, v) (M64(at) = (u64)(v))
enum { FORMAT_SIZE = 32, FORMAT_OBJECT = 24, EVENT_SIZE = 24 };
#endif
int win32_client_size(u32 hwnd, s32 *width, s32 *height);   // the base's user32.c: 0 if there is no such window

#define DI_OK 0u
#define S_FALSE 1u                        // DI_NOEFFECT, DI_BUFFEROVERFLOW, DI_POLLEDDEVICE
#define E_NOINTERFACE 0x80004002u
#define E_POINTER 0x80004003u
#define E_HANDLE 0x80070006u
#define DIERR_INVALIDPARAM 0x80070057u
#define DIERR_OBJECTNOTFOUND 0x80070002u
#define DIERR_NOTACQUIRED 0x8007000Cu
#define DIERR_NOTBUFFERED 0x80040207u
#define DIERR_ACQUIRED 0x800700AAu
#define DIERR_UNSUPPORTED 0x80004001u
#define DIERR_DEVICENOTREG 0x80040154u
#define DIERR_OLDDIRECTINPUTVERSION 0x8007047Eu
#define DIERR_NOTINITIALIZED 0x80070015u
#define IID_IUnknown_text "00000000-0000-0000-c000-000000000046"
#define IID_IDirectInput8A_text "bf798030-483a-4da2-aa99-5d64ed369700"
#define IID_IDirectInput8W_text "bf798031-483a-4da2-aa99-5d64ed369700"
#define IID_IDirectInputDevice8A_text "54d41080-dc15-4833-a41b-748f73a38179"
#define IID_IDirectInputDevice8W_text "54d41081-dc15-4833-a41b-748f73a38179"
#define IID_IDirectInputA_text "89521360-aa8a-11cf-bfc7-444553540000"
#define IID_IDirectInput2A_text "5944e662-aa8a-11cf-bfc7-444553540000"
#define IID_IDirectInput7A_text "9a4cb684-236d-11d3-8e9d-00c04f6844ae"
#define IID_IDirectInput7W_text "9a4cb685-236d-11d3-8e9d-00c04f6844ae"
#define IID_IDirectInput2W_text "5944e663-aa8a-11cf-bfc7-444553540000"
#define IID_IDirectInputW_text "89521361-aa8a-11cf-bfc7-444553540000"
#define IID_IDirectInputDeviceA_text "5944e680-c92e-11cf-bfc7-444553540000"
#define IID_IDirectInputDevice2A_text "5944e682-c92e-11cf-bfc7-444553540000"
#define IID_IDirectInputDevice7A_text "57d7c6bc-2356-11d3-8e9d-00c04f6844ae"
#define GUID_SysMouse_text "6f1d2b60-d5a0-11cf-bfc7-444553540000"
#define GUID_SysKeyboard_text "6f1d2b61-d5a0-11cf-bfc7-444553540000"

// what an object was asked as, in one field: the runtime's blocks lie among a 32-bit app's, so a larger one moves the
// app's (rt/rt.h, Object)
enum { WIDE = 1, OLD = 2 };   // a Unicode interface; one of DirectInput 7's (DirectInputCreateA)
typedef struct { gptr vtable; s32 refs; int as; } DirectInput;
enum { MOUSE = 1, KEYBOARD = 2 };
typedef struct {
  gptr vtable; s32 refs; int kind;
  u32 data_size;                          // of the data format set: 16 or 20 (mouse), 256 (keyboard); 0 before SetDataFormat
  int relative;                           // axes as motion since the last read (the mouse's default) or as a position
  u32 cooperative, window;
  u32 buffer;                             // DIPROP_BUFFERSIZE: events kept for GetDeviceData
  int acquired;
  s32 x, y, wheel;                        // the mouse's position at the last GetDeviceState, for relative data
  u32 next_event;                         // the first event GetDeviceData has not returned yet
  int as;                                 // its IDirectInput's
} Device;
_Static_assert(PTR_SIZE != 4 || sizeof(DirectInput) == 12 && sizeof(Device) == 56, "a 32-bit app's blocks would move");

// DirectInput8Create(instance, version, riid, void **, outer)
IMP(dinput8, DirectInput8Create) {
  u64 out = ARG(3);
  if (!out) { RET(E_POINTER); return; }
  PUT(out, 0);
  if ((u32)ARG(1) != 0x0800) { com_unsure("DirectInput8Create: version 0x%x is not DirectInput 8's", (u32)ARG(1)); RET(DIERR_OLDDIRECTINPUTVERSION); return; }
  int wide = com_is_iid(ARG(2), IID_IDirectInput8W_text);
  if (!wide && !com_is_iid(ARG(2), IID_IDirectInput8A_text) && !com_is_iid(ARG(2), IID_IUnknown_text)) { RET(E_NOINTERFACE); return; }
  DirectInput *d = (DirectInput *)GP(com_new("dinput8", &IDirectInput8A_interface, sizeof(DirectInput)));
  d->refs = 1; d->as = wide ? WIDE : 0; PUT(out, (uptr)d); RET(DI_OK);
}
// CLSID_DirectInput8 or not, for CoCreateInstance (ole32.c): the same object, which the app then initialises (SDL 2)
u32 rt_dinput8_class(u64 clsid, u64 iid, u64 out) {
  if (!com_is_iid(clsid, "25e609e4-b259-11cf-bfc7-444553540000")) return 0x80040154u;   // REGDB_E_CLASSNOTREG
  int wide = com_is_iid(iid, IID_IDirectInput8W_text);
  if (!wide && !com_is_iid(iid, IID_IDirectInput8A_text) && !com_is_iid(iid, IID_IUnknown_text)) return E_NOINTERFACE;
  DirectInput *d = (DirectInput *)GP(com_new("dinput8", &IDirectInput8A_interface, sizeof(DirectInput)));
  d->refs = 1; d->as = wide ? WIDE : 0; PUT(out, (uptr)d); return DI_OK;
}
#define DI ((DirectInput *)GP(ARG(0)))
IMP(dinput8, IDirectInput8A_QueryInterface) {
  if (!ARG(2)) { RET(E_POINTER); return; }
  if (com_is_iid(ARG(1), DI->as & WIDE ? IID_IDirectInput8W_text : IID_IDirectInput8A_text) || com_is_iid(ARG(1), IID_IUnknown_text)) { DI->refs++; PUT(ARG(2), ARG(0)); RET(DI_OK); return; }
  PUT(ARG(2), 0); RET(E_NOINTERFACE);
}
IMP(dinput8, IDirectInput8A_AddRef) { RET(++DI->refs); }
IMP(dinput8, IDirectInput8A_Release) { DirectInput *d = DI; u32 n = (u32)--d->refs; if (!n) { d->vtable = 0; free(d); } RET(n); }
IMP(dinput8, IDirectInput8A_Initialize) { RET(DI_OK); }
// CreateDevice(GUID, IDirectInputDevice8A **, outer)
static void create_device(Cpu *c, u64 guid, u64 out) {
  if (!out || !guid) { RET(E_POINTER); return; }
  PUT(out, 0);
  int kind = com_is_iid(guid, GUID_SysMouse_text) ? MOUSE : com_is_iid(guid, GUID_SysKeyboard_text) ? KEYBOARD : 0;
  if (!kind) { RET(DIERR_DEVICENOTREG); return; }   // no other device exists
  Device *d = (Device *)GP(com_new("dinput8", DI->as & OLD ? &IDirectInputDevice7A_interface : &IDirectInputDevice8A_interface, sizeof(Device)));
  d->refs = 1; d->kind = kind; d->relative = kind == MOUSE; d->as = DI->as;
  PUT(out, (uptr)d); RET(DI_OK);
}
IMP(dinput8, IDirectInput8A_CreateDevice) { create_device(c, ARG(1), ARG(2)); }
// EnumDevices(type, callback, context, flags): the mouse, then the keyboard, each when the type asked for is all (0), its
// class (2, 3; DirectInput 7's types are the same numbers) or its type (0x12, 0x13), until the callback says to stop. There
// are no game controllers (DI8DEVCLASS_GAMECTRL 4, or the joystick types 0x14..0x1C) and no other devices. Neither has force
// feedback (DIEDFL_FORCEFEEDBACK).
// DIDEVICEINSTANCE: size, the instance's GUID, the product's, type and subtype, two names of 260 characters, the force
// feedback driver's GUID, the usage page and usage
static u32 enum_device(Cpu *c, int kind) {
  static const char *const name[2] = {"Mouse", "Keyboard"}; static const u32 type8[2] = {0x212, 0x413}, type7[2] = {0x202, 0x403};
  u8 guid[16] = {0x60, 0x2B, 0x1D, 0x6F, 0xA0, 0xD5, 0xCF, 0x11, 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0, 0}; if (kind) guid[0]++;   // GUID_SysMouse, GUID_SysKeyboard
  int wide = (DI->as & WIDE) != 0; u32 text = wide ? 520 : 260; _Alignas(8) u8 d[1100]; memset(d, 0, sizeof d);
  u64 p = (uptr)d; M32(p) = 40 + 2 * text + 20; memcpy(d + 4, guid, 16); memcpy(d + 20, guid, 16); M32(p + 36) = (DI->as & OLD ? type7 : type8)[kind];
  for (u32 i = 0; name[kind][i]; i++) if (wide) M16(p + 40 + 2 * i) = M16(p + 40 + text + 2 * i) = (u8)name[kind][i]; else d[40 + i] = d[40 + text + i] = (u8)name[kind][i];
  return (u32)rt_guest_call(c, (u32)ARG(2), p, (u32)ARG(3), 0, 0);
}
IMP(dinput8, IDirectInput8A_EnumDevices) {
  u32 type = (u32)ARG(1);
  if (!ARG(2) || (type > 4 && (type < 0x11 || type > 0x1C))) { RET(DIERR_INVALIDPARAM); return; }
  for (int k = 0; k < 2; k++) if ((type == 0 || type == 2u + (u32)k || type == 0x12u + (u32)k) && !((u32)ARG(4) & 0x100)) if (!enum_device(c, k)) break;
  RET(DI_OK);
}
IMP(dinput8, IDirectInput8A_GetDeviceStatus) { RET(com_is_iid(ARG(1), GUID_SysMouse_text) || com_is_iid(ARG(1), GUID_SysKeyboard_text) ? DI_OK : S_FALSE); } // attached, or DI_NOTATTACHED

#define DEV ((Device *)GP(ARG(0)))
IMP(dinput8, IDirectInputDevice8A_QueryInterface) {
  if (!ARG(2)) { RET(E_POINTER); return; }
  int as = DEV->as, old = as & OLD && (com_is_iid(ARG(1), IID_IDirectInputDeviceA_text) || com_is_iid(ARG(1), IID_IDirectInputDevice2A_text) || com_is_iid(ARG(1), IID_IDirectInputDevice7A_text));
  if (old || (!(as & OLD) && com_is_iid(ARG(1), as & WIDE ? IID_IDirectInputDevice8W_text : IID_IDirectInputDevice8A_text)) || com_is_iid(ARG(1), IID_IUnknown_text)) { DEV->refs++; PUT(ARG(2), ARG(0)); RET(DI_OK); return; }
  PUT(ARG(2), 0); RET(E_NOINTERFACE);
}
IMP(dinput8, IDirectInputDevice8A_AddRef) { RET(++DEV->refs); }
// Access to the device given up: Unacquire, and the last Release of a device that is still acquired (a device that
// is gone holds nothing: an exclusive mouse left counted would keep the mouse from the windows for the rest of the run)
static u32 unacquire(Device *d) {
  u32 was = (u32)d->acquired; d->acquired = 0;
  if (was && d->kind == MOUSE && (d->cooperative & 1) && input_mouse_exclusive > 0) input_mouse_exclusive--;
  return was;
}
IMP(dinput8, IDirectInputDevice8A_Release) { Device *d = DEV; u32 n = (u32)--d->refs; if (!n) { unacquire(d); d->vtable = 0; free(d); } RET(n); }
// SetDataFormat(DIDATAFORMAT *): size 24, object size 16 (32 and 24 for a 64-bit app), flags (DIDF_ABSAXIS 1, DIDF_RELAXIS 2), data size, objects, their list
IMP(dinput8, IDirectInputDevice8A_SetDataFormat) {
  Device *d = DEV; u64 f = ARG(1);
  if (!f) { RET(E_POINTER); return; }
  if (d->acquired) { RET(DIERR_ACQUIRED); return; }
  if (M32(f) != FORMAT_SIZE || M32(f + 4) != FORMAT_OBJECT) { RET(DIERR_INVALIDPARAM); return; }
  u32 size = M32(f + 12);
  if (d->kind == MOUSE ? (size != 16 && size != 20) : size != 256) {
    com_unsure("DirectInput: a data format of %u bytes for the %s is not one of the standard ones", size, d->kind == MOUSE ? "mouse" : "keyboard"); RET(DIERR_INVALIDPARAM); return;
  }
  d->data_size = size; if (d->kind == MOUSE) d->relative = !(M32(f + 8) & 1);
  RET(DI_OK);
}
// SetCooperativeLevel(window, flags): EXCLUSIVE 1 or NONEXCLUSIVE 2, with FOREGROUND 4 or BACKGROUND 8; NOWINKEY 0x10
IMP(dinput8, IDirectInputDevice8A_SetCooperativeLevel) {
  Device *d = DEV; u32 flags = (u32)ARG(2); s32 w, h;
  if (d->acquired) { RET(DIERR_ACQUIRED); return; }
  if (!!(flags & 1) == !!(flags & 2) || !!(flags & 4) == !!(flags & 8)) { RET(DIERR_INVALIDPARAM); return; }
  if (!win32_client_size((u32)ARG(1), &w, &h)) { RET(E_HANDLE); return; }
  d->cooperative = flags; d->window = (u32)ARG(1); RET(DI_OK);
}
// SetProperty(property, DIPROPHEADER *). The property is a small number in place of a GUID's address:
// DIPROP_BUFFERSIZE 1 and DIPROP_AXISMODE 2 carry a number after the 16-byte header (a DIPROPDWORD, 20 bytes).
IMP(dinput8, IDirectInputDevice8A_SetProperty) {
  Device *d = DEV; u32 prop = (u32)ARG(1); u64 h = ARG(2);
  if (!h || M32(h + 4) != 16) { RET(DIERR_INVALIDPARAM); return; }
  if (prop == 1 || prop == 2) {
    if (M32(h) != 20) { RET(DIERR_INVALIDPARAM); return; }
    if (d->acquired) { RET(DIERR_ACQUIRED); return; }
    if (prop == 1) d->buffer = M32(h + 16); else d->relative = M32(h + 16) == 1;   // DIPROPAXISMODE_ABS 0, _REL 1
    RET(DI_OK); return;
  }
  com_unsure("DirectInput: SetProperty of property %u is not implemented", prop); RET(DIERR_UNSUPPORTED);
}
// DIPROP_KEYNAME's names, by a key's place in the keyboard's data: Windows 11's with the US layout, as it gave them
static const char *const key_names[256] = {
  [0x01] = "Esc", [0x02] = "1", [0x03] = "2", [0x04] = "3", [0x05] = "4", [0x06] = "5", [0x07] = "6", [0x08] = "7",
  [0x09] = "8", [0x0A] = "9", [0x0B] = "0", [0x0C] = "-", [0x0D] = "=", [0x0E] = "Backspace", [0x0F] = "Tab",
  [0x10] = "Q", [0x11] = "W", [0x12] = "E", [0x13] = "R", [0x14] = "T", [0x15] = "Y", [0x16] = "U", [0x17] = "I",
  [0x18] = "O", [0x19] = "P", [0x1A] = "[", [0x1B] = "]", [0x1C] = "Enter", [0x1D] = "Ctrl", [0x1E] = "A",
  [0x1F] = "S", [0x20] = "D", [0x21] = "F", [0x22] = "G", [0x23] = "H", [0x24] = "J", [0x25] = "K", [0x26] = "L",
  [0x27] = ";", [0x28] = "'", [0x29] = "`", [0x2A] = "Shift", [0x2B] = "\\", [0x2C] = "Z", [0x2D] = "X",
  [0x2E] = "C", [0x2F] = "V", [0x30] = "B", [0x31] = "N", [0x32] = "M", [0x33] = ",", [0x34] = ".", [0x35] = "/",
  [0x36] = "Right Shift", [0x37] = "*", [0x38] = "Alt", [0x39] = "Space", [0x3A] = "Caps Lock", [0x3B] = "F1",
  [0x3C] = "F2", [0x3D] = "F3", [0x3E] = "F4", [0x3F] = "F5", [0x40] = "F6", [0x41] = "F7", [0x42] = "F8",
  [0x43] = "F9", [0x44] = "F10", [0x45] = "Num Lock", [0x46] = "Scroll Lock", [0x47] = "Num 7", [0x48] = "Num 8",
  [0x49] = "Num 9", [0x4A] = "-", [0x4B] = "Num 4", [0x4C] = "Num 5", [0x4D] = "Num 6", [0x4E] = "+",
  [0x4F] = "Num 1", [0x50] = "Num 2", [0x51] = "Num 3", [0x52] = "Num 0", [0x53] = "Num Del", [0x56] = "\\",
  [0x57] = "F11", [0x58] = "F12", [0x7E] = "F15", [0x90] = "Prev Track", [0x99] = "Next Track", [0x9C] = "Num Enter",
  [0x9D] = "Right Ctrl", [0xA0] = "Mute", [0xA1] = "Calculator", [0xA2] = "Play/Pause", [0xA4] = "Media Stop",
  [0xAE] = "Volume -", [0xB0] = "Volume +", [0xB2] = "Web/Home", [0xB5] = "Num /", [0xB7] = "Prnt Scrn",
  [0xB8] = "Right Alt", [0xC5] = "Pause", [0xC7] = "Home", [0xC8] = "Up", [0xC9] = "Page Up", [0xCB] = "Left",
  [0xCD] = "Right", [0xCF] = "End", [0xD0] = "Down", [0xD1] = "Page Down", [0xD2] = "Insert", [0xD3] = "Delete",
  [0xDB] = "Left Windows", [0xDC] = "Right Windows", [0xDD] = "Application", [0xDE] = "Power", [0xDF] = "Sleep",
  [0xE3] = "Wake", [0xE5] = "Search", [0xE6] = "Favorites", [0xE7] = "Refresh", [0xE8] = "Web Stop",
  [0xE9] = "Forward", [0xEA] = "Back", [0xEB] = "My Computer", [0xEC] = "Mail", [0xED] = "Media",
};
IMP(dinput8, IDirectInputDevice8A_GetProperty) {
  Device *d = DEV; u32 prop = (u32)ARG(1); u64 h = ARG(2);
  if (!h || M32(h + 4) != 16) { RET(DIERR_INVALIDPARAM); return; }
  if ((prop == 1 || prop == 2) && M32(h) == 20) { M32(h + 16) = prop == 1 ? d->buffer : (u32)d->relative; RET(DI_OK); return; }
  if (prop == 20 && M32(h) == 536 && d->kind == KEYBOARD) {   // DIPROP_KEYNAME into a DIPROPSTRING: the key by its offset (DIPH_BYOFFSET 1)
    u32 key = M32(h + 8); const char *n = M32(h + 12) == 1 && d->data_size && key < 256 ? key_names[key] : 0;
    if (M32(h + 12) != 1 && M32(h + 12) != 2) { RET(DIERR_INVALIDPARAM); return; }
    if (M32(h + 12) == 2) com_unsure("DirectInput: a key's name by its id is not implemented");
    if (!n) { RET(DIERR_OBJECTNOTFOUND); return; }
    for (u32 i = 0; ; i++) { M16(h + 16 + 2 * i) = (u8)n[i]; if (!n[i]) break; }
    RET(DI_OK); return;
  }
  com_unsure("DirectInput: GetProperty of property %u is not implemented", prop); RET(DIERR_UNSUPPORTED);
}
// Acquire: needs a data format; a second Acquire has no effect. What moved before does not count afterwards.
IMP(dinput8, IDirectInputDevice8A_Acquire) {
  Device *d = DEV;
  input_poll();   // what the page sent since
  if (!d->data_size) { RET(DIERR_INVALIDPARAM); return; }
  if (d->acquired) { RET(S_FALSE); return; }
  d->acquired = 1; d->next_event = input_event_count(); input_mouse_position(&d->x, &d->y, &d->wheel);
  if (d->kind == MOUSE && (d->cooperative & 1)) input_mouse_exclusive++;   // DISCL_EXCLUSIVE: the windows get no mouse messages
  RET(DI_OK);
}
IMP(dinput8, IDirectInputDevice8A_Unacquire) { RET(unacquire(DEV) ? DI_OK : S_FALSE); }
// GetCapabilities(DIDEVCAPS *: size 44, or 24 before DirectInput 5; flags, type, axes, buttons, points of view, five
// numbers of force feedback): both devices are attached and read through the system (DIDC_ATTACHED 1, DIDC_EMULATED 4).
// The mouse is a traditional one of three axes and eight buttons, the keyboard an enhanced one of 256 keys at most
IMP(dinput8, IDirectInputDevice8A_GetCapabilities) {
  Device *d = DEV; u64 p = ARG(1);
  if (!p) { RET(E_POINTER); return; }
  u32 size = M32(p); if (size != 44 && size != 24) { RET(DIERR_INVALIDPARAM); return; }
  memset((void *)GP(p + 4), 0, size - 4);
  M32(p + 4) = 1 | 4; M32(p + 8) = d->kind == MOUSE ? 0x212 : 0x413;   // DI8DEVTYPE_MOUSE, _KEYBOARD, with their subtypes
  if (d->as & OLD) M32(p + 8) = d->kind == MOUSE ? 0x202 : 0x403;      // DirectInput 7's numbers: DIDEVTYPE_MOUSE, _KEYBOARD
  M32(p + 12) = d->kind == MOUSE ? 3 : 0; M32(p + 16) = d->kind == MOUSE ? 8 : 256;
  RET(DI_OK);
}
IMP(dinput8, IDirectInputDevice8A_Poll) { RET(DEV->acquired ? S_FALSE : DIERR_NOTACQUIRED); }   // neither device needs polling
// GetDeviceState(size, data): the state now
IMP(dinput8, IDirectInputDevice8A_GetDeviceState) {
  Device *d = DEV; u64 out = ARG(2);
  input_poll();   // what the page sent since
  if (!out) { RET(E_POINTER); return; }
  if (!d->acquired) { RET(DIERR_NOTACQUIRED); return; }
  if ((u32)ARG(1) != d->data_size) { RET(DIERR_INVALIDPARAM); return; }
  if (d->kind == KEYBOARD) { memcpy((void *)GP(out), input_keys(), 256); RET(DI_OK); return; }
  s32 x, y, wheel; input_mouse_position(&x, &y, &wheel);   // DIMOUSESTATE: x, y, wheel, then 4 buttons (DIMOUSESTATE2: 8)
  M32(out) = (u32)(d->relative ? x - d->x : x); M32(out + 4) = (u32)(d->relative ? y - d->y : y); M32(out + 8) = (u32)(d->relative ? wheel - d->wheel : wheel);
  d->x = x; d->y = y; d->wheel = wheel;
  memcpy((void *)GP(out + 12), input_mouse_buttons(), d->data_size - 12);
  RET(DI_OK);
}
// GetDeviceData(size of an item, items or null, count in / out, flags): the events since the last read, as
// DIDEVICEOBJECTDATA (offset in the data format, data, time stamp, sequence, application data: 20 bytes, 24 for a 64-bit app; 16
// before DirectInput 8). With no room for items they are only counted; DIGDD_PEEK (flag 1) leaves them unread.
// A device keeps `buffer` events: if more happened since the last read the oldest are lost and it says so.
IMP(dinput8, IDirectInputDevice8A_GetDeviceData) {
  Device *d = DEV; u32 item = (u32)ARG(1); u64 out = ARG(2), count = ARG(3);
  input_poll();   // what the page sent since
  if (!count) { RET(E_POINTER); return; }
  if (item != EVENT_SIZE && item != 16) { RET(DIERR_INVALIDPARAM); return; }
  if (!d->acquired) { RET(DIERR_NOTACQUIRED); return; }
  if (!d->buffer) { RET(DIERR_NOTBUFFERED); return; }
  u32 room = M32(count), given = 0, end = input_event_count(), at = d->next_event, mine = 0, lost = 0;
  for (u32 i = at; i < end; i++) { const InputEvent *e = input_event(i); if (e && (e->kind == INPUT_KEY) == (d->kind == KEYBOARD)) mine++; }
  for (; at < end && (!out || given < room); at++) {
    const InputEvent *e = input_event(at);
    if (!e || (e->kind == INPUT_KEY) != (d->kind == KEYBOARD)) continue;
    if (mine-- > d->buffer) { lost = 1; continue; }   // older than the buffer holds
    if (out) {
      u64 p = out + (u64)item * given;
      M32(p) = e->kind == INPUT_KEY ? e->code : e->kind == INPUT_AXIS ? 4u * e->code : 12u + e->code;
      M32(p + 4) = e->kind == INPUT_AXIS ? (u32)(d->relative ? e->value : e->position) : e->value ? 0x80u : 0;
      M32(p + 8) = e->time_ms; M32(p + 12) = e->sequence; if (item == EVENT_SIZE) PUT(p + 16, ~(u64)0);
    }
    given++;
  }
  M32(count) = given;
  if (!(ARG(4) & 1)) d->next_event = at;
  RET(lost ? S_FALSE : DI_OK);
}

// ---- DirectInput 7: dinput.dll ----
static gptr old_object(void) {
  DirectInput *d = (DirectInput *)GP(com_new("dinput8", &IDirectInput7A_interface, sizeof(DirectInput)));
  d->refs = 1; d->as = OLD; return (gptr)(uptr)d;
}
// DirectInputCreateA(instance, version, IDirectInputA **, outer): versions up to 7
IMP(dinput, DirectInputCreateA) {
  u64 out = ARG(2);
  if (!out) { RET(E_POINTER); return; }
  PUT(out, 0);
  if ((u32)ARG(1) > 0x0700) { com_unsure("DirectInputCreateA: version 0x%x is past DirectInput 7's", (u32)ARG(1)); RET(DIERR_OLDDIRECTINPUTVERSION); return; }
  PUT(out, old_object()); RET(DI_OK);
}
// DirectInputCreateEx(instance, version, interface, void **, outer): the same object, by an interface of DirectInput 7 or
// before. Windows refuses a version of 0 and one past 7 too; the wide interfaces it has are not here, which is said
IMP(dinput, DirectInputCreateEx) {
  u64 out = ARG(3);
  if (!com_is_iid(ARG(2), IID_IDirectInputA_text) && !com_is_iid(ARG(2), IID_IDirectInput2A_text) && !com_is_iid(ARG(2), IID_IDirectInput7A_text)) {
    if (com_is_iid(ARG(2), IID_IDirectInputW_text) || com_is_iid(ARG(2), IID_IDirectInput2W_text) || com_is_iid(ARG(2), IID_IDirectInput7W_text)) com_unsure("DirectInputCreateEx: the wide interfaces are not here");
    RET(E_NOINTERFACE); return;
  }
  if (!out) { RET(E_POINTER); return; }
  PUT(out, 0);
  if (!(u32)ARG(1)) { RET(DIERR_NOTINITIALIZED); return; }
  if ((u32)ARG(1) > 0x0700) { RET(DIERR_OLDDIRECTINPUTVERSION); return; }
  PUT(out, old_object()); RET(DI_OK);
}
IMP(dinput8, IDirectInput7A_QueryInterface) {
  if (!ARG(2)) { RET(E_POINTER); return; }
  if (com_is_iid(ARG(1), IID_IDirectInputA_text) || com_is_iid(ARG(1), IID_IDirectInput2A_text) || com_is_iid(ARG(1), IID_IDirectInput7A_text) || com_is_iid(ARG(1), IID_IUnknown_text)) { DI->refs++; PUT(ARG(2), ARG(0)); RET(DI_OK); return; }
  PUT(ARG(2), 0); RET(E_NOINTERFACE);
}
IMP(dinput8, IDirectInput7A_AddRef) { imp_dinput8_IDirectInput8A_AddRef(c); }
IMP(dinput8, IDirectInput7A_Release) { imp_dinput8_IDirectInput8A_Release(c); }
IMP(dinput8, IDirectInput7A_Initialize) { RET(DI_OK); }
IMP(dinput8, IDirectInput7A_CreateDevice) { create_device(c, ARG(1), ARG(2)); }
// CreateDeviceEx(GUID, interface, void **, outer): one of the device interfaces of DirectInput 7 or before
IMP(dinput8, IDirectInput7A_CreateDeviceEx) {
  if (!ARG(3)) { RET(E_POINTER); return; }
  if (!com_is_iid(ARG(2), IID_IDirectInputDeviceA_text) && !com_is_iid(ARG(2), IID_IDirectInputDevice2A_text) && !com_is_iid(ARG(2), IID_IDirectInputDevice7A_text)) { PUT(ARG(3), 0); RET(E_NOINTERFACE); return; }
  create_device(c, ARG(1), ARG(3));
}
IMP(dinput8, IDirectInput7A_EnumDevices) { imp_dinput8_IDirectInput8A_EnumDevices(c); }   // (type 4: DIDEVTYPE_JOYSTICK)
IMP(dinput8, IDirectInput7A_GetDeviceStatus) { imp_dinput8_IDirectInput8A_GetDeviceStatus(c); }
IMP(dinput8, IDirectInputDevice7A_QueryInterface) { imp_dinput8_IDirectInputDevice8A_QueryInterface(c); }
IMP(dinput8, IDirectInputDevice7A_AddRef) { imp_dinput8_IDirectInputDevice8A_AddRef(c); }
IMP(dinput8, IDirectInputDevice7A_Release) { imp_dinput8_IDirectInputDevice8A_Release(c); }
IMP(dinput8, IDirectInputDevice7A_GetCapabilities) { imp_dinput8_IDirectInputDevice8A_GetCapabilities(c); }
IMP(dinput8, IDirectInputDevice7A_SetDataFormat) { imp_dinput8_IDirectInputDevice8A_SetDataFormat(c); }
IMP(dinput8, IDirectInputDevice7A_SetCooperativeLevel) { imp_dinput8_IDirectInputDevice8A_SetCooperativeLevel(c); }
IMP(dinput8, IDirectInputDevice7A_SetProperty) { imp_dinput8_IDirectInputDevice8A_SetProperty(c); }
IMP(dinput8, IDirectInputDevice7A_GetProperty) { imp_dinput8_IDirectInputDevice8A_GetProperty(c); }
IMP(dinput8, IDirectInputDevice7A_Acquire) { imp_dinput8_IDirectInputDevice8A_Acquire(c); }
IMP(dinput8, IDirectInputDevice7A_Unacquire) { imp_dinput8_IDirectInputDevice8A_Unacquire(c); }
IMP(dinput8, IDirectInputDevice7A_Poll) { imp_dinput8_IDirectInputDevice8A_Poll(c); }
IMP(dinput8, IDirectInputDevice7A_GetDeviceState) { imp_dinput8_IDirectInputDevice8A_GetDeviceState(c); }
IMP(dinput8, IDirectInputDevice7A_GetDeviceData) { imp_dinput8_IDirectInputDevice8A_GetDeviceData(c); }
