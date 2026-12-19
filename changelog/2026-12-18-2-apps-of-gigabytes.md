---
title: Apps of gigabytes
---
`pisco build` makes an image of an app of 22 GB on a machine with 16 GB of memory, and the hosts start it without
reading it first.

- **The build reads each file a MiB at a time**: the tree digest, and the `app` layer's tar, written straight to its
  blob. The bytes are the same as before: the same recipes give the same digests.
- **No second copy on the disk**: a `folder` input's extraction is hard links to its files, an extraction of more
  than 2 GiB goes into the layer as it is written, and a layer made before is linked from the image it replaces, not
  written again.
- **The hosts read files when the app asks**: Node and `pisco open` read a layer of more than 1 GiB by its files'
  offsets, `pisco open` makes `drive.json` from what the build kept, and a page's worker keeps at most 256 MiB of
  files.
- `tests/run.sh bigapp`: an app of 3 GiB made on the fly, built, then read back whole and by ranges in Node and in
  Chrome.
