---
title: "The 64-bit runtime: no HID device, no connection"
---
Rise of the Tomb Raider looks for Sony's pads through `hid.dll` and `setupapi.dll`, and asks `wininet.dll` and
`iphlpapi.dll` whether there is a network. The 64-bit base now has these DLLs, each answering as Windows does on a
machine without such a thing:

- **HID**: the interface class's GUID, and no device of it in the list. What reads a device is not answered: nothing
  can reach it.
- **The network**: a WinINet session opens, no address is found, no connection is reported, and there are no routes.
