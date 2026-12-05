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
  guest, and the host lifts it meanwhile; the next run is lifted
  ([How](#2-any-program-at-once-a-first-tier)). Cold, `sh -c 'echo; md5sum'` in an amd64 image with nothing lifted
  takes 4 s on qemu-user; once lifted, 1.8 s.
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
against 3.2, and the lifted desktop is ahead on every measure ([Fast](#4-fast)). The picture costs the kernel's thread 3
to 5 times less than with the SDK's `frame()`. Lifted Xorg rejected fonts of two-byte encodings (xterm's wide font)
until a signal's frame was moved below x86-64's red zone ([Fast](#4-fast)).
- **JWM on x86-64 too, and a function the lifter missed no longer kills the program.** JWM (cairo, pango,
  harfbuzz, glib) jumped into a libharfbuzz function the lifter had not found; the lifter now finds that kind
  (an address taken in code), and a miss of another kind is lifted again with the address as one more entry,
  the task asleep meanwhile ([Limits](#limits)). The same desktop as on arm64, all x86-64:
  ![JWM, xterm, xeyes and xclock, x86-64, lifted](../img/linux-gui-x86-64-jwm.png)
- **More X programs, each lifted the first time it runs** (`GUI_APPS=1`, `apps.sh`): xcalc, xmessage and xfontsel
  (Xaw, Xmu, Xt), on qemu-user the first time and lifted the next:
  ![xcalc, xmessage and xfontsel beside xterm, x86-64, lifted](../img/linux-gui-x86-64-apps.png)
- **GTK 3, lifted.** `gtk3-demo` and `gtk3-widget-factory` (about 60 libraries, glycin's Rust image loaders, SVG
  icons through librsvg) draw and take the pointer; a demo started from the list opens its window. Getting there
  fixed a dozen gaps (Rust's jump tables in the lifter, epoll events that overran a stack canary, held browser
  connections, stale locks, a library lifted twice); gtk3-demo starts again in 5 to 7 s, against 4 to 5 on kwemu
  ([GTK 3](#2-any-program-at-once-a-first-tier)):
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

## 2. Any program, at once: a first tier

PISCO lifts a program the first time it runs, on the host, before it goes on: busybox 55 s, libcrypto 7.5 min.
That is the wait a person sees the first time anything new runs. The first tier removes it:

- **Who may go to the first tier.** x86load, which turns an exec of an x86-64 file into an x86-64 task, marks the
  task clean and keeps its first stack (argc, argv, environment, auxv). The task stays clean while it only does
  what a second start would do again: mmap, open and read files (not standard input), fstat, mprotect, brk,
  sigaction, the TTY queries a loader makes (`harmless()` in `runtime.c`). Anything else (a write, a fork, an
  ioctl that changes something) makes it dirty.
- **What happens on a miss.** Code that no lifted program holds is met: the runtime asks the page for the image
  without waiting. The page asks the supervisor (a second, so that one lifted for an earlier container comes back
  at once), and otherwise has it lifted in the background and answers "later". A clean task is then made to
  `execve("/.pisco/qemu-x86_64", ["qemu-x86_64", "-0", argv0, path, args...], envp)` from where it is: the same
  program, arguments and environment, on qemu-user (an aarch64 program under kwemu).
- **A dirty task sleeps.** It cannot be started again, so it waits for the lift, which goes ahead of the background
  ones; but not in the page, which would stop the whole kernel (the page's answer suspends the kernel's one thread
  through JSPI): the runtime makes the task `nanosleep` half a second and try again, RAX kept, and the kernel runs
  the other tasks meanwhile. Xorg loading its modules with `dlopen` after it has started is such a task.
- **What else is lifted.** At that moment musl's loader has usually mapped every library the program needs:
  `r_debug`'s `link_map` (through the program's `DT_DEBUG`) names them, and they are lifted in the background too.
  The next run finds them lifted.
- **Lifts outlive the container.** A lift for a later run is queued on disk by the supervisor (the image beside
  the modules, `*.queued`) and answered at once (202); a runner of its own (a shell loop under `flock`, in a
  session of its own) lifts the queue, oldest first, after the container and its supervisor are gone. A lift a
  task waits for runs at once, into a temporary file renamed when done, with a lock file the runner respects.
  (The first version kept the queue in the page and each lift's request open until it was done: six of them took
  every connection the browser has to the supervisor, and the guest's file reads, which go the same way, stopped.)
- **The tier, in the guest.** tabc's init bind-mounts `/tabc/bin` (x86load and qemu-x86_64) at `/.pisco` in the
  container's root. qemu-x86_64 is Alpine's (static, aarch64); `setup.sh` fetches it.

Measured on a cache with nothing lifted (`sh -c 'echo hello; md5sum /bin/busybox'`, amd64 alpine:3.24.4):

| | first run | the runs after |
|---|---|---|
| before (a lift is waited for) | about 70 s (musl's loader 10 s, busybox 55 s, then the command) | 1.8 s |
| the first tier | 4.1 s (`/bin/sh` and `md5sum` on qemu-user; both lifted meanwhile, about 65 s) | 1.8 s, lifted |

The x86-64 desktop of section 1, from an empty cache, shows the trade's other side: the install and Xorg's first
start ran mostly on qemu-user (apk's triggers: `update-mime-database` 10 min, `fc-cache` 3 min), and the first
desktop drew its background and little else for minutes; the run after it was lifted (section 4).

**A task that cannot go to qemu-user: a shallow lift, in a second.** qemu-user takes a program only at its exec. A
task already running (Xorg loading its driver with `dlopen`, JWM meeting harfbuzz) that meets code not lifted used
to sleep through the whole lift: seconds for a small module, a quarter of an hour for harfbuzz. Now the page asks
the host for the functions at that address only (`lift?shallow=<pc>`): the lifter's `--shallow N` lifts the
function there and what it calls, breadth first, up to about N instructions (4000), and `lift-side.sh`'s `SHALLOW`
compiles it for speed, not for run time: `-O1`, 4 parts, each memory access a call (`GUEST_SLOW_MEM` in `rt/cpu.h`,
not the inlined TLB check: 12 s for harfbuzz's first 13,000 instructions on a busy machine, against 27 at `-O1`
and 34 at `-O2`). The module is registered beside the program's others; a call into a function it does not have
goes through `rt_call` to the others (`other_of`: every program with the same code at the same place), or is a miss
that brings another shallow lift. The whole program is lifted meanwhile and, once registered, takes the place of
all of them. With `fbdev_drv.so` and `libshadow.so` taken out of the cache, Xorg came up in 2 s on five shallow
lifts of 0.6 to 1.4 s each, and the whole modules replaced them 6 and 9 s later. A miss in a whole program (a
function the lifter did not find) takes the same path, and the whole program is lifted again with the address
meanwhile.

With harfbuzz (1.2 MB) taken out of the cache, JWM came up on shallow lifts too, while the whole library took 6.5
minutes: but JWM met 118 of harfbuzz's functions one after the other, 106 of them exported ones (pango calls them
through the PLT), each a shallow lift of about a second, and it holds the X server grabbed while it waits, so the
desktop stayed blank for about two minutes. A shallow module is kept until the whole one is there, so a second run
has them all at once; for the first, lifting the exports together would trade most of those waits for one longer
one. Two bugs found on the way: the page awaited a whole lift when a task asked a second time (an await there
suspends every task: the guest froze for four minutes), and a module lifted again kept its name, so Chrome's cache
gave the old one (now fetched with `cache: "no-cache"`).

**A bigger program: GTK 3's `gtk3-demo`.** Installing `gtk+3.0-demo` on the x86-64 desktop brings about 60
libraries (GTK, GDK, GIO, cairo, pango, harfbuzz, glycin and its loaders, Mesa through libepoxy). Each problem it
met is a gap the smaller programs had not reached:

- **Six held requests.** A whole lift a task waits for keeps its request open until it is done, and the supervisor
  does them one at a time. `gtk-query-immodules-3.0` (an apk trigger) loaded libgtk and four input-method modules:
  five held requests and a sixth for the next module took the browser's six connections to the supervisor, and the
  shallow lift the task then asked for never went out (it slept for 30 minutes with every other shallow lift done).
  The page now sends two whole lifts at most and keeps the others waiting; apk's GTK install takes 13 s again.
- **The same library, another sha256.** The image is read from the task's memory with its data as the program
  left it: libgtk met again after its code ran (a miss) had another sha256 and was lifted a second time. The page
  keys images by their executable segments too: the same code is the program first met with it, with its sha256
  and image.
- **35,696 exports.** libLLVM (pulled in by Mesa's libgallium, through libepoxy's libGL) has more exported functions
  than the runtime sent (16,384): the address the task waited at was dropped, the page lifted the last export
  instead, and the task met no function at libLLVM's `_init`. The list holds 131,072, and its last slot is always
  that address. `GDK_GL=disable` keeps GTK from probing GL at all (Xorg runs with no GLX here anyway).
- **Rust's jump tables.** libglycin (GTK's image loading, in Rust) met 35 misses, each a whole lift again: its
  matches on an enum's tag either have no compare at all (`sub rcx,2; cmovb rcx,16; movsxd rcx,[r15+rcx*4]`) or
  compare a value the index is computed from (`lea eax,[rsi-8]; cmp eax,-8; jbe default; dec esi`). The lifter now
  carries a compared range back through the register it was computed from, and reads a table with no bound while
  its entries land in the function and are instruction starts there, up to where the next object the code names
  starts (Rust's tables follow one another, and the next one's entries, taken against this base, land in the same
  function: one such entry, a byte into a `movss`, split real code and trapped). 26 of the 35 are found ahead.
- **A screen saver.** X blanks the screen after ten idle minutes, which looked like a hang: Xorg runs with
  `-s 0 -dpms`.

With those, `gtk3-demo` draws its window within four minutes of its start, on a run whose libraries were lifted
before (35 misses on the way, each a shallow lift while the library is lifted again), and runs its demos:

![gtk3-demo, x86-64 lifted, on Xorg in the tab](../img/linux-gui-x86-64-gtk3.png)

![gtk3-demo's Button Boxes, opened from its list](../img/linux-gui-x86-64-gtk3-buttons.png)

How long it takes, from the command to the window drawn (screenshots every 2 s; the same `start.sh` with `GTK=1`):

| | arm64, kwemu | x86-64, lifted |
| --- | --- | --- |
| first start in a new page | about 1 s after `GTK-START` (guest clock) | 27 s (about 30 misses, shallow lifts cached) |
| started again in the same page | 4 to 5 s | 9 to 15 s; 5 to 7 s with the fixes below |

The first restarts were slower lifted than on kwemu (unlike the X programs, section 4), and not for lack of speed
in the lifted code: a V8 profile of the guest's worker over one was 78 % idle, lifted code 9 %, the runtime 4 %.
The runtime's 0.2 s naps for an answer from the page were 3 in that restart (`diag_naps` logs them). A trace of
every system call over another (`pisco_trace(2)` in the guest's worker, through DevTools) found where it waited: a
task of libglycin napping on a miss for 42 s, about 120 naps, while the shallow lift it waited for queued its
compiles for memory (`memslot.sh`) behind a whole lift of libglycin on the same machine, and then shared the CPU
with it (28 s instead of 1 or 2). Every miss starts such a whole lift again (15 minutes of clang on every core for
libglycin). A shallow lift's compiles now skip the book, and the supervisor's whole lifts run under `nice -n 19`:
the restart then draws in 5 to 7 s, two new misses on the way. The rest of the gap to kwemu, and the first start
(131 s on a fresh page whose shallow modules the whole lifts had replaced, 20 misses), come from the same source:
misses that each lift a library again, on the machine that runs the browser.

`gtk3-widget-factory` (from the same package) shows the two ends of the first tier. Met for the first time, it ran
on qemu-user: 3 min 46 s of CPU and no window yet, all of GTK emulated twice (qemu-user under kwemu). Started again
lifted (its 170 KB lifted in the background meanwhile), it stopped at once in musl's `__stack_chk_fail`, called
(the runtime now prints a `hlt`'s caller) from libmount's `mnt_new_monitor`, which GIO calls to watch mounts. It
waits for one epoll event in a 12-byte struct on its stack, and the runtime converted epoll events in place, asking
the kernel for fewer so that its 16-byte ones fit: for one event, one, 16 bytes over 12, over the canary. A few
events now land below the stack and are copied (and `epoll_pwait2` gets the same); the widget factory runs:

![gtk3-widget-factory, x86-64 lifted](../img/linux-gui-x86-64-gtk3-widgets.png)

## 3. One library, one lift

A lifted module is keyed by the sha256 of the program's image, rebuilt from memory when its code is first met
(`ask_host` in `runtime.c`). For a library that image held two things that differ from one program to the next:

- **Its address.** musl's loader maps a library where the kernel puts it (`mmap(0, ...)`); with the bottom-up layout
  that depends on what the program mapped before, so libX11 sat at a different address in xterm and in xeyes.
- **Its relocated data.** The loader has filled its GOT with the addresses of other modules' symbols (and of the
  program's own: copy relocations, interposition) before any of its code runs.

So the same file was lifted once per program that mapped it differently: of the 52 images an x86-64 desktop's
first runs met, 23 were such repeats (same size, another sha256). Two changes in `runtime.c` make one image per
library:

- **An address per library.** The runtime notes the path of the last `.so` opened and, for the `mmap(0, ...)` of
  that descriptor which follows, asks the kernel for an address of its own: a 256 MiB slot of a 16 TiB region,
  from the path's hash (`lib_address`). It is a hint: where the slot is taken, the kernel chooses, and that
  library gets a lift of its own.
- **A canonical image.** Before the hash, each of the library's relocations is set to what its own base gives
  (`R_X86_64_RELATIVE`: base + addend) or to 0 (everything that depends on another module). The lifter reads code
  and the tables it needs from the image (jump tables are relative or `RELATIVE`), not other modules' addresses.

With them, libfreetype is one image (`30af9415…`) for fc-cache, xterm and JWM. Over the runs that followed, 100
images were met and none of the large ones repeats: the 9 images left of a size another one has are 12 to 33 KB
(modules of the same size, as far as sizes tell). Before, libraries of 106 KB to 1.4 MB were lifted three to five
times each.

## 4. Fast

### The picture: only the rows that changed, off the kernel's thread

The kernel runs on one thread, the worker's, and everything else the worker does takes time from the guest. The
first version sent a frame as the SDK gives it: every 33 ms `frame()` (the whole picture copied to RGBA), a hash of
it, and a post of the 3 MiB when the hash changed. The second reads the framebuffer in place, compares it with the
last frame row by row, and posts only the band of rows that changed, as XRGB; the page converts it and draws only
those rows. On the arm64 desktop with `bench.sh` running (`display:` lines of the log, every 10 s; both runs on a
machine also busy lifting, so the times are indicative):

| | the worker's time on the picture, per 10 s | frames per 10 s |
|---|---|---|
| whole frames, RGBA on the worker | 0.83 to 2.77 s (8 to 28 % of the kernel's thread) | 1 to 74, all 768 rows |
| changed rows, XRGB, converted on the page | 0.18 to 0.94 s (2 to 9 %) | 1 to 67, 150 to 680 rows |

In the same runs xterm's start took 3.0 to 7.0 s against 7.9 to 13.3 s, and its scroll of 20,000 lines 9.7 to
14.5 s against 13.2 to 18.7 s.

### The desktops side by side

`bench.sh` in the running desktop, the same on both: twm (`WM=twm`), the Latin bitmap fonts only (`LATIN_FONTS=1`,
below), the packages from a local cache, the lift runner paused and nothing else running; one run each, after a
warm-up run:

| | arm64, kwemu | x86-64, PISCO (lifted) |
|---|---|---|
| `apk add` of the desktop | 25 s | 23 s |
| Xorg up | under 1 s | 1 s |
| xterm start (the first, then three more) | 0.83 s, then 0.54 to 0.58 s | 1.26 s, then 0.38 to 0.52 s |
| xterm, `seq 1 20000` scrolled through it | 1.56 to 1.61 s | 1.08 to 1.28 s |
| `xsetroot` 200 times (a process start and a few requests each) | 3.6 s | 5.3 s |

Lifted, the desktop is 1.3 to 1.5 times faster on what runs in a program (xterm's start and its scroll: xterm, Xlib and
Xorg drawing text through pixman), and was 1.5 times slower on starting processes (no longer, below). Without an X
server the process start is closer: `xsetroot` failing to connect, 50 times, 1.2 to 1.4 s on arm64 against 1.6 to 2.3 s
lifted; `/bin/true` 50 times, 0.43 to 0.51 s against 0.71 to 0.77 s.

Measured again later (`starts.sh` in a container with no display, 100 starts a batch, `prof.mjs` profiling the
kernel's worker meanwhile, a lift compiling on the same machine), the process start is no longer slower lifted:
`/bin/true` 100 times, 0.41 to 0.68 s lifted against 0.57 to 1.08 s on arm64; `xsetroot` (failing to connect,
ten libraries to link) 100 times, 0.62 to 0.86 s against 0.93 to 1.43 s. Of a lifted `xsetroot` start, 43 % is lifted
code, two thirds of it musl's dynamic linker (`gnu_lookup_filtered`, `find_sym`, `do_relocs`: the symbol lookups),
29 % the kernel, 10 % PISCO's runtime (`mmu_read`, `run_from`, `rt_call`) and 5 % the kernel's `kw_user_addr`,
which fills PISCO's TLB again in each new address space.

**Measured again with every font, and Xorg without its shadow buffer.** The same desktop on both (twm, all of
Alpine's bitmap fonts now that they load lifted), `bench.sh` on a machine otherwise idle:

| | arm64, kwemu | x86-64, PISCO (lifted) |
|---|---|---|
| `apk add` of the desktop (packages cached) | 32 s | 26 s |
| xterm start (after the first) | 0.67 to 0.75 s | 0.63 to 0.81 s |
| xterm, `seq 1 20000` scrolled through it | 1.70 to 1.90 s | 1.21 to 1.87 s |
| `xsetroot` 200 times | 3.5 s | 6.0 s |
| the same three with `ShadowFB` off: xterm start | 0.68 to 0.75 s | 0.54 to 0.64 s |
| xterm scroll | 1.79 to 1.81 s | 1.19 to 1.39 s |
| `xsetroot` 200 times | 3.2 s | 2.6 s |

A profile of the lifted `xsetroot` loop (`prof.mjs`) had 45 % of the kernel's worker in one function of Xorg's
`libshadow`: the copy of each repainted area from Xorg's own buffer to `/dev/fb0` (a whole screen, each time the
root window is painted). With `Option "ShadowFB" "off"` the fbdev driver draws into the mapped framebuffer itself,
and the copy is gone; `start.sh` now does that (`SHADOWFB=on` for the driver's default). With it the lifted
desktop is faster than kwemu's on all three: 1.1 to 1.4 times on the start, 1.3 to 1.5 on the scroll, 1.2 on
`xsetroot`.

**The fonts (fixed): a signal wrote over the red zone.** With all of Alpine's bitmap fonts, lifted Xorg answered
xterm's `X_OpenFont` with BadAlloc for the fonts of two-byte encodings (`12x13ja`, the iso10646 ones), never on
arm64 or with Xorg on qemu-user. A harness that opens fonts through libXfont2 as Xorg does (`xfont2_init`, the font
path's `open_font`) loaded them lifted, until it got what Xorg has: SIGALRM every few milliseconds (Xorg's smart
scheduler; `-dumbSched` made the fonts load). Then zlib's `gzread` of `12x13ja.pcf.gz` failed lifted ("invalid
distance too far back", 106 KB in): a big font takes long enough to decompress for a signal to come in the middle,
and libXfont2's reader turns any read failure into AllocError. The cause: x86-64 code keeps data in the 128 bytes
below RSP (the red zone: zlib's `inflate_fast`, a leaf function, keeps its locals there), and arm64's kernel, which
delivers the signal, puts its frame right below the sp it has: over them. The runtime now keeps an x86-64 task's sp
128 bytes lower while it is out of lifted code (a bit in its tag says so, so that a signal's frame, sigreturn and
fork carry it), except across `rt_sigreturn` (whose frame the kernel reads at sp) and `clone` (whose child gets the
stack asked for). The desktop now runs with every font, and the "Xorg exited once" was likely the same.

**Fixed on the way.** The runtime registered at most 64 programs (a desktop maps more: xterm's 65th library got
SIGILL); now 1024. The lifter had no 16-bit `idiv` in 64-bit code (libfreetype's `idiv si`: fc-cache got
SIGILL). Lifts, traps and exceptions in lifted code are logged with their address.

## What this says about the roadmap

The roadmap proposed alongside this work (an architecture of interchangeable execution back ends: the lifter,
FEX or Box64, KVM, unkernel; a P0 to P3 list) reads differently after a day of this. Where today's evidence bears
on it:

- **unkernel integration is the Linux direction, not a P1.** A kernel compiled to wasm with lifted user programs is
  what tabc-pisco is, and it runs a desktop, apk over TLS and Lua, faster than kwemu on compute
  ([tabc-pisco.md](tabc-pisco.md)). The lifted microVM (Linux itself lifted) stays the way to run a kernel that has
  no wasm build; for Linux, compiling the kernel wins on every count measured.
- **No universal software MMU: confirmed, and the hybrid shows where one belongs.** Lifted programs in a real kernel
  need its MMU (fork, mmap, copy on write); PISCO's TLB filled from `kw_user_addr` is that, and nothing of it
  reaches the other runtimes. The principle "a feature for one runtime costs the others nothing" held here: every
  change of this page is in `tools/tabc-pisco`.
- **Differential testing (P0): the first tier is a ready oracle.** The flags bug of tabc-pisco.md (one TLS handshake
  in three) took hours to find. The guest now holds qemu-user beside the lifted code: running a program both ways
  and comparing its output, or its registers at each system call, is a few lines in the runtime. That is cheaper
  than KVM and FEX as oracles and runs where the bugs show, in the browser. It found the font bug: a small
  program run lifted and on qemu-user in the same guest, the same libraries, split it in four runs (libXfont2 fine,
  zlib fine, zlib under SIGALRM wrong), where reading the lifted libXfont2 had found nothing in a day. A harness
  per library, run both ways, is the cheapest oracle there is.
- **Register summaries (P0): yes; calls are the gap left.** Lifted code beats kwemu on loops (2.6 to 4.8 times) and
  loses on call-heavy code (fib, 72 ms against 53). That is what register summaries address.
- **ABI thunks (P1): for graphics first.** In Linux the thunk that pays is the GPU: unkernel already forwards GL
  (virgl on WebGL2) and Vulkan (on WebGPU) from the guest's Mesa. A lifted x86-64 Mesa using them is the next step
  for a GPU desktop, before libc or libm thunks, which the lifted code already runs at near wasm speed.
- **What the roadmap misses: the lift is the user's wait.** The time a person sees is lifting (busybox 55 s,
  libcrypto 7.5 min), not running. Three things cut it, in order of effect: (1) a shared cache of lifted modules,
  keyed by the image's sha256, so that Alpine's libcrypto is lifted once for everyone (the canonical library images
  of section 3 make the key the same in every program); (2) the first tier (section 2), so that nobody waits; (3)
  a faster lift for the first run (a split that keeps every compiler busy: one part of libcrypto took 8 minutes
  alone; `-O1` saves only 12 % of clang's time, which no one pass dominates).
- **What the roadmap misses too: a lift is never complete, so recovery must be built in.** Static discovery misses
  code (an address taken past a call that does not return, a `switch` bounded through another register); each
  miss was a SIGILL. Lifting again with the address, the task asleep meanwhile, and keeping the address for every
  later lift turns a crash into a wait, and a shared cache turns that wait into one person's, once. The same holds
  for the ABI between two kernels' views of a task: the red zone was a contract (x86-64's) the arm64 kernel did
  not know, and nothing but a signal at the wrong instruction showed it.
- **Next for the first tier: an interpreter, not only qemu-user.** qemu-user can take a program only at its exec;
  a task already running (JWM with a display open, Xorg loading a module) that meets code not lifted can only
  sleep, and a sleeping X client can stall the display (a server grab). An x86-64 interpreter in the runtime, on
  the same `Cpu`, memory and helpers the lifted code uses (`rt/cpu.h`), would run that code at once, slowly, in the
  task itself, while the lift goes on; the lifter's instruction semantics are the interpreter's, one `case` each.
- **A miss must not cost a whole lift.** GTK 3 showed the price of the recovery above: each miss lifts the library
  again (libglycin: 15 minutes of clang), on the machine that also runs the browser, and Rust's code has many (its
  matches on enum tags are tables with no bound in the code). Lifting the functions a miss reveals into a small
  module of their own, kept beside the whole one in the cache (as the shallow lifts are for a run), and folding
  them into the whole lift only now and then, would make a miss cost seconds for everyone.
- **Defer KVM, FEX and Box64, libkrun, native relinking** for the browser: none runs there. They belong to a native
  host, which [hosts.md](../hosts.md) already weighs.

What came of these points, and of the lifter's place once an emulator runs x86-64: [x86-paths.md](x86-paths.md).

## Limits

- **The first run of a large x86-64 install is slow either way.** On qemu-user under kwemu a heavy program crawls
  (`update-mime-database` 10 min); lifted, it waits for the host: the desktop and what apk's triggers run came to
  about 150 images, 21 MB of x86-64 code, lifted one at a time (libstdc++ alone: 121 MB of C, half an hour on 4
  cores). The first tier only trades one wait for the other; a shared cache of lifted modules is what removes it.
- **The first tier and its queue are a proof of concept.** Nothing chooses between waiting and qemu-user by the
  program's size; a lift a task waits for and the runner's lift of the same program wait on one lock file, so a
  stopped runner stops that task (it happened while the runner was paused for a benchmark); the queue is lifted
  oldest first, with no notion of what the desktop needs first. A task already past the harmless syscalls (JWM,
  after it has opened the display) cannot be re-executed on qemu-user, so it waits for every library it misses:
  on x86-64 xterm, xeyes and xclock came up at once while JWM waited for its cairo and pixman lifts.
- **JWM on x86-64 met a function the lifter had not found** (fixed, see below): after about 16 minutes of lifts it
  ran, then jumped to a function of libharfbuzz (offset 0xa8660) whose address is taken in code (`lea rax,[rip+f]`, a
  callback), and the runtime's `enter` sent it SIGILL (the screen went black: Xorg went with it, or reset). The
  function follows `call *__stack_chk_fail@GOT`, a call that does not return, which the lifter decodes as going on:
  the next function's code became the caller's too, and the lifter dropped an address taken inside the function being
  decoded. Now every address taken is an entry. Of the 85 cached libraries, 10 had such functions (1 to 43 each:
  harfbuzz, freetype, glib, gobject, gio, expat, lzma, librsvg, dav1d, glycin). A miss the lifter still makes is
  lifted again: the runtime's `enter`, at an address in a registered program that is no function and no return
  address, asks the host with the address as one more entry (wait mode 4); the supervisor keeps it beside the module
  (`<sha256>.extra`, an entry of every later lift of that image), lifts the image again and replaces the module, and
  the page registers the new one in the old one's place (the same code at the same addresses). Meanwhile a clean task
  goes to qemu-user and another sleeps and asks again. Tried with harfbuzz lifted by the old lifter: JWM slept through
  the lift (21 minutes, on a machine compiling two other libraries) and came up. It caught a second miss on its own a
  run later: a `switch` case of harfbuzz (`mov eax,ebx; shr eax,8; cmp ebx,0x20ff; ja default; ... jmp rax`), whose
  table the lifter had not bounded because the compare is on the register the index is computed from, before it. The
  lifter now follows that too (the steps from the compared register's last write to the compare, a few plain
  instructions with nothing branching into them): 9 more tables in the 81 cached libraries (harfbuzz 7, freetype and
  fribidi 1 each), none lost. While a task sleeps through such a lift it may hold the X server grabbed (JWM
  reparenting a window): the other clients wait with it.
- **A large library's lift is heavy on the host.** A 3.6 MB library (1.2 million instructions) is 16 units of 5.5 MB
  of C, each 1.6 GB and 4 to 50 minutes in clang; four at once on 8 GB had one killed, which ended the lift after 37
  minutes (lift-side.sh now runs no more compiles than the memory available holds, at up to 400 bytes per byte of the
  largest unit's C: clang took 1.6 GB for 5.5 MB, 0.4 GB for 1.7 MB).
- A program loaded with `dlopen` after it has done work waits for its lift (asleep, the others run): lifted Xorg
  waited about a minute for its five modules the first time.
- **The cache these runs used mixes lifters.** `LIFT_TOOLS_KEY` kept modules across lifter changes that only add
  instructions or entries; a module lifted before one of them keeps what that lifter did (a librsvg lifted before
  the fixes above trapped in JWM at an instruction the current lifter lifts). Without the key (`lift-side.sh
  --tools` hashes the lifter) a lifter change lifts everything again, which is right and takes hours.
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
run amd64 env WM=twm /opt/gui/start.sh                   # x86-64, PISCO (the first runs on qemu-user, see above)
run "" env WM=twm GUI_BENCH=1 /opt/gui/start.sh          # bench.sh once the desktop is up ("BENCH" lines)
node $G/shot.mjs 9333 shot.png                           # a screenshot of the tab, from another terminal
run amd64 env PKG=xsetroot PROG=xsetroot /opt/gui/starts.sh   # process starts, 100 a batch ("STARTS" lines)
node $G/prof.mjs 9333 10 prof.json                       # meanwhile: 10 s of the kernel's worker, profiled
```

A package cache mounted at `/opt/apkcache` (`-v <dir>:/opt/apkcache`) makes the second install local. The lifted
modules are kept in `$XDG_CACHE_HOME/tabc/pisco/lifted` by the sha256 of each image and `lift-side.sh --tools`;
the background queue (`*.queued`, the images beside them) is in the same directory.
