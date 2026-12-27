// SPDX-License-Identifier: GPL-2.0-or-later
// hid.dll on a machine with no HID device listed. A program finds HID devices by the interface class HidD_GetHidGuid
// names, through setupapi.dll's device lists (setupapi.c: they are empty), and opens each by its path. Here none is
// found, so no handle a program has is a HID device's, and each function that reads one says so. A program looks them
// all up before it looks for a device (SDL 2's HIDAPI: without one of them it starts again at every frame). Rise of the
// Tomb Raider looks for Sony's pads so. For both Windows desktop runtimes (moved from the 64-bit one's folder when a
// 32-bit app asked: VVVVVV's SDL2).
#include "../rt.h"

// (GUID *): GUID_DEVINTERFACE_HID, {4D1E55B2-F16F-11CF-88CB-001111000030}, as Windows' hidclass.h has it
IMP(hid, HidD_GetHidGuid) {
  static const u8 guid[16] = {0xB2, 0x55, 0x1E, 0x4D, 0x6F, 0xF1, 0xCF, 0x11, 0x88, 0xCB, 0x00, 0x11, 0x11, 0x00, 0x00, 0x30};
  if (ARG(0)) memcpy((void *)GP(ARG(0)), guid, 16);
}
static void no_device(Cpu *c) { SET_LAST_ERROR(6); RET(0); }   // FALSE, ERROR_INVALID_HANDLE
IMP(hid, HidD_GetAttributes) { no_device(c); }             // (device, HIDD_ATTRIBUTES *)
IMP(hid, HidD_GetSerialNumberString) { no_device(c); }     // (device, buffer, bytes), and the next two
IMP(hid, HidD_GetManufacturerString) { no_device(c); }
IMP(hid, HidD_GetProductString) { no_device(c); }
IMP(hid, HidD_GetIndexedString) { no_device(c); }          // (device, index, buffer, bytes)
IMP(hid, HidD_SetFeature) { no_device(c); }                // (device, report, bytes), and the next three
IMP(hid, HidD_GetFeature) { no_device(c); }
IMP(hid, HidD_GetInputReport) { no_device(c); }
IMP(hid, HidD_SetOutputReport) { no_device(c); }
IMP(hid, HidD_SetNumInputBuffers) { no_device(c); }        // (device, count)
IMP(hid, HidD_GetPreparsedData) { no_device(c); }          // (device, &data)
IMP(hid, HidD_FreePreparsedData) { RET(0); }               // (data): none was given out
IMP(hid, HidP_GetCaps) { RET(0xC0110001u); }               // (data, HIDP_CAPS *): HIDP_STATUS_INVALID_PREPARSED_DATA
