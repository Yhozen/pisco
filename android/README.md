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
| `run.sh` | Runs the launcher in the root (sudo chroot) with an app process's environment. |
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
