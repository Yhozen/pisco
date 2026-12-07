# Android apps (2026-12-05)

The Android runtime runs one Android app the way PISCO runs a Linux program: its code and the platform's own code,
lifted, with Android imitated where the app meets it. The first app is a third-party app (the owner's; not named
here); its APK is the user's own and nothing of it is in the repository.

**Status: under way.** What runs and what does not is in [Progress](#progress).

## The design

One Linux process runs ART (Android's own `libart`), the framework's jars and native libraries, and the app, on Linux
6.18 lifted (the Microvm x64 machine, [linux.md](linux.md)). There is no zygote, no system_server, no binder driver,
no SurfaceFlinger, no SELinux and no GPU:

- **The kernel is only the process's system calls.** ART asks a lot of a kernel (threads, futexes, mmap reservations
  of gigabytes, epoll, signals, Unix sockets, `/proc`); the machine's lifted Linux has all of it. The kernel is
  `recipes/android/kernel.config` on top of the Linux app's (madvise, membarrier, rseq, inotify, ext4).
- **Android's system services are Java objects in the process** (`android/java/`): each is a
  `java.lang.reflect.Proxy` of its AIDL interface attached to a `Binder`, so `IFoo.Stub.asInterface` returns it
  without a binder call. The activity manager starts the app's activities with the client transactions
  system_server would send; the package manager parses the APK with the framework's own parser, its signing
  certificate included; the window manager lays windows out with the framework's `WindowLayout`, draws each in
  software (Skia, in `libhwui`) into a bitmap, composes them and presents the result.
- **A launcher of our own** (`android/launcher/launcher.c`, built with the NDK like any Android program) creates the
  VM, registers the framework's JNI methods (`AndroidRuntime::startReg`), replaces the few natives that would reach
  binder or SurfaceFlinger, and runs `pisco.android.Main`.
- **The host** is one small C interface (`android/launcher/pisco_host.h`): the screen's size, a frame to present,
  input events to poll, a log line. On the machine it is a port (`rt/android-x64/host.c`, port 0xE6, the call's number
  in EAX and its arguments in the registers a system call takes them in); natively it is files (the oracle).
- **Everything Android-side is Android's own**: the x86-64 system image `x86_64-33_r02` (Android 13, API 33), the
  one Google publishes for the emulator, unpacked as Android's init would mount it (`/system`, `/vendor`, the APEXes
  under `/apex`). Its files the app's process opens, as the oracle's trace lists them (`recipes/android/files.txt`),
  go on the machine's disk with the launcher and the app (`tools/android/build.sh`).

Why not the spike's own dex translator ([research/android-runtime.md](research/android-runtime.md)): ART is the
class library's runtime, collector, threads, reflection and JNI already, and the framework's natives are Android's
own libraries; the lifter reads them. And not a whole Android on the machine: one process, not a system.

## The oracle

`android/oracle.sh` runs the same process natively, in a chroot of the same system image on a Linux x86-64
machine, with the host interface's native backend (frames as PNG files, input from a file). It is what the lifted
run is compared with: the app reaches its login screen there in about 2 s, takes typed text, and its login request
reaches the service. The session that drives it (where to tap, what to type) is a script given to `oracle.sh`,
kept out of the repository with the app.

## Build it and run it

```sh
# the system image's root, once (see android/README.md), then:
sh android/build.sh                                    # the launcher, the host libraries, pisco.jar
tools/android/build.sh <app.apk>                       # out/android-vm/root: the kernel, the initramfs, the disk
target/release/pisco build recipes/android             # the kernel lifted (about 18 minutes)
SW_DISK=disk.img SW_MEMORY=1200 SW_CMDLINE="$(sed -n 's/^cmdline = "\(.*\)"$/\1/p' recipes/android/recipe.toml) -- \
  /apex/com.android.art/bin/dalvikvm64 -Xusejit:false -cp /data/local/tmp/hello.dex Hello" \
  target/release/pisco run out/images/android          # fixtures/android-hello, on ART on the machine
```

