---
title: "The 64-bit runtime's screen is DXGI's output, by one monitor handle"
---
Rise of the Tomb Raider lists its monitors by DXGI's outputs. It then asks user32 about each one, by the `HMONITOR`
the output names. On `base/windows-x64` the adapter had no output, so the engine made a default monitor with no
adapter. Its first call through that adapter's null pointer stopped the game, just after `D3D11CreateDevice`.

- **One output**: `IDXGIAdapter::EnumOutputs` gives the screen user32 tells of, `\\.\DISPLAY1` at 1920x1080, with
  the same display modes the 32-bit base offers. Swap chains still stay windowed (`SetFullscreenState` only answers
  `S_OK`), and `ResizeTarget` is still not answered: the window is the page's canvas.
- **One handle**: the output's `HMONITOR` is the one `MonitorFromWindow`, `MonitorFromPoint`, `EnumDisplayMonitors`
  and `GetMonitorInfo` use. They used to differ, so `GetMonitorInfoW` refused the output's monitor.
- **Tests**: `fixtures/win64api` checks the output, its monitor and `GetMonitorInfoW` in 2 more lines (38 in all).
  d3d11-many's `swap12` now finds an output on the 64-bit base, as it would on a PC with a monitor.
- **The spec** (docs/spec/platforms/windows.md) says the 64-bit base has the output.
