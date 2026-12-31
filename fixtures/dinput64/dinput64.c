// SPDX-License-Identifier: GPL-2.0-or-later
// dinput64.c: what a 64-bit program asks of DirectInput 8 for its keyboard and its mouse, whose structures are larger than
// a 32-bit one's. Every line is the same whatever is pressed. expected.txt is what Windows 11 prints.
#define DIRECTINPUT_VERSION 0x0800
#define COBJMACROS
#include <windows.h>
#include <dinput.h>
#include <stdio.h>
static void device(IDirectInput8A *di, const char *name, const GUID *guid, const DIDATAFORMAT *format, DWORD size, HWND window) {
  IDirectInputDevice8A *d = 0; BYTE state[256]; DIDEVICEOBJECTDATA items[4]; DWORD n = 4;
  printf("%s: CreateDevice 0x%08lx", name, IDirectInput8_CreateDevice(di, guid, &d, 0)); printf(", made %d\n", d != 0); if (!d) return;
  printf("%s: Acquire with no format 0x%08lx\n", name, IDirectInputDevice8_Acquire(d));
  DIDATAFORMAT bad = *format; bad.dwSize = 24; printf("%s: SetDataFormat of 24 bytes 0x%08lx", name, IDirectInputDevice8_SetDataFormat(d, &bad));
  printf(", of %u 0x%08lx\n", (unsigned)format->dwSize, IDirectInputDevice8_SetDataFormat(d, format));
  printf("%s: SetCooperativeLevel of no window 0x%08lx", name, IDirectInputDevice8_SetCooperativeLevel(d, (HWND)0x12344, DISCL_BACKGROUND | DISCL_NONEXCLUSIVE));
  printf(", of ours 0x%08lx\n", IDirectInputDevice8_SetCooperativeLevel(d, window, DISCL_BACKGROUND | DISCL_NONEXCLUSIVE));
  printf("%s: GetDeviceState before Acquire 0x%08lx\n", name, IDirectInputDevice8_GetDeviceState(d, size, state));
  DIPROPDWORD p = {{sizeof p, sizeof p.diph, 0, DIPH_DEVICE}, 16}; printf("%s: SetProperty of the buffer 0x%08lx", name, IDirectInputDevice8_SetProperty(d, DIPROP_BUFFERSIZE, &p.diph));
  p.dwData = 0; printf(", GetProperty 0x%08lx", IDirectInputDevice8_GetProperty(d, DIPROP_BUFFERSIZE, &p.diph)); printf(", %lu\n", p.dwData);
  if (size == 256) for (unsigned i = 0; i < 256; i++) {
    DIPROPSTRING s = {{sizeof s, sizeof s.diph, i, DIPH_BYOFFSET}, {0}}; HRESULT hr = IDirectInputDevice8_GetProperty(d, DIPROP_KEYNAME, &s.diph);
    if (hr == DI_OK) printf("key 0x%02x: %ls\n", i, s.wsz); else if (hr != DIERR_OBJECTNOTFOUND) printf("key 0x%02x: 0x%08lx\n", i, hr);
  }
  printf("%s: Acquire 0x%08lx", name, IDirectInputDevice8_Acquire(d)); printf(", again 0x%08lx\n", IDirectInputDevice8_Acquire(d));
  printf("%s: GetDeviceState 0x%08lx", name, IDirectInputDevice8_GetDeviceState(d, size, state)); printf(", of a wrong size 0x%08lx\n", IDirectInputDevice8_GetDeviceState(d, size - 1, state));
  printf("%s: GetDeviceData of items of %u: 0x%08lx", name, (unsigned)sizeof items[0], IDirectInputDevice8_GetDeviceData(d, sizeof items[0], items, &n, 0));
  n = 4; printf(", of 20 0x%08lx\n", IDirectInputDevice8_GetDeviceData(d, 20, items, &n, 0));
  void *same = 0; printf("%s: QueryInterface 0x%08lx", name, IDirectInputDevice8_QueryInterface(d, &IID_IDirectInputDevice8A, &same)); printf(", the same %d", same == d);
  if (same) IDirectInputDevice8_Release((IDirectInputDevice8A *)same);
  printf("\n%s: Unacquire 0x%08lx", name, IDirectInputDevice8_Unacquire(d)); printf(", again 0x%08lx", IDirectInputDevice8_Unacquire(d)); printf(", Release %lu\n", IDirectInputDevice8_Release(d));
}
int main(void) {
  HINSTANCE me = GetModuleHandleA(0); WNDCLASSA c = {0}; c.lpfnWndProc = DefWindowProcA; c.hInstance = me; c.lpszClassName = "dinput64"; RegisterClassA(&c);
  HWND window = CreateWindowA("dinput64", "dinput64", WS_OVERLAPPEDWINDOW, 0, 0, 320, 240, 0, 0, me, 0);
  IDirectInput8A *di = 0; HRESULT hr = DirectInput8Create(me, 0x0800, &IID_IDirectInput8A, (void **)&di, 0);
  printf("DirectInput8Create 0x%08lx, made %d\n", hr, di != 0); if (!di) return 1;
  device(di, "keyboard", &GUID_SysKeyboard, &c_dfDIKeyboard, 256, window);
  device(di, "mouse", &GUID_SysMouse, &c_dfDIMouse, sizeof(DIMOUSESTATE), window);
  device(di, "mouse 2", &GUID_SysMouse, &c_dfDIMouse2, sizeof(DIMOUSESTATE2), window);
  printf("Release %lu\n", IDirectInput8_Release(di)); return 0;
}
