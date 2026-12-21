---
title: "The 64-bit runtime: what else a 2016 game's start asks of the system"
---
Rise of the Tomb Raider's start, and the libraries linked into its exe, ask the system for a few more things that
`base/windows-x64` did not answer. Each now gets the answer its documentation gives:

- **A C runtime of the 2010s** (Bink's, linked statically): `HeapSetInformation` gives `TRUE`, and `SetHandleCount`
  gives back the count asked for, as Windows NT does.
- **Where the user is**: the United States, as the locale (en-US) says. `GetUserGeoID` gives nation 244.
  `GetGeoInfoA` and `GetGeoInfoW` give its codes and names. `GetLocaleInfoEx` gives `LOCALE_IGEOID` as a number.
- **The system's folder**: `GetSystemDirectoryW` gives `C:\WINDOWS\system32`, the base's folder.
- **Module names**: `K32GetModuleFileNameExA` and `K32GetModuleBaseNameA`, for the one process there is. A name too
  long for the buffer is cut, and still terminated.
- **Folders and files**: `SHCreateDirectoryExW` makes a folder and the missing folders above it. `LockFileEx` and
  `UnlockFileEx` grant their lock at once, since no other process is there to hold one.
- **The registry and the debugger**: `RegCreateKeyExA` says whether it made the key or opened one that was there.
  dbghelp's `SymSetSearchPath` gives `TRUE`.
- **`tests/run.sh win64api`** checks them in 7 more lines (31 in all), each against the documentation.
