---
title: "The 64-bit runtime: what a 2016 game's start asks of its window and the devices"
---
Rise of the Tomb Raider makes its window, sets it up and looks at the devices before its swap chain. Several of the
functions it calls on the way had no answer in `base/windows-x64`. Each now gets the answer its documentation gives:

- **The window**: `SetWindowPlacement` moves the window to its normal rectangle and applies the show command, as
  `ShowWindow` does. For a maximised window, the rectangle is where it will be restored to. `GetSystemMenu` gives no
  menu: a window drawn in a page has no title bar to open one from.
- **Rectangles, icons and the cursor**: `IntersectRect`. `LoadImageW` gives an icon or a cursor as a handle that
  nothing draws, as `LoadIcon` does; from a file, only when the file is there. `GetPhysicalCursorPos` and
  `PhysicalToLogicalPoint` treat physical and logical points as the same, since the process sees the screen at 96 DPI.
- **Devices**: `GetRawInputDeviceInfoW` gives a device's name in wide characters. `SetupDiGetClassDevsW` gives the
  same empty set as its narrow form. `timeGetDevCaps` gives the timer's periods, 1 ms to 1,000,000 ms, as Windows 10
  does.
- **`tests/run.sh win64api`** checks them in 5 more lines (36 in all), with a window of its own.
