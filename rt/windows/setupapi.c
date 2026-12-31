// SPDX-License-Identifier: GPL-2.0-or-later
// setupapi.dll's device enumeration on a machine whose devices are not listed: a device information set can be
// made, and it is empty (SDL3 looks for its keyboards' and mice's names there, then names them itself; SDL2's HIDAPI
// looks for controllers). For both Windows desktop runtimes (moved from the 64-bit one's folder when a 32-bit app asked:
// VVVVVV's SDL2).
#include "../rt.h"

enum { HDEVINFO0 = 0x5E700000 };
// (class GUID or 0, enumerator, window, DIGCF_* flags): an empty set
IMP(setupapi, SetupDiGetClassDevsA) { RET(HDEVINFO0); }
IMP(setupapi, SetupDiGetClassDevsW) { RET(HDEVINFO0); }
// (.., a set to add to or 0, a computer's name or 0, reserved)
IMP(setupapi, SetupDiGetClassDevsExW) { RET(HDEVINFO0); }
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
// What is asked of a device of the set: there is none, so any SP_DEVINFO_DATA is no element of it (ERROR_INVALID_PARAMETER)
static void no_device(Cpu *c, u64 result) { SET_LAST_ERROR(ARG(0) != HDEVINFO0 ? 6 : 87); RET(result); }
IMP(setupapi, SetupDiGetDeviceInterfaceDetailW) { no_device(c, 0); }
IMP(setupapi, SetupDiGetDeviceInterfaceDetailA) { no_device(c, 0); }
IMP(setupapi, SetupDiGetDevicePropertyW) { no_device(c, 0); }
IMP(setupapi, SetupDiGetDeviceRegistryPropertyW) { no_device(c, 0); }
IMP(setupapi, SetupDiGetDeviceRegistryPropertyA) { no_device(c, 0); }
IMP(setupapi, SetupDiOpenDevRegKey) { no_device(c, ~0ull); }   // INVALID_HANDLE_VALUE
IMP(setupapi, CM_Get_Device_IDW) { RET(5); }                  // (device, id, characters, flags): CR_INVALID_DEVNODE
IMP(setupapi, CM_Get_Device_IDA) { RET(5); }
IMP(setupapi, CM_Get_Parent) { RET(5); }                      // (&parent, device, flags)
IMP(setupapi, CM_Locate_DevNodeA) { RET(13); }                // (&device, id, flags): CR_NO_SUCH_DEVNODE
