<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
# The page's software HEVC decoder

For a browser whose WebCodecs decodes no HEVC (Chrome on Linux, Firefox), the page decodes an Android app's HEVC
video in software: [libde265](https://github.com/strukturag/libde265) 1.0.15 (LGPL-3.0-or-later), with `hevc.cc`
(this repository's licence; the two combine under GPL-3.0) in front of it, built to `web/hevc/hevc.wasm` by `web/hevc/build.sh` (wasi-sdk; the release archive
checked against its sha256). `web/browser/hevc-worker.js` runs it in a worker; `web/browser/media.js` uses it only
when WebCodecs says it has no HEVC decoder.

`hevc.wasm` is built, not kept in the repository. Whoever serves it serves libde265: its source is at the URL
`build.sh` fetches, and its licence lets a page load it as a separate module (it is not linked into the page's code).

Measured: a 1080p test stream decoded to 960x540 RGBA at 18 to 22 pictures a second in Node, one thread; in headless
Chrome on Linux, an Android app's live 1080p HEVC stream drawn at about 31 frames a second, 7 of about 3,200 dropped.
Colours: BT.709, limited range (the test stream's first picture within 1.3 levels a channel of its source).
