---
title: Android, the native oracle
---
One Android process on the system image's own ART and framework, with no Android system under it: no zygote, no
system_server, no binder driver, no SurfaceFlinger. It runs natively, in a chroot of Android 13's x86-64 image, and
is what the lifted runtime will be compared with ([android/README.md](https://github.com/Yhozen/pisco/blob/main/android/README.md)).

- **A launcher of our own** (NDK) creates the VM, registers the framework's JNI and replaces the natives that would
  reach binder or SurfaceFlinger.
- **The system services are Java objects in the process**: proxies of their AIDL interfaces. Windows are drawn in
  software by Skia and presented through one small host interface.
- **A third-party app** (the owner's; not named here) reaches its login screen in about 2 s, takes typed text, and
  its login request is answered.
