---
title: pisco without the repository
---
`pisco` 0.2.0 installs and runs apps on a machine that has no checkout of this repository. Everything it needs comes
from GitHub and from each file's publisher. There is no server of ours.

- **Install pisco**: `curl -fsSL https://github.com/Yhozen/pisco/releases/latest/download/install.sh | sh`. That is one
  archive for Linux or macOS, x86-64 or arm64, checked by its sha256: `pisco`, the lifter and the **kit** (the
  bases, the runtimes' sources, the hosts). A build from a kit makes the same image, to the byte, as a checkout.
- **One command, three paths**: `pisco install hello32` pulls the official image (an app made only from this
  repository's sources). `pisco install narbacular-drop` asks, then fetches the game from DigiPen's own download,
  checks its sha256 and builds it on your machine. `pisco install mohaa --input installer=<your copy>` checks and
  builds from your own file. No input, and nothing made from one, is ever kept or published by us.
- **The compiler when a build first needs it**: wasi-sdk (and innoextract) fetched from their publishers by URL and
  sha256 (`packaging/toolchain.lock`); a download with a wrong byte is refused.
- **Listed sources**: `sources.toml` names third parties' recipe repositories by `@ns`, added by pull request. Listed
  is not reviewed.
- **A catalogue** of every app: what it needs, each file's sha256 and where it comes from, how far it is checked, and
  the command (`tools/catalogue.mjs`, on GitHub Pages; `pisco search` reads it).
- Nothing is published yet: the workflows ran as dry runs, and the first release is the owner's to cut.
