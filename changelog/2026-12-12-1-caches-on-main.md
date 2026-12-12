---
title: The CI caches are saved on main only
---
GitHub keeps 10 GiB of caches for the repository, and a cache saved by a pull request or a tag is read by nothing
else. `publish.yml`, `release.yml`, `launcher.yml`, `clang-wasm.yml` and `proofs.yml` saved theirs from every pull
request: 17.3 GiB on 2026-12-11, 10.2 of it `publish.yml`'s toolchains, so GitHub was dropping entries, `main`'s among
them.

- **Now** they restore `main`'s and save only on `main`. `publish.yml` and `release.yml` never run on `main`, so the
  new `caches.yml` makes their toolchains there: on a push that changes what one holds, and every Monday.
- **`release.yml` and `launcher.yml`** kept llvm-mingw alone under `tests.yml`'s key (`toolchain-<hash>`); one saved
  first would have left `tests.yml` restoring the wrong set. Theirs is `toolchain-mingw-<hash>` now.
- **`tests.yml`'s npm cache** is gone: it held 12 KB (`out/npm-cache` is filled only with `COMPILER=yowasp`).
- **`tests.yml` fails** when a workflow uses `actions/cache@` again (it saves from any ref).
