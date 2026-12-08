---
title: an Android runtime, a spike
---
Can PISCO run one Android app (a third-party app, the owner's; not named here) with no kernel and no system image
under it? A spike measured the four things such a runtime stands on ([docs/research/android-runtime.md](https://github.com/Yhozen/pisco/blob/f97c12f24e3d/docs/research/android-runtime.md)).

- **The app's native libraries**: the lifter reads its x86-64 builds, 99.0 to 100 % of their instructions.
- **Its Dalvik bytecode**: a throwaway translator turns it into C and wasm; a test program prints what the JVM
  prints, and all 78,113 of the app's methods translate.
- **Its own code on Android's framework**, under Robolectric on a desktop JVM, reaches its login screen.
- **Not built**: a runtime. The rungs are proposed.
