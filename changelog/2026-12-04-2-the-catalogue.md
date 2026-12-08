---
title: the catalogue, for a person, with what each image holds
---
The catalogue (`index.json`) now says what a person needs to know about each app, and what its image gives out.

- **What each official image holds**: every part (busybox, bash, perl, doomgeneric, Freedoom, musl, ...), its licence
  and the exact source it is built from, written once in `parts.toml` and checked against the build scripts. The
  images carry the same as OCI annotations (`org.opencontainers.image.licenses`, `.source`). An app without them is
  not published.
- **A listing beside each recipe** (`listing.toml`, for all 18 apps): what it is, who made it, its controls, where
  its saves go and where a person gets its file. Daggerfall, the PS5 demo and Stockfish, which run with no recipe
  yet, are listed as such.
- **Measured per release**: when the images are published, each is run and timed, what a page fetches is counted
  (Doom: 31.3 MB, 11.4 MB compressed), and a poster and a short recording are made of the apps we build.
- **A new home**: `https://pisco.rccpr.tech/catalogue/`, for the next release. The one on GitHub Pages stays as it
  is for `pisco` 0.2.x.
- Its format is specified, with a JSON Schema: `docs/spec/catalogue.md`.
