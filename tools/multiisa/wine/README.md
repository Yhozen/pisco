# Wine on the in-browser Linux (a spike, not for main)

Question: can Rockstar's launcher run under Wine on the Linux of this folder (unkernel + kwemu), so that a Windows
program's ownership check is answered by the real launcher, and what would lifting the game's own code add?
Measured 2027-01-01 in Node 24 on WSL2 (the browser page was not tried). Nothing of any game or launcher is here.

## Worked

- `probe.c`: what Wine needs (signals, fixed and high mappings, fd passing, fork, epoll, 32-bit mode). On the kernel of
  patches 0001-0018 all pass except `set_thread_area` by `int $0x80` from 64-bit code (-ENOSYS) and with it the switch to
  32-bit code. `kernel-int80-compat-signals.diff` (on `vendor/src/linux-wasm-kernel`) allows that call, delivers signals taken in 32-bit code and returns
  there from the handler. With it every line passes. (The signal part has no test of its own.)
- Alpine's unmodified Wine 11 (new WoW64) then runs a 64-bit and a 32-bit Windows program: 8 s for the first, under 1 s after.
- Rockstar Games Launcher (a copy of an installed one, not signed in, no network) starts with its service and crash
  handler and shows "Connecting to Rockstar Games Services", as the same tree does on the real kernel. The window
  appears about 1.5 to 2 minutes after boot (screenshots every 15 s), the same before and after the float patch.
- Rockstar's installer draws its language page on the real kernel; Continue did not respond to synthetic clicks. Not taken
  further (the next page is likely the licence).

- HTTPS from a 64-bit and a 32-bit Windows program (`https.c`, WinHTTP to example.com) works with `gnutls` and
  `ca-certificates` in the image and the CLI's default network: 200 in 1 to 2 s.
- GTA IV (copied from its own install, never committed) started under this Wine, on the real kernel and emulated, runs
  its protection and says the Rockstar Games Launcher is required (within 12 s emulated): the copied launcher has no
  installer entries, and none were written by hand.
- **In a browser tab** (headless Chrome 159, `browser-main.js`, `browser-serve.mjs`: the web SDK, the disk read by HTTP
  ranges, 3 GiB guest) the launcher shows the same window within 2 minutes. There the bundled initramfs starts its own
  shell, so the page mounts an overlay over the disk and chroots into it; screenshots come back over the console.

## Graphics (read from the emulator's source, not run)

DXVK cannot start on unkernel's Vulkan (1.2 subset, no geometry shaders; D3D9 DXVK asks for them), and there is no
x86-64 ICD. Wine's own Direct3D 9 on virgl GL (2.1 on WebGL2) could plausibly draw a test program; whether shader model 3
and DXT textures work there is unknown. First experiment: x86-64 Mesa on the wasm renderer, then a small D3D9 sample.

## How

An ext4 image labelled `kwroot` made from Alpine packages (`../desktop/apks.py` with `wine xvfb xwd`), with a Wine
prefix made beforehand on the host in a user-namespace chroot, booted by unkernel's CLI with
`--disk wine.ext4 --append "console=hvc0 root=/dev/wda rw init=/bin/sh" --mem 3072 --no-net`. Screenshots are `xwd` of
Xvfb's root window. Apply `../unkernel-patches` then `../unkernel-patches-wine`, then the kernel diff (checked: 0001-0019 apply to a fresh
clone of 4cffbba). Building unkernel with wasi-sdk 34's clang needs `CLANG_NO_DEFAULT_CONFIG=1` and gcc for its wasm-ld.

## Speed

A 32-bit program (`bench.c`), per frame of 4096 float entities and a 4 KiB hash:

| | microseconds |
|---|---|
| Wine on the real kernel | 5.8 |
| lifted by pisco | 8.5 |
| lifted, with a 4096-entry TLB looked up at every access | 32 |
| emulated by kwemu, patches 0001-0018 | 2,350 |

The integer half alone was 3.8 times native emulated; the float half about 800 times, because kwemu's JIT compiled only
scalar add/sub/mul/div and moves. A first pass at packed arithmetic made the float half 2.2 times faster; `bench.c` was not
timed again after that pass.

`../unkernel-patches-wine/0019` compiles more: packed single add/sub/mul/div/min/max/sqrt, cmpps, shufps, unpck*,
movlhps, movhlps, cvtdq2ps, cvtss2sd, cvtsd2ss, cvtsi2ss/sd and cvttss2si/sd2si (32-bit integers), comiss/ucomiss, and movlps to memory.
Compiled code runs one only when MXCSR and the operands need no special handling and hands back otherwise. `insn.c`
(ns an instruction): unpcklps 54 -> 2, comiss 50 -> 9, cvttss2si 51 -> 9, addps 92 -> 15, sqrtss 59 -> 10, and in 32-bit code (`insn32.c`) movlps to memory 55 -> 4.
The float half of `bench.c` is 620 microseconds a frame (2,350 before; 880 without the movlps store): still about 100
times the real kernel. In 32-bit code `mulps` from memory (106 ns) and `xorps` from memory (58 ns) are not compiled, and
the loop uses both.

Checks, against this machine's CPU, 32- and 64-bit: `corr.c` (29 forms) and `cmp.c` (18: compares with branches, flags
pending before and after, conversions at the edges of the range) are identical. `torture.c` (30 forms, NaNs, denormals,
infinities, four MXCSR settings, sticky flags cleared or kept; 240 hashes) differs in 22, and the emulator without the
patch gives the same 240 hashes, so the patch adds none. The 22 are `sqrtps`, `sqrtss`, `cvtss2sd`, `cvtsd2ss`:
for one, `diffin.c` shows the emulator's `cvtss2sd` drops a NaN's payload and does not set the denormal flag.
The launcher and GTA IV reach the same two screens as before (run before the movlps store was added).

Not compiled: packed memory operands and double arithmetic for 32-bit code, 64-bit integer conversions, x87 (~120 ns).

unkernel's own `zig build test-x64` passes with the patch (exit 0, no failure, 23 minutes, run again after the movlps store): the floating point audit against the
physical CPU in every build, lockstep, and the randomized compiler fuzzers. A first version failed it on MXCSR flags and
NaN bits, which is why the compiled forms now hand back.

## Lifting the game inside this machine

Lifted code reads memory directly; a program in kwemu sees it through a software MMU. A lifted module called by the
emulator would have to look each address up (the third row: 3.7 times lifted code, still far below emulation). Not built.

## With a network (2027-01-01, no one signed in)

- Emulated, the launcher gets past "Connecting to Rockstar Games Services" and starts installing the Rockstar Games SDK
  (needs over 1 GB free). It ends in "failed to load due to an incomplete installation (code 1002)".
- The same launcher on the real kernel installs the SDK completely, so the failure comes from emulation. A time limit is
  a guess; not checked.
- With the SDK installed, on the real kernel, the window that should hold the sign-in page stays black. Still black with
  `--disable-gpu`, in a Wine virtual desktop and with a GL 4.6 override; with wined3d's GDI renderer or without d3d11 the
  launcher does not start. This blocks sign-in, at any speed.
- To type into the emulated machine: x11vnc in the guest dials a bridge on the host's loopback (`10.0.2.2`), which
  serves noVNC on `localhost`. It works; the scripts are not committed.

## Not tried

Sign-in, the Steam client (a Steam copy of the game needs it), graphics for a game (no Direct3D 9 path to the
browser's GPU here), running the game itself under this Wine.
