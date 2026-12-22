---
title: Android, video and sound on the machine (work in progress)
---
On the lifted machine, in Node, the app plays a live 1080p HEVC stream: about 31 new frames a second on the screen,
its AAC sound in step, the player's clock at real time with no frame dropped, 10 minutes without a restart
([docs/android.md](https://github.com/Yhozen/pisco/blob/7f4474159e06/docs/android.md)).

- **Decoded by the host**: MediaCodec, MediaCodecList and AudioTrack are the launcher's own natives
  (`pisco.android.Media`); the access units go to the host, ffmpeg in Node (`web/video-node.mjs`) or WebCodecs in
  the page (`web/browser/media.js`), and the frames and the PCM come back through rings. What a track plays goes to
  the host's sound output.
- **ART's compiled code**: the image's boot image and a profile-guided odex of the app
  (`tools/android/app-odex.sh`), libart without nterp (`tools/android/nterp-off.sh`), every oat method's start and
  catch block told to the lifter (`tools/android/oat-starts.sh`), oat files lifted a part at a time, 32-bit
  addressing in 64-bit code, and `CONFIG_CROSS_MEMORY_ATTACH` so a null check's fault becomes a
  NullPointerException. In the interpreter the player rendered 2 frames and dropped 150 in each 10 s.
- **`android/in-root.sh`**: the image's root is entered only through it. A bare chroot into a root without `/proc`
  started a chain of crash handlers that took all of an 8 GB machine's memory, three times in one day.
