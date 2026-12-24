---
title: Android, signed in on the machine (work in progress)
---
On the lifted machine, in Node, the app signs in to its service and stays signed in from run to run as one device
([docs/android.md](https://github.com/Yhozen/pisco/blob/7f4474159e06/docs/android.md)). What it took:

- **`SW_DISK_KEEP=<file>`**: a machine's disk that keeps the guest's writes in a file. The service knows a device
  by an id the app keeps in its data; with the writes only in memory, each run was a new device.
- **`SW_DATE=<seconds since 1970>`**: the machine's CMOS clock from that date instead of 2005-01-01.
  `tools/android/run-machine.sh` gives it the host's.
- **Room on the disk**: `tools/android/mkdisk.sh` leaves 512 MiB free (`DISK_FREE`); a disk sized to its files
  failed with `SQLITE_FULL`.
- **CA certificates** on the disk: the oracle's trace never opened them, and a TLS check failed without them.
