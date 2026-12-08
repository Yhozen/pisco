# Android apps on the machine: `android-x64` (experimental)

**Experimental: this page may change in any pull request, without a new schema.** A builder must say, when it
builds an app of this base, that the base is experimental.

`base/android-x64` is the machine of [microvm-x64](microvm-x64.md) (the same `[run]`, drive and network) with one
device more: the host of one Android process on it, its screen, input and log ([docs/android.md](../../android.md)).
The app is a Linux kernel, an initramfs that starts the process, and a disk with Android's files and the app.

## `[run]`

As [microvm-x64](microvm-x64.md#run): `kernel`, `initrd`, `cmdline`.

## The device

The process reaches the host through port 0xE6: it writes a call's number there, its arguments in RDI, RSI, RDX,
R10 and R8, and finds the result in RAX. The calls are the runtime's (`rt/android-x64/host.c`): its version, the
screen's size and density, a frame to present (RGBA rows), the next input event (a touch, a key, committed text),
a log line. A host shows the frames and sends the events; nothing else of the process is the host's.

## Not in the specification

As for microvm-x64: lifting a program or library when it first runs, the disk (`SW_DISK`), the network (`SW_NET`);
and the screen's size (`SW_SCREEN`), Node's input file (`SW_INPUT`) and last frame (`SW_SHOT`).
