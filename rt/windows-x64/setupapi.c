// SPDX-License-Identifier: GPL-2.0-or-later
// setupapi.dll's device enumeration on a machine whose devices are not listed: a device information set can be
// made, and it is empty (SDL3 looks for its keyboards' and mice's names there, then names them itself).
#include "../rt.h"

enum { HDEVINFO0 = 0x5E700000 };
// (class GUID or 0, enumerator, window, DIGCF_* flags): an empty set
IMP(setupapi, SetupDiGetClassDevsA) { RET(HDEVINFO0); }
IMP(setupapi, SetupDiGetClassDevsW) { RET(HDEVINFO0); }
// (set, index, SP_DEVINFO_DATA *): there is no device at any index
IMP(setupapi, SetupDiEnumDeviceInfo) {
  if (ARG(0) != HDEVINFO0) { SET_LAST_ERROR(6); RET(0); return; }   // ERROR_INVALID_HANDLE
  SET_LAST_ERROR(259); RET(0);   // ERROR_NO_MORE_ITEMS
}
// (set, SP_DEVINFO_DATA * or 0, interface class GUID, index, SP_DEVICE_INTERFACE_DATA *): no interface at any index
// either (hid.c: how a program looks for its HID devices)
IMP(setupapi, SetupDiEnumDeviceInterfaces) {
  if (ARG(0) != HDEVINFO0) { SET_LAST_ERROR(6); RET(0); return; }
  SET_LAST_ERROR(259); RET(0);
}
IMP(setupapi, SetupDiDestroyDeviceInfoList) { if (ARG(0) != HDEVINFO0) { SET_LAST_ERROR(6); RET(0); return; } RET(1); }
