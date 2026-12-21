---
title: "The 64-bit runtime: one version of Windows, and version.dll"
---
Rise of the Tomb Raider reads its own exe's version resource at its start, and stops when it cannot. The 64-bit
runtime had no `version.dll`, and it answered `GetVersionEx` with a stub.

- **One version everywhere**: `base/windows-x64` says Windows 10.0, build 19045, a workstation, wherever an app looks.
  That is `GetVersionEx` (both forms and both sizes), `GetVersion`, `RtlGetVersion` and `VerifyVersionInfo`, the
  PEB's version fields, and the base's registry. The numbers are kept in one place in `rt/windows-x64/desktop.c`.
- **`version.dll`**: `GetFileVersionInfoSizeW`, `GetFileVersionInfoW` and `VerQueryValueW` read a file's version
  resource through the app's drive. The block's size and the "FE2X" after it are as Wine's are. Keys are matched
  without regard to case, and a string's length is given in characters.
- **`tests/run.sh win64api`**: `fixtures/win64api` is a 64-bit program with a version resource of its own. In Node,
  strict, it prints 18 lines that must be Windows' documented answers, checked by hand.
