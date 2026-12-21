// SPDX-License-Identifier: GPL-2.0-or-later
// hid.dll on a machine with no HID device listed. A program finds HID devices by the interface class HidD_GetHidGuid
// names, through setupapi.dll's device lists (setupapi.c: they are empty), and opens each by its path. Here none is
// found, so nothing reaches the functions that read a device (HidD_GetAttributes, HidP_GetCaps, ...): they are not
// answered, and a call of one would stop a strict run with its name. Rise of the Tomb Raider looks for Sony's pads so.
#include "../rt.h"

// (GUID *): GUID_DEVINTERFACE_HID, {4D1E55B2-F16F-11CF-88CB-001111000030}, as Windows' hidclass.h has it
IMP(hid, HidD_GetHidGuid) {
  static const u8 guid[16] = {0xB2, 0x55, 0x1E, 0x4D, 0x6F, 0xF1, 0xCF, 0x11, 0x88, 0xCB, 0x00, 0x11, 0x11, 0x00, 0x00, 0x30};
  if (ARG(0)) memcpy((void *)GP(ARG(0)), guid, 16);
}
