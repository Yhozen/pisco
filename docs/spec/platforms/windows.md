# The Windows platforms: `windows-x86`, `windows-x64`, `xbox-series`

Stable. Three bases, one way of naming files and starting an app: `base/windows-x86` (32-bit Windows desktop of the
2000s, as Windows XP SP3), `base/windows-x64` (64-bit Windows desktop, as Windows 10) and `base/xbox-series` (the
GDK's console build, whose kernel is a Windows one).

## `[run]`

| Key | Type | Required | Means |
|---|---|---|---|
| `exe` | string | yes | the program the app starts with: `C:\...\x.exe` |
| `display` | string | no | the screen: its size, `<width>x<height>` (a full-screen app's mode, a window's client area), and its refresh, `@<hz>` (60 when not said; what `[quirks] vsync = "forced"` waits for) |
| `args` | list of strings | no | its command line after the program's name |

## The drive

- One drive, `C:`. Paths in a recipe are written `C:\...`; on the drive they are relative to `C:\`.
- Names are matched without regard to case (ASCII), as Windows does; a name keeps the case it was placed with.
- Files have no modes and no links: every layer's file is a plain file.
- The base's layer holds `C:\WINDOWS` (with a placeholder in `system32` for every DLL the base answers for) and the
  user's folders; its own page in `bases/` lists them ([base.md](../base.md)).
- The app's folder (`{app}`) is the folder of `run.exe` unless the first extract step says otherwise. Its working
  folder at start is that folder.
- What the app writes is kept by the host, apart from the image, keyed by the app's `name`.

## Text

`[files]` are written with CR LF line ends. The registry's values are the base's, then the recipe's (which win),
matched without regard to case. A key exists when a value is in it or below it, and its subkeys are the keys of
the values below it, listed by name; every other key is missing. `base/windows-x86` and `base/windows-x64` read the
same registry.

## The version of Windows

`base/windows-x86` tells an app the version of Windows that the registry key
`HKLM\Software\Microsoft\Windows NT\CurrentVersion` names: `CurrentVersion` (`"<major>.<minor>"`),
`CurrentBuildNumber` and `CSDVersion` (the service pack: its text, and its number from the first digits in it).
`GetVersionEx`, `GetVersion` and `VerifyVersionInfo` answer from those values, so an app that reads the key and an
app that asks the functions are told the same. The base's values are Windows XP SP3 (5.1, build 2600); a recipe for
an app that needs a later Windows sets the key in its `[registry]`. Without the key the answer is Windows XP SP3.
The functions take no memory from the app's heap: a C runtime asks for the version before its first block.

`base/windows-x64` and `base/xbox-series` do not read the key for this: their functions answer Windows 10.
## The processors

An app is told it runs on the processors its recipe says, `cpu.processors`, one when the recipe says nothing; never
the host's own count, so that an app does the same on every host. `GetSystemInfo` and `GetNativeSystemInfo` (the
number and the mask), `GetProcessAffinityMask`, `SetThreadAffinityMask` (the mask before; a mask with none of these
processors is refused) and `GetActiveProcessorCount` say it. The number changes what the app is told and nothing of
how it runs: each thread of the app is a thread of the host, on whatever processor the host gives it.

An app made for several processors may not work on one. BioShock Remastered starts its four task threads only when
it is told of more than one, hands a task to them all the same when its first level starts, and waits for that task
for ever: its recipe says four.

## The address space of a 32-bit app

`base/windows-x86` gives an app the regions it asks for (`VirtualAlloc`) below 2 GiB. An exe whose header is marked
`IMAGE_FILE_LARGE_ADDRESS_AWARE` is given them up to 4 GiB, as on 64-bit Windows. The exe's flag decides, not a
DLL's.

## Direct3D 11 and DXGI

`base/windows-x64` answers for `d3d11.dll` and `dxgi.dll` itself. `base/windows-x86` has them as the library
`d3d11`: a recipe of a 32-bit Direct3D 11 app names it (`libraries = ["d3d11"]`), and an app that loads `dxgi.dll`
by name finds it then. Both give the same Direct3D 11:

- One adapter, a hardware one. `D3D11CreateDevice` takes the first of the app's feature levels from 9_1 to 11_1
  (11_0 when it names none).
- The device is an `IDXGIDevice`; its adapter's parent is the factory (`IDXGIFactory` to `IDXGIFactory2`), and
  `CreateSwapChain` and `CreateSwapChainForHwnd` take the device. A swap chain of size 0 takes its window's client
  area, at creation and in `ResizeBuffers`.
- Shaders are DXBC (shader models 4 and 5). An image may carry their translation ([recipe.md](../recipe.md#shaders));
  a host translates the others when the app makes them.
- Deferred contexts are refused: `CreateDeferredContext` fails with `E_NOTIMPL` and gives no context.

Direct3D 12 is `base/windows-x64`'s only: on `base/windows-x86` a swap chain is made for a Direct3D 11 device.

The display differs, as the bases' windows do:

| | `base/windows-x86` | `base/windows-x64` |
|---|---|---|
| `IDXGIAdapter::EnumOutputs` | one output, `\\.\DISPLAY1`, whose desktop is the screen's mode: 1024x768 until the app changes it | none (`DXGI_ERROR_NOT_FOUND`) |
| `GetDisplayModeList`, `FindClosestMatchingMode` | at 60 Hz, for the formats a display shows: of 16 sizes from 640x480 to 1920x1200, those that fit `run.display`, and `run.display`'s own size last when it is none of them; all 16 when the recipe names no display. An app that takes the largest mode it is offered draws at the recipe's size | |
| `SetFullscreenState` | the window fills the screen at the swap chain's size, and goes back to its place | accepted; the state stays windowed |
| `ResizeTarget` | the window's client area takes the size (`WM_SIZE`) | not answered (`E_NOTIMPL`) |

