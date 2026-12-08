---
date: 2026-11-28
measured:
  pisco: this branch (conductor/linux-gui), on conductor/tabc-poc-bench
  tabc: https://github.com/fzakaria/tabc 8b7e7920606d5fc20197c19da92a1f308504dbe2 (1.0.0) with tools/tabc-pisco/tabc.patch
  unkernel: npm unkernel@0.2.0-261125-cec0a49, its one-CPU kernel (kwfb: /dev/fb0; kwinput: evdev)
  alpine: Docker Hub alpine:3.24.4, linux/arm64 (kwemu) and linux/amd64 (PISCO)
  chrome: 158.0.8127.88, headless, started by tabc
  host: the 4-core x86-64 test VM
status: research; a proof of concept in tools/tabc-pisco, nothing of it in any app or base
---

# A Linux desktop in a tab: Xorg on unkernel, x86-64 programs lifted or emulated at once

[tabc-pisco.md](tabc-pisco.md) runs amd64 containers in a browser tab: tabc's guest kernel (unkernel, Linux built
for wasm) with PISCO in it, their programs lifted ahead of time. This page gives that guest a screen, a keyboard
and a mouse and runs a desktop on them; then makes any x86-64 program start at once, lifted or not; then looks at
what makes it slow.

## Short answer

