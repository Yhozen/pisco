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

## Limits

- Lifted whole, the code is about 15 times its x86 size (linker64's 1.3 MB of code is an 18 MB module): the app's
  process maps 48 MB of code. The page needs only what runs, which is not done yet.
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
| AR4 | the login screen in the page, typed into; only the code that runs lifted | |
| AR5 | signed in: the network in the page, the screen after the login | |
| AR6 | its media plays: MediaCodec on WebCodecs, AudioTrack | |
