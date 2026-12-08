<!-- SPDX-License-Identifier: GPL-2.0-or-later -->

# android/: an Android runtime without an Android system

One Linux process runs ART (the image's own `libart`), the image's framework jars and native libraries, and one
app. There is no zygote, no system_server, no binder driver, no SurfaceFlinger, no SELinux and no GPU. The system
services the app talks to are Java objects in the same process. Status: research; it runs natively on a Linux
x86-64 machine inside the Android 13 x86_64 system image's root (chroot). Nothing here is used by `crates/`, `rt/`
or `web/` yet.

## The pieces

| File | What it does |
|---|---|
| `launcher/launcher.c` | `pisco-android`, an NDK executable. Drops root, makes an `android::AndroidRuntime`, creates the VM through libnativehelper (`-Xusejit:false` unless told otherwise), runs `AndroidRuntime::startReg` (the framework's JNI), replaces the natives that would reach binder or SurfaceFlinger, registers `pisco.android.Host`, calls the Java main. |
| `launcher/pisco_host.h` | Everything the host provides, in plain C: screen size, `present` (RGBA pixels), `poll` (touch, key, text), an optional event fd, log, time. |
| `launcher/host_native.c` | `libpisco_host.so`, the backend for this machine: frames to `frames/NNNNN.png` and `latest.png`, input read from the file `input` as it grows. |
| `java/pisco/android/Main.java` | Fonts, software rendering, `RuntimeInit.commonInit`, the services, then the framework's own `ActivityThread.main()`. |
| `Fake.java` | A service is a `java.lang.reflect.Proxy` of its AIDL interface attached to a `Binder`, so `IFoo.Stub.asInterface` returns it. Unimplemented methods return defaults and are logged once. |
| `Services.java` | Sets `ServiceManager.sServiceManager` to ours before anything else runs; the list of services. |
| `Activities.java` | The activity manager: answers `attachApplication` with `bindApplication`, starts activities with the client transactions system_server would send (launch, resume, pause, stop, destroy). |
| `Packages.java` | The package manager: the APK parsed by the framework's `PackageParser`, its real signing certificate included. |
| `Windows.java` | The window manager and the compositor: windows get frames from the framework's `WindowLayout`, no surface; each window's tree is drawn in software into a Bitmap on every pre-draw pass, then the windows are composed and presented. |
| `Input.java`, `Kcm.java`, `Ime.java` | Host input into `ViewRootImpl.dispatchInputEvent`; the virtual keyboard's key map from the image's `Virtual.kcm`; text committed through the focused editor's `InputConnection`. |
| `Screen.java`, `SettingsProvider.java`, `Impls.java` | The display and configuration; `Settings.*` values; small services (power, app ops, users, storage, ...). |
| `build.sh` | Builds the launcher, the host library, `pisco.jar` and the test APK into `out/android/`. Compiles against the image's own framework, converted to class files by dex2jar. |
| `root-overlay.sh` | Everything added to or changed in the image's root, from the pristine image: see its header. |
| `props.txt`, `mkprops.py` | The properties added to the image's build.prop values, and the writer of `/dev/__properties__`. |
| `run.sh` | Runs the launcher in the root with an app process's environment; `run.sh --tool PROGRAM` runs one of the image's programs (`oatdump`, `dex2oat64`, `sh`) with the same environment. |
| `in-root.sh` | The chroot itself, for `run.sh` and anything else: mounts the root's `/proc`, runs the program in a PID namespace of its own and caps its process numbers. |
| `dnsproxyd.py` | A host-side stand-in for netd's DNS proxy (`/dev/socket/dnsproxyd`), answering bionic's `getaddrinfo` protocol with the host's resolver. |
| `oracle.sh`, `pngpixel.py` | The native oracle: runs the test app or an app, drives it by the input file (the test app's session is built in; an app's is a script given), keeps the frames. |
| `test-app/` | The test APK: an Activity with a text, a field and a button. `SignApk.java` signs it (v1 to v3) with apksig. |

## Running the oracle

Needs the image root at `~/android-x86_64/root` (the `x86_64-33_r02` SDK image unpacked, APEXes extracted,
`/linkerconfig` generated), the NDK r25c in `~/tools/ndk`, a JDK, sudo, and the logd stand-in listening on
`ROOT/dev/socket/logdw` (else log lines are dropped).

```sh
sh android/build.sh
sudo sh android/root-overlay.sh ~/android-x86_64/root out/android/test-app.apk /path/to/app.apk
sh android/oracle.sh test                                       # frames in out/android/oracle/
sh android/oracle.sh /data/app/<package>/base.apk session.txt   # an app, driven by a script (oracle.sh's header)
```

By hand: `sh android/run.sh /data/app/<package>/base.apk [ACTIVITY]`, then append lines to
`ROOT/data/pisco/host/input` (`tap X Y`, `touch down|move|up X Y`, `key CODE`, `key down|up CODE`, `text ...`) and
look at `ROOT/data/pisco/host/latest.png`. `PISCO_RUN_MS` ends the run, `PISCO_VERBOSE=1` logs every service call,
`PISCO_SCREEN=WxH@DPI` sets the screen. VM options go first: `run.sh -Xint /data/app/...`.

DNS needs `sudo python3 -I android/dnsproxyd.py ROOT/dev/socket/dnsproxyd LOG` running (`oracle.sh` starts it).

### Never a bare `sudo chroot ROOT`

Enter the root only through `in-root.sh` (`run.sh` does). In a root without `/proc`, bionic's linker aborts before
`main` ("unable to stat /proc/self/exe"). The abort's handler starts `crash_dump64`, which aborts the same way and
starts another, each waiting for the next. Seen on an 8 GB machine, 6 December 2026, from
`sudo chroot ROOT /system/bin/env -i ... oatdump` after a restart had dropped a `/proc` mounted by hand: 4,500
processes about 20 s after the command and 33,000 at the next count, all memory gone, three times in one day.
Killing the processes did not end it; the ones started meanwhile went on.

`in-root.sh` mounts `/proc` itself in a mount namespace of its own, so a restart loses nothing and nothing stays
mounted. The program runs in a PID namespace: when it ends, the kernel kills whatever it left. The namespace's
process numbers are capped (`PISCO_ROOT_PIDS`, default 2048; needs Linux 6.14), and everything in it is stopped
when the machine has less than `PISCO_ROOT_MIN_FREE_MB` left (default 1024; 0 turns it off). Checked with the chain started on
purpose under a cap of 350: 153 `crash_dump64` after 80 ms, then the cap, then the chain ended by itself (a failed
fork ends the last one, and each one before it in turn) and no process was left.
