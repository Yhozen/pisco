---
title: "The 64-bit runtime: what a 2016 game asks after its swap chain"
---
Between its swap chain and its first 300 seconds of frames in Node, Rise of the Tomb Raider asked the system and the C
runtime for a few things more:

- **The system:** `SetPriorityClass` (taken, it changes nothing: the host schedules the threads),
  `WaitForMultipleObjectsEx`, `GetPhysicallyInstalledSystemMemory` (8 GB, as `GlobalMemoryStatusEx` says) and shlwapi's
  `SHRegGetUSValueA` (the user's key, else the machine's, else the default).
- **The C runtime:** `strtok`, `strncat`, `_isatty`, `wcstoul`, `abs`, and a double's classes (`_dtest`, `_dsign`,
  `_finite`, `_isnan`).
- `tests/run.sh win64api` and `ucrt` have nine lines more on them.