Each Android library is lifted when the machine first meets its code (`web/lift.mjs`), into
`PISCO_LIFT_CACHE`.

## What it took

- **SSE4.1 in the lifter** (`roundss` and the rest of the rounding, `blendvps`, `blendvpd`, `blendpd`, `pmuldq`,
  `extractps`, `insertps`, `dpps`, `dppd`, `phminposuw`; FreeType) and `movbe`: Android's x86-64 ABI promises SSE4.2, and bionic's maths uses
  them. `fixtures/sse41` checks each against the CPU (`tests/run.sh avx`).
- **Jump tables of bionic's hand-written string functions**: offsets from the table, added by `lea` rather than
  `add` (`movslq (%r11,%rdx,4),%rcx; lea (%r11,%rcx,1),%rcx; jmp *%rcx`), with either register as the base, and
  indexed by a bit's number (`bsf`) or by what a loop left over: linker64's recovered tables went from 182 to 225.
- **The machine's devices before ` -- `**: the runtime announced its virtio devices at the end of the kernel's
  command line, where a ` -- ` had made them `/init`'s words.
- **`cmpxchg16b` in a machine's image** (ART's dex caches) read its operand from a garbage address: the lifter named
  the address `a_`, and the machine's memory macros declare an `a_` of their own, so `u64 a_ = (u64)(a_)` read the
  macro's uninitialised variable.
- **Shared jump tables**: bionic's memcmp jumps through one table of 80 entries from 11 places, each bounded by its
  own compare; each of the 11 now goes wherever any of them goes (the switch is on the target, so an extra case is
  never taken by mistake).
- **More instructions**: SSE3 (`movshdup`, `movsldup`, `haddps`, `haddpd`, `hsubps`, `hsubpd`, `addsubps`,
  `addsubpd`, `lddqu`; Skia), SSE4.2's `crc32` (bionic), `pclmulqdq` (BoringSSL: the machine's CPUID has it), `jrcxz`.
