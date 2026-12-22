---
title: a slim Linux for the demo
---
`recipes/linux-demo` is the image for the demo: the same kernel, a busybox with 49 applets, and sprout, a garden of
our own that grows in the terminal
([docs/linux.md](https://github.com/Yhozen/pisco/blob/7f4474159e06/docs/linux.md#the-demo-image)).

- **A third of the module**: 78.3 MB (10.3 MB in brotli), against the full image's 229.3 MB. The page goes from
  fetching to starting in 3.2 to 3.7 s, against 9.6 to 9.7 s.
- **48 MiB of RAM**: a recipe's new `run.memory`. With sprout running, Chrome's renderer holds 412 MB, against 697 MB
  for the same image at 256 MiB.
- Images that do not set `run.memory` are built byte for byte as before.
