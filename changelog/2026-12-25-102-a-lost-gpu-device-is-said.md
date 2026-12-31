---
title: A program whose GPU device is lost is told so, and does not wait for ever
---

A browser can take the GPU away from a page: a driver that restarts, a GPU that hangs. A program that was reading pixels
back at that moment waited for ever, and so did all it asked for after that. The page's reader of the program's commands
stopped at the first read that did not come.

The page now reads on, its presents and fences go on too, and it tells the program. Direct3D 11 answers a Map to read,
`GetDeviceRemovedReason` and a request for a new device with `DXGI_ERROR_DEVICE_REMOVED`, and Direct3D 12 the
last two. Direct3D 9 answers `GetRenderTargetData`, `Reset` and `CreateDevice` with `D3DERR_DEVICELOST`,
and `TestCooperativeLevel` with `D3DERR_DRIVERINTERNALERROR`: after `D3DERR_DEVICELOST` a program would wait there for a
device that does not come back. In OpenGL `glReadPixels` and `glGetTexImage` write nothing, and `glGetError` says
`GL_CONTEXT_LOST`. The picture does not come back: the program has to be started again.

`tests/run.sh devicelostgfx` takes the device from three programs of our own while they read a texture back, five ways,
and ends Chrome's GPU process under them, three ways. Before, none of the eight came to its end; now all do.
The native host tells a program the same way; there the device is ended in the five ways.

Not as on Windows yet: `Present` still succeeds on a lost device, in Direct3D 11 and 12, and Direct3D 12's fences go on
counting.

Also: Direct3D 11's `UpdateSubresource` writes nothing to a staging texture or a staging buffer, as on Windows, where we
measured it (`tests/run.sh d3d11queriesgfx`). It wrote both before.