- **ART interprets everything, from no boot image** (`-Xint -Ximage:/nonexistent.art -Xnoimage-dex2oat`): ART's
  assembly interpreter (nterp) enters its 256 opcode handlers by computed jumps no lifter can follow, and a boot
  image's methods go through trampolines in `boot.oat`; interpret-only and imageless, only libart's C++ switch
  interpreter runs Java. Natively the app reaches its login screen that way in 3.2 s (against 1.8 s with the
  boot image's compiled code).
- **Misses lift again**: when code of a lifted library runs that its lift did not find as a function (a switch's
  case past the bound the lifter worked out, as in ART's verifier and libart's `std::sort`), the machine asks for
  the library again with that address a function's start; the host keeps such addresses by the library's code, as
  offsets in it (`code-<hash>.offsets` in the lift cache), and gives them to every later lift of it.
- **Libraries in parts**: the process maps 242 libraries, and most of them only run their constructors (the media,
  camera and codec libraries `libandroid_runtime` needs). A library under 1.5 MB is lifted first from where the
  machine met it (`lifter --only`: that function and what it calls); when code of it the part does not hold runs,
  the machine asks for the whole library, which is looked in first from then on. A larger one is lifted whole at
  once, in a piece of C per 256 KB of its code (clang's memory).
- **ART's long jumps**: ART delivers an exception to a frame higher up the stack by setting the stack pointer and
  returning to that frame's return address (`art_quick_do_long_jump`, from `X86_64Context::DoLongJump`). The lifted
  call sees the stack moved under it; in a program (not the kernel) the machine now drops what ran since and goes on
  at that return address, as it did already for a `longjmp` by a jump.
- **Relifts compile only what changed**: a library lifted again with one function more (a miss) keeps its other
  functions in the same pieces of C (by their addresses), and `tools/build-side.sh` keeps each piece's object by its
  text: linker64 lifted again with one function more took 68 s, against 189 s from nothing (2 of its 9 objects
  compiled again).
- **Crash reports**: `crash_dump64` and the runtime APEX's libraries are on the disk, so a crash in the process is
  reported as Android reports one; `SW_FAULT_ADDR` says which instruction faulted at an address.
- **Addresses past 2 GiB in the Node host**: a 600 MB disk and a gigabyte of RAM put the machine's memory past
  2 GiB, which the host's functions (and, with 2 GiB of RAM, its WASI calls) read as negative numbers.
- **clang 23 and `cvtdq2ps`**: wasi-sdk 34's clang stops with "Cannot select" on an int-to-float conversion of a
  16-bit interleave (`punpcklwd` then `vcvtdq2ps`, in one of the framework's libraries). An empty `asm` on the
  vector between them (no instruction) keeps clang from fusing the two.
- **`phminposuw`** (FreeType).
- **A library's lift wherever it is mapped**: ART's threads map memory in another order each run, so a library is
  at another address each time (the same 891 KB library at 0x7fffe2ce8000 in one run, 0x7fffca511000 in the next),
  and its lifted code had its addresses in it: every run lifted everything again. The lifter now writes each of the
  image's addresses in a machine's program as moved by the module's `pic_delta`, and a switch on an address (a
  resume point, a jump table) on the address less it; the machine sets the delta when it loads a module lifted at
  another address and subtracts it from what it looks up in the module's tables. A lift is kept by the image's
  code and constants and the places of its segments (`web/side.mjs` `imageKeyParts`), not by its addresses, its
  data (which the process writes: the same library's whole image differed between a part's lift and the whole's)
  or its ELF and program headers (the machine writes the image's address into them). A library the linker maps
  twice (in two of its namespaces) gets a module for each copy. The modules are 12 % larger (linker64: 21.3 MB
  against 19.0 MB). A run with the lifts kept lifts nothing and shows the login screen 40 s after the start,
  against 40 to 50 minutes when it lifts them.
- **IPv6**: Android's Java sockets are IPv6 sockets (an IPv4 address as `::ffff:a.b.c.d`); without IPv6 in the
  kernel every connection failed with `EAFNOSUPPORT`.
- **Input**: the hosts write the input ring's events 96 bytes apart, and the runtime read them 88 apart (the
  event's size): a tap's first event arrived, keys and text did not.
- **The service refuses some addresses**: the app's service is behind a CDN that answers the build machine
  (a cloud sandbox) with 403; the oracle's machine gets 200. `SW_NET_SOCKS=<host>:<port>` sends the machine's TCP
  through a SOCKS5 proxy (`ssh -R <port>` from a machine the service answers).
- **Signed in, as one device**: the service lets an account have a few devices at once and knows each by an id
  the app makes once (its device's name and the clock's milliseconds) and keeps in its data. A run that starts
  from the same disk each time presents the same id, but the app makes a new one when the service activates it,
  and with the disk's writes kept only in memory the next run was a new device again. `SW_DISK_KEEP=<file>` keeps
  the disk's writes in a file from run to run (`rt/microvm-x64/virtio.c` hands each write to the host). The
  account's data (the owner's `/data` export) goes on the disk at `/data/user/0/<package>` with `debugfs`.
- **The date**: the machine's CMOS clock starts at 2005-01-01 for runs that repeat; the app named its device
  with that year, and the step after the service's authorisation did not go on. `SW_DATE=<seconds since 1970>`
  starts the clock at another date; `tools/android/run-machine.sh` gives it the host's.
- **Room on the disk**: the app keeps what it downloads in a SQLite database; a disk sized to its files failed
  with `SQLITE_FULL`. `tools/android/mkdisk.sh` leaves 512 MiB free (`DISK_FREE`).
- **CA certificates**: the oracle's trace never opened `/system/etc/security/cacerts`, so the disk had none, and a
  host the app checks the usual way failed with "Trust anchor for certification path not found"; they are in
  `files.txt` now.
- **Memory while lifting**: Node holds about 5.5 GB while the machine runs, and clang about 3 GB for each
  256 KB piece of a library; lifting a large library during a run with 6 jobs went past the sandbox's 15 GB
  and was killed. Runs lift with 3 jobs, and a large library met late is lifted on its own first.

- **Video, decoded by the host**: Android's MediaCodec, MediaCodecList and AudioTrack reach the media server
  through binder. The launcher registers natives of its own for them (`android/launcher/media.c`), which call
  `pisco.android.Media`. That offers AVC, HEVC and AAC decoders. A video decoder's access units go to the host
  (port calls 6 to 10, `rt/android-x64/host.c`); Node runs one ffmpeg per decoder (`web/video-node.mjs`) and writes
  RGBA frames at the screen's size into a ring of 8 in the runtime's memory. The compositor draws the frame for
  the time the app rendered under the windows (`Media.drawVideo`). Audio is a clock only, not sound yet. A stub
  `libmedia_jni.so` satisfies the classes' `loadLibrary`.
- **What the player needed besides the codec**:
  - A surface. A SurfaceView gets its surface from its window's, and here no window has one. Without it the
    player made its own (EGL and a SurfaceTexture) and skipped every frame. `libEGL` opens binder, so the launcher
    answers the few EGL14 and GLES20 calls with placeholder objects. The compositor gives each SurfaceView a
    SurfaceTexture's surface and calls its holder's callbacks. It removes the SurfaceView's own pre-draw listener,
    which would destroy that surface because the window has none. `Surface.nativeForceScopedDisconnect` is a
    no-op, because the buffer queue asks the HIDL IPC state for its caller and that opens `/dev/hwbinder`.
  - The hole. A SurfaceView clears its area as it draws only once its surface has drawn (`mDrawFinished`). That
    is set, so the video shows through the window.
  - Buffers usable again. MediaCodec marks a buffer it handed back inaccessible (`ByteBuffer.setAccessible`). The
    real native gives a new buffer each time; ours are kept, so they are made accessible again.
  - Pages written once. The host writes a frame into the app's direct buffer. A page of it never written is the
    kernel's read-only zero page, which `machine_user_write` cannot write, so the buffer's pages are written once
    when it is made.
  - Rings kept. A decoder's ring is not freed when the codec is released: ffmpeg's last frames arrive at Node's
    main thread after the release, and writing them into freed memory broke a task's `jmp_buf` (a trap in
    `__wasm_setjmp_test`).

- **Why so few frames** (`media: in 10 s` in the log, from `pisco.android.Media`): ffmpeg keeps up, and a
  composition takes 5 to 60 ms (sometimes about 500). The player takes back outputs covering about 5 s of video
  in a window of about 15 s, while its audio clock moves with the wall clock, so nearly every frame is late and
  dropped (about 150 dropped to 2 rendered). The input stays at about real time (15 s of stream in such a window),
  and its loader then falls behind the live playlist (`BehindLiveWindowException`), so the player starts again.
  Giving the player one frame in three and audio in buffers of 8 frames changed neither number: the bound is not
  the work per buffer. Our reading: the TS demuxing and the player run as Java in the C++ switch interpreter on
  one CPU (see above), and the loader takes most of it. With compiled code (below) the player keeps up.

- **ART's compiled code on the machine.** Natively, a boot image and the app's odex start the app's first frame in
  433 ms. On the machine, with them, the player keeps up with a live channel: measured over 10 minutes of a
  1080p HEVC channel, per 10 s window about 325 frames rendered and none dropped, the video clock 10.9 s
  ahead and the audio played as much, no `BehindLiveWindowException`, no restart (in the interpreter: 2 rendered,
  150 dropped, a restart every few minutes). What it took (`tools/android/build.sh` with `COMPILED=1` puts the
  files on the disk):
  - The image's own boot image (`boot*.art`, `.oat`, `.vdex` in `/system/framework/x86_64`, as the system image
    ships it) and the app's `oat/x86_64/base.odex` on the disk. VM options `-Xnoimage-dex2oat -Xnorelocate`
    instead of `-Xint -Ximage:/nonexistent.art`: the boot image stays at the address it was compiled for.
  - nterp off. ART runs uncompiled methods with nterp, its interpreter in assembly, when the CPU has what it needs;
    lifted, it is slower than the C++ interpreter. Three functions of libart that choose it return 0 (`31 c0 c3`,
    `tools/android/nterp-off.sh`).
  - Oat files found. An oat file maps segments with no file bytes at offset 0, like its ELF header's; the machine
    took the image's base from the last such segment (`ask_host` in rt/microvm-x64/run.c), and so did not find
    boot.oat's code.
  - 32-bit addressing. Compiled code addresses heap objects with 32-bit registers (`movl 8(%esi), ...`, the
    prefix 67h); the lifter used the 64-bit register. Fixed, with a case in fixtures/sse41.
  - Every method's start told to the lifter. A method met that no lift held made the whole oat lifted again:
    boot.oat 701 times in one run. `tools/android/oat-starts.sh` lists each oat file's compiled methods with
    oatdump and writes their starts where web/lift.mjs keeps the starts a run found, so one lift holds them all.
    Catch blocks too: the runtime enters one at a native pc inside its method when an exception is caught, and
    oatdump lists them among the stack maps (boot-framework.oat: 17,471 methods, 3,753 catch blocks; the
    three mid-method starts the first run met were catch blocks). Measured: boot.oat (7,106 starts, 3.6 MB of
    code) lifted in 379 s, boot-framework.oat (7.8 MB) in 935 s, boot-core-libart in 74 s.
  - Only the methods that run. Lifted whole, boot-framework.oat was a module of 252 MB and the odex one of 130 MB;
    with the libraries, the run's Node grew past 7 GB and was killed. web/lift.mjs now lifts an oat file a part at
    a time, from each method met (0.3 s each), and keeps the offsets met (`code-<hash>.met`); the next run lifts
    those together as one module when it first meets the file. The app's first start met 3,921 methods, and about
    6,800 by the time a channel played; each part costs Node about 0.25 MB.
  - A smaller odex. Compiled with `speed`, the app's odex is 39 MB (76,321 methods). Compiled with
    `speed-profile` from a profile of ExoPlayer, the app's own package and okhttp (10,940 methods named,
    8,460 compiled), it is 6 MB (`tools/android/app-odex.sh`).
  - Null checks. Compiled code checks a reference for null by reading through it; the fault (at 0x8) is made a
    NullPointerException by ART's SIGSEGV handler, which first reads the method with `process_vm_readv`. The
    kernel lacked `CONFIG_CROSS_MEMORY_ATTACH`, so the handler passed the fault on and the app died; now set in
    recipes/android/kernel.config. Seen 3 times in 20 minutes, each handled.
  - Where it is still slow: the screen. The player renders about 32 frames a second, but only 4 to 6 a second
    reached the screen: the guest's codec gives an output for each input at once, the player feeds input seconds
    ahead of its clock, and ffmpeg decoded at input time into a ring of 8 frames, so the frame wanted was gone.
    The ring now keeps a frame until the player's clock has passed it, and ffmpeg's output is not read while the
    ring is full: 310 to 324 new frames drawn in each 10 s.

