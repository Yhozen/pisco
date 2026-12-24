---
title: Windows functions for Unreal Engine 5
---
A 64-bit Unreal Engine 5 program calls many Windows functions before its first frame. `base/windows-x64` answered some 280 of them
with a silent 0. Most have an answer now, checked by a program of our own (`fixtures/unreal64`):

- **The C runtime:** numbers read from UTF-16 text, the time zone's data, signals, aligned blocks, `strerror` in Microsoft's words
- **The system:** functions looked up by number, `xinput1_4.dll`, jobs, memory, `.ini` files, a file's full name, a program's resources
- **A PC without a network:** sockets' events, no adapter, empty certificate stores; and `BCryptGenRandom`
- **The first window:** its data, the clipboard, GDI bitmaps and regions, the window manager's refresh

Text drawn with GDI is still missing: the 64-bit base has no font.
