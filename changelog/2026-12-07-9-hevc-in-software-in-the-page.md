---
title: HEVC in software in the page
---
Where WebCodecs has no HEVC decoder (Chrome on Linux, Firefox), the page decodes an Android app's HEVC video in
software: libde265 1.0.15 built to wasm (`web/hevc/build.sh`), in a worker of its own. In headless Chrome on Linux,
the app's live 1080p HEVC stream: its picture at about 31 frames a second, 7 of about 3,200 dropped, with its sound
([web/hevc/README.md](https://github.com/Yhozen/pisco/blob/main/web/hevc/README.md)).
