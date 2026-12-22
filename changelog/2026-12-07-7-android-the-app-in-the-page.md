---
title: Android, the app in the page (work in progress)
---
The Android runtime's image runs in headless Chrome from the exported tree: the app's first frame 14.1 s after it
starts, signed in through a relay on the computer serving the page, and a live stream's AAC sound decoded by WebCodecs
and played in step for 130 s with no gap ([docs/android.md](https://github.com/Yhozen/pisco/blob/7f4474159e06/docs/android.md)).
No picture there: the stream is HEVC, which headless Chrome on Linux does not decode.

- **Only the code that runs**: a training run notes each function as it first runs, by its offset in its image, and
  `tools/android/page-lift.mjs` lifts each image again with only those: 344 MB instead of 1,016 MB, enough in Node
  (`PISCO_LIFTED`, `PISCO_LIFTED_LEARN` finds every gap in one run).
- **What a run cannot foresee**: the page's runs took paths no training run took. The page's modules also hold the
  catch blocks of every method that ran, small oat files whole, and libraries of up to 2 MB of code whole, with every
  function their unwind table lists: 1,062 MB.
- The disk read as the guest uses it, the video codecs the host decodes (`SW_VIDEO_CODECS`, set by the page from
  WebCodecs), and `SW_TRACE` saying which images the machine asks the page for.