- **Sound.** The AAC decoder sends each frame to the host too (`adec_*` in rt/android-x64/host.c). Node runs an
  ffmpeg for it (web/video-node.mjs): ffmpeg reads AAC from a pipe only as ADTS, so each raw frame gets a 7-byte
  ADTS header made from the stream's AudioSpecificConfig. The 16-bit PCM comes back through a ring the guest's
  codec reads into its output buffers, timed from the first input at the stream's rate. What the player writes to
  an AudioTrack goes to the host's sound output (`sound`, port call 16): 48 kHz stereo float frames in a ring laid
  out as rt/mixer.c's, which the page's AudioWorklet plays; Node writes it to `SW_AUDIO_WAV`. What it took:
  - The guest's buffers. The host writes the PCM into a direct buffer that is not page-aligned; a page of it
    never written is the kernel's read-only zero page. `machine_user_write` faulted a missing page in with a read,
    which maps exactly that page, so every read of PCM failed once the ring held a full buffer's worth. It now
    faults the page in with a write.
  - No Java call inside `GetPrimitiveArrayCritical` (the track's format is asked for first), and the frames'
    address taken as unsigned in Node (past 2 GB it arrived negative).
  In the page the same rings are filled by WebCodecs on the page's main thread (web/browser/media.js): checked
  in headless Chrome with a 2 s H.264 clip and an AAC tone (58 of 60 frames in the ring with their picture, the
  PCM 2.04 s long at the tone's level). Headless Chrome on Linux has no HEVC decoder (VideoDecoder says so for
  `hvc1`); Chrome on macOS uses the system's.
  Measured (the same live channel): 1,728 KB of PCM a 10 s window (44.1 kHz stereo is 1,723), the track
  and the video each 11.0 s ahead per 10 s, 329 new frames drawn; the WAV's mean level -18 dB, peaks -6 dB.

- **Only the code that runs, for the page.** Up to a playing channel the process loads 188 modules lifted whole,
  1,016 MB of wasm. A training run (`PISCO_PROFILE=1`, `SW_PROFILE`) notes each function as it first runs, by its
  offset in its image (24,349 functions); `tools/android/page-lift.mjs` lifts each image again with only those
  (`LIFT_ONLY`), into a recipe's `lifted` folder: 166 modules, 344 MB. A run may use only those
  (`PISCO_LIFTED=<folder>`, as the page does); `PISCO_LIFTED_LEARN=<file>` notes what they lack and goes on, so
  one run finds all the gaps. First 517 gaps, nearly all a library mapped twice (two linker namespaces) that the
  loader keyed by its image alone; then 12; then none: the app reached a playing channel for 8 minutes with the
  trimmed modules alone, its first frame 8 s after start.
- **The page, so far.** The image boots in headless Chrome from the exported tree, signs in through the network
  of the computer serving the page, and plays a live channel's sound. What it took:
  - The disk read by ranges. The guest reads its 1.18 GB disk 64 KB at a time (`rt/microvm-x64/virtio.c`), but
    tools/serve.mjs answered each read of a file on an image's drive with the whole file: about 3 s a read, and
    the machine looked stuck after "android: up". It now answers a Range. An image served as the spec's tree
    (`pisco open`, tools/web-export.mjs) has its files by sha256, which the page fetched whole to check them; a
    file over 64 MiB now has `pieces` in drive.json (each MiB's sha256), and the page reads it a piece at a time
    and checks each piece (docs/spec/image.md).
  - The screen. The page took every machine's app for one that prints (its serial console) and hid the canvas;
    an Android app (`base/android-x64`) draws (web/image.mjs's settings, `pisco run`'s note).
  - The network. The guest's frames go into the same user-mode stack as in Node, on the page's thread, and its
    TCP connections and lookups through the server the page came from: a WebSocket a connection
    ([player.md](player.md#the-network)), in tools/serve.mjs and `pisco serve`, on 127.0.0.1 only. A machine
    with a network starts its clock today (`SW_DATE`): at 2005, certificates were not yet valid.
  - The code the page's run takes. Each page run met code no training run had and stopped there (the page cannot
    lift): failure paths with no network, the core library reached through virtual calls (InetAddress.toString,
    building a message), catch blocks, and a library's callback called through a pointer. Training runs made to
    look like the page's (no network; H.264 only, as headless Chrome decodes) found some (127, then 22), never
    all. `tools/android/page-lift.mjs` now lifts more than what ran: the catch blocks of every method that ran
    (`code-<hash>.catches`, from oatdump), an oat file of at most 25,000 methods whole (all of them: boot.oat,
    okhttp, boot-framework.oat's 21,220, the app's), and a library of at most 8 MB of code whole, with every
    function its unwind table lists (`.eh_frame_hdr`: the lifter, following the code, does not find a function
    only reached through a pointer). Lifting only what ran (344 MB) was enough for Node's runs but not for the
    page's: each step toward the whole (catch blocks, then the core library's oat files, the small libraries,
    their unwind tables, the framework, the large libraries) moved the page's stop further, until a run had none.
    WHOLE_MAX and WHOLE_NATIVE trade size for that. 166 modules, 1,442 MB (lifted whole, the process maps 48 MB
    of x86 code).
  - A gap ended in a wasm out-of-bounds trap: the notes on it asked the host for the images of the stack's
    values, nesting inside the failed lookup. The notes now only look.
  Measured (from the exported tree, the network through a relay): "android: up" about 5 s after the image
  loads, the app's first frame 14.1 s after it starts, signed in, a channel's AAC sound decoded by WebCodecs and
  played from 60 s (1,728 KB of PCM every 10 s, the player's clock at real time), 130 s with no gap. No picture:
  the channel is HEVC, which headless Chrome on Linux does not decode (Chrome on macOS and Windows uses the
  system's decoder). V8's profiler cannot stop the page's workers while they run wasm or wait (`CPU_PROFILE` in
  tools/run-chrome.mjs gets no profile back).
  With everything whole and the disk with the app's data emptied: the login screen at 44 s, its username field
  tapped (`TAPS` in tools/run-chrome.mjs) and typed into; 200 s with no gap.
  A stream chosen from the app's menu (`PRESS` Escape, its Back, then `TAPS`): an H.264 stream's picture from
  WebCodecs, 333 frames rendered every 10 s and 0 dropped, with its sound.

## Limits

- Lifted whole, the code is about 15 times its x86 size (linker64's 1.3 MB of code is an 18 MB module): the app's
  process maps 48 MB of code. The page's modules, nearly all lifted whole, are 1,442 MB.
- Every run is a fresh device unless `SW_DISK_KEEP` keeps the disk's writes.
- The first run lifts the 321 libraries the process meets: about 45 minutes of lifting on an 8-core machine, and
  the login screen 40 to 50 minutes after the start. They are kept (`PISCO_LIFT_CACHE`); the next runs lift
  nothing and show it in 40 s.

## Progress

| # | Milestone | State |
|---|---|---|
| AR0 | the spike ([research/android-runtime.md](research/android-runtime.md)) | done |
| AR1 | the native oracle: the app's login screen, typed into, its login request answered, in one process on Android's own ART and framework with no Android system under it (`android/`) | done |
| AR2 | ART on the machine: fixtures/android-hello printed by `dalvikvm` on the lifted Linux, its second thread's line too, and exit 0 | done |
| AR3 | the app's login screen on the machine, in Node, against the oracle's: the same but for the text cursor's 20 pixels (it blinks). Typed into, its login request answered by the service: the same pixels as the oracle's answer | done |
| AR4 | the login screen in the page, typed into; only the code that runs lifted | done for the screen: the login screen in the page from the exported tree (the disk with the app's data emptied), its username field tapped and typed into. Only what runs (344 MB) was enough in Node, not in the page, whose runs take paths no training run took: the modules are nearly all whole, 1,442 MB |
| AR5 | signed in: the network in the page, the screen after the login | on the machine in Node: signed in, the screens after the login. In the page: signed in through the relay of the computer serving it, a channel chosen and its sound playing (its list not seen: the app goes back to what it played last) |
| AR6 | its media plays: MediaCodec on WebCodecs, AudioTrack | on the machine in Node, with ART's compiled code: a live HEVC 1080p channel decoded by the host and drawn under the app's window, about 31 new frames a second on the screen, its AAC sound decoded by the host and played in step, the player's clock at real time with none dropped, 10 minutes without a restart. The page: a live H.264 stream, chosen from the app's menu (Back, then taps), its picture decoded by WebCodecs and drawn under the app's windows, about 33 new frames a second with none dropped, and its sound; HEVC streams play only their sound in a browser with no HEVC decoder (headless Chrome on Linux), the picture where WebCodecs decodes HEVC (Chrome on macOS and Windows: not checked yet) |