- **A desktop in a tab.** Xorg (Alpine's `xorg-server`, the `fbdev` driver, `evdev` input) on unkernel's
  framebuffer, JWM as the window manager, xterm, xeyes and xclock, in headless Chrome: the page shows the picture
  and sends the keys and the pointer. Typed into xterm, `uname -a` answers from the guest; a click on JWM's button
  opens its menu; the eyes follow the pointer. About 150 lines in tabc's page and supervisor
  ([How](#1-a-desktop-in-a-tab)).
  ![JWM, xterm, xeyes and xclock in the tab](../img/linux-gui-arm64.png)
- **Any x86-64 program, at once: a first tier.** A program PISCO has not lifted yet no longer waits for its lift
  (seconds for a small program, minutes for a large library): the task is started again on qemu-user, in the same
  guest, and the host lifts it meanwhile; the next run is lifted. A task already past its start gets the functions
  at its address lifted shallow, in about a second, while the whole program is lifted
  ([folded](../folded.md#linux-gui-first-tier-fast)). Cold, `sh -c 'echo; md5sum'` in an amd64 image with
  nothing lifted takes 4 s on qemu-user; once lifted, 1.8 s.
- **A library lifted once, for every program.** A library's image (what is lifted, keyed by its sha256) depended
  on where the loader mapped it and on what other modules its relocations pointed at, so the same library was
  lifted again for each program that mapped it elsewhere: 23 of the 52 images an x86-64 desktop met were such
  repeats. Each library now gets an address of its own (from its path), and its image is made the same in every
  program: no large library is lifted twice any more (before: libraries of 0.1 to 1.4 MB, up to five times).
- **The x86-64 desktop, lifted, and faster than arm64 on kwemu where programs run.** Xorg, twm, xterm, xeyes and
  xclock, all x86-64 and lifted; typed into xterm, `uname -m` answers `x86_64`:
  ![twm, xterm, xeyes and xclock, x86-64, lifted](../img/linux-gui-x86-64.png)
Side by side with the same desktop on arm64 (kwemu): xterm starts in 0.38 to 0.52 s against 0.54 to 0.58, scrolls 20,000
lines in 1.1 to 1.3 s against 1.6; apk installs it in 23 s against 25. Starting processes was 1.5 times slower
(`xsetroot` 200 times: 5.3 s against 3.6); with Xorg drawing into the framebuffer itself (`ShadowFB` off) it is 2.6 s
against 3.2, and the lifted desktop is ahead on every measure ([folded](../folded.md#linux-gui-first-tier-fast)).
The picture costs the kernel's thread 3 to 5 times less than with the SDK's `frame()`. Lifted Xorg rejected fonts
of two-byte encodings (xterm's wide font) until a signal's frame was moved below x86-64's red zone.
- **JWM on x86-64 too, and a function the lifter missed no longer kills the program.** JWM (cairo, pango,
  harfbuzz, glib) jumped into a libharfbuzz function the lifter had not found; the lifter now finds that kind
  (an address taken in code), and a miss of another kind is lifted again with the address as one more entry,
  the task asleep meanwhile ([Limits](#limits)). The same desktop as on arm64, all x86-64:
  ![JWM, xterm, xeyes and xclock, x86-64, lifted](../img/linux-gui-x86-64-jwm.png)
- **More X programs, each lifted the first time it runs** (`GUI_APPS=1`, `apps.sh`): xcalc, xmessage and xfontsel
  (Xaw, Xmu, Xt), on qemu-user the first time and lifted the next:
  ![xcalc, xmessage and xfontsel beside xterm, x86-64, lifted](../img/linux-gui-x86-64-apps.png)
- **GTK 3, lifted** (`GTK=1`). `gtk3-demo` and `gtk3-widget-factory` (about 60 libraries, glycin's Rust image
  loaders, SVG icons through librsvg) draw and take the pointer; a demo started from the list opens its window.
  Getting there fixed a dozen gaps (Rust's jump tables in the lifter, epoll events that overran a stack canary,
  held browser connections, stale locks, a library lifted twice); gtk3-demo starts again in 5 to 7 s, against 4 to
  5 on kwemu ([folded](../folded.md#linux-gui-first-tier-fast)):
  ![gtk3-widget-factory, x86-64, lifted](../img/linux-gui-x86-64-gtk3-widgets.png)

## 1. A desktop in a tab

unkernel's kernel has a framebuffer driver (kwfb, `/dev/fb0`, XRGB8888 in the guest's memory) and an input driver
(kwinput: an evdev keyboard, mouse and tablet), offered when the kernel is created with `display`. tabc does not use
them. The patch (`tools/tabc-pisco/tabc.patch`):

- **The supervisor**: `TABC_DISPLAY=WIDTHxHEIGHT` puts a `display` in the page's configuration.
- **The worker** (`page/guest.js`, where the kernel runs): `createKernel({display})`; every 33 ms, between the
  kernel's slices, the rows of the framebuffer that changed since the last look are copied and posted to the page,
  as XRGB. The SDK's `frame()` copies the whole picture as RGBA, on the kernel's thread, each time; the display's
  `pixels()` is the framebuffer in place, reached by wrapping `DisplayHost`'s methods (the SDK exports the class).
  The page's keys, pointer, buttons and wheel go to the guest's evdev devices (`domCodeToLinux`,
  `domButtonToLinux`).
- **The page** (`page/main.js`): a canvas above the terminal; the rows to RGBA and `putImageData`, on the page's
  thread; pointer and key events over the canvas to the worker. `tabcInput()` sends the same messages, for a test.

In the guest (`docs/research/linux-gui/start.sh`): `apk add xorg-server xf86-video-fbdev xf86-input-evdev jwm twm
xterm font-misc-misc font-cursor-misc font-dejavu xeyes xclock`, an `xorg.conf` with the fbdev device, the three
evdev devices and GLX and glamor off (nothing uses them on a framebuffer, and GLX would load Mesa), then
`Xorg :0 vt7 -sharevts -novtswitch`, the window manager (`WM`: JWM, or twm, which needs only the X libraries) and
the apps. The kernel has no virtual consoles (`CONFIG_VT` is off): Xorg is given `/dev/console` as its console and
never switches it. On arm64 (kwemu), the install takes 42 s (the packages from a cache) and Xorg is up in 1 s.
The guest needs more than 512 MiB (the container's writable layer is in memory, and Xorg brings Mesa and LLVM):
`-m 2048m`; for that PISCO's runtime moved from 1 GiB to 2 GiB in the kernel's memory (no change in speed).

## 2 to 4. The first tier, one lift per library, speed

How a program not lifted yet runs at once on qemu-user (`harmless()` in `tools/tabc-pisco/runtime.c`), shallow lifts
(`lift?shallow=<pc>`, the lifter's `--shallow`), GTK 3's gaps, one image per library (`lib_address`), the picture's
changed rows, the desktop measured against kwemu (`bench.sh`, `starts.sh`, `prof.mjs`) and the red zone:
[folded](../folded.md#linux-gui-first-tier-fast). The lifter's own fixes from this work (Rust's jump tables, every
address taken in code as an entry) are current, in `crates/lifter`. The headline numbers are in the short answer.

## What this says about the roadmap

This work was weighed against a roadmap proposed at the time (interchangeable back ends, a P0 to P3 list): the
points as written then are [folded](../folded.md#linux-gui-roadmap). What came of them, and of the lifter's place
once an emulator runs x86-64: [x86-paths.md](x86-paths.md).

## Limits

- **The first run of a large x86-64 install is slow either way.** On qemu-user under kwemu a heavy program crawls
  (`update-mime-database` 10 min); lifted, it waits for the host: the desktop and what apk's triggers run came to
  about 150 images, 21 MB of x86-64 code, lifted one at a time (libstdc++ alone: 121 MB of C, half an hour on 4
  cores). The first tier only trades one wait for the other; a shared cache of lifted modules is what removes it.
- **The first tier and its queue are a proof of concept.** Nothing chooses between waiting and qemu-user by the
  program's size; a lift a task waits for and the runner's lift of the same program wait on one lock file, so a
  stopped runner stops that task (it happened while the runner was paused for a benchmark); the queue is lifted
  oldest first, with no notion of what the desktop needs first. A task already past the harmless syscalls (JWM,
  after it has opened the display) cannot be re-executed on qemu-user, so it sleeps through a shallow lift for each
  function it misses: JWM met 118 of harfbuzz's one after the other and held the desktop blank for about two
  minutes.
- **A function the lifter did not find is lifted again.** The runtime's `enter`, at an address in a registered
  program that is no function and no return address, asks the host with the address as one more entry (wait mode
  4). The supervisor keeps it beside the module (`<sha256>.extra`, an entry of every later lift of that image), lifts
  the image again, and the page registers the new module in the old one's place. Meanwhile a clean task goes to
  qemu-user, and another sleeps on a shallow lift of the function. Each miss costs a whole lift again on the host.
  While a task sleeps it may hold the X server grabbed (JWM reparenting a window): the other clients wait with it.
  The misses found on the way: [folded](../folded.md#linux-gui-first-tier-fast).
- **A large library's lift is heavy on the host.** A 3.6 MB library (1.2 million instructions) is 16 units of 5.5 MB
  of C, each 1.6 GB and 4 to 50 minutes in clang; four at once on 8 GB had one killed, which ended the lift after 37
  minutes (lift-side.sh now runs no more compiles than the memory available holds, at up to 400 bytes per byte of the
  largest unit's C: clang took 1.6 GB for 5.5 MB, 0.4 GB for 1.7 MB).
- A program loaded with `dlopen` after it has done work sleeps through a shallow lift of each function it misses:
  with `fbdev_drv.so` and `libshadow.so` out of the cache, lifted Xorg came up in 2 s on five shallow lifts of 0.6
  to 1.4 s each, and the whole modules replaced them 6 and 9 s later.
- **The cache these runs used mixes lifters.** `LIFT_TOOLS_KEY` kept modules across lifter changes that only add
  instructions or entries; a module lifted before one of them keeps what that lifter did (a librsvg lifted before
  the lifter's fixes for missed functions trapped in JWM at an instruction the current lifter lifts). Without the
  key (`lift-side.sh --tools` hashes the lifter) a lifter change lifts everything again, which is right and takes
  hours.
- **Lifted code is large, and V8 gives up on it under memory pressure.** A module is about 30 times the x86-64
  code it holds (libglycin: 2 MB of code, a 77 MB module; libgio 1.3 MB, 36 MB), and V8 makes each module's code
  executable in one region (200 MB for libglycin). With the host's clang taking gigabytes for the next lift on the
  same 8 GB machine, Chrome's worker died four times in the GTK runs ("V8 process OOM (Make wasm code space
  executable)"; tabc's page went away). Lifting on another machine, and smaller modules, are the way out.
- PISCO needs the one-CPU kernel; the desktop runs on one CPU.
- The display is the framebuffer: no GPU. unkernel also has virtio-gpu (virgl on WebGL2) and a Vulkan driver on
  WebGPU, not tried here.

## Reproduce

```sh
tools/tabc-pisco/setup.sh   # tabc with the patch, the kernel, PISCO's runtime, qemu-x86_64
O=out/tabc-pisco G=$PWD/docs/research/linux-gui
run() {   # run <image arch> <command...>: the desktop in a headless Chrome, its DevTools on port 9333
  env TABC_DISPLAY=1024x768 TABC_CHROMIUM_FLAGS="--remote-debugging-port=9333 --window-size=1100,1000" \
    TABC_CHROMIUM=$(command -v google-chrome) TABC_SHARE=$O/share TABC_LOG_STDERR=1 \
    TABC_PISCO_LIFT=$PWD/tools/tabc-pisco/lift-side.sh ${1:+TABC_IMAGE_ARCH=$1} \
    $O/tabc run -m 2048m -v $G:/opt/gui alpine:3.24.4 "${@:2}"
}
run "" /opt/gui/start.sh                                 # arm64, kwemu: JWM, xterm, xeyes, xclock
run amd64 env WM=twm /opt/gui/start.sh                   # x86-64, PISCO (first runs on qemu-user)
run "" env WM=twm GUI_BENCH=1 /opt/gui/start.sh          # bench.sh once the desktop is up ("BENCH" lines)
node $G/shot.mjs 9333 shot.png                           # a screenshot of the tab, from another terminal
run amd64 env PKG=xsetroot PROG=xsetroot /opt/gui/starts.sh   # process starts, 100 a batch ("STARTS" lines)
node $G/prof.mjs 9333 10 prof.json                       # meanwhile: 10 s of the kernel's worker, profiled
```

A package cache mounted at `/opt/apkcache` (`-v <dir>:/opt/apkcache`) makes the second install local. The lifted
modules are kept in `$XDG_CACHE_HOME/tabc/pisco/lifted` by the sha256 of each image and `lift-side.sh --tools`;
the background queue (`*.queued`, the images beside them) is in the same directory.
