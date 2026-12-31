---
date: 2026-12-03
measured:
  pisco: the v0.2.0 release's archives (https://github.com/Yhozen/pisco/releases/tag/v0.2.0, SHA256SUMS), main at 8fdc29a
  homebrew: 7.0.19, on Linux x86-64; homebrew-core as of 2026-12-03 (node 26.14.0, node@24 24.23.0, innoextract 1.9, cabextract 1.12, python@3.15 3.15.2)
  host: Amazon Linux 2023 x86-64, 4 cores, glibc 2.34
  bash: 3.2.57, built from GNU's source (macOS's /bin/bash is 3.2.57)
  python: 3.9.25 (macOS's /usr/bin/python3 is 3.9)
status: research; a formula (packaging/homebrew/pisco.rb), tried on Linux x86-64 only, not published
---

# Homebrew: does a formula make "runs anywhere" hold on the user's machine?

`pisco` 0.2.0 needs things from the machine that nothing checks or installs today: Node for `pisco run`; bash,
Python 3, curl and tar for a build; innoextract or cabextract for some recipes; git for git sources
([images.md](../images.md#installing-pisco)). This page asks whether a Homebrew formula takes that off the user:
which of them it declares, what is left, and what it costs to keep up. A formula was written over the release's
archives and tried for real on this Linux machine. macOS was not available.

Since then (v0.3.0) `pisco` reads Inno Setup and cabinet installers itself and no longer runs innoextract or
cabextract (no `INNOEXTRACT` or `CABEXTRACT` in `crates/pisco`). A formula for v0.3.0 or later drops the two
`depends_on`, the two variables in `bin/pisco`, and the test's two `pisco toolchain` lines. Python goes too: no
build runs it. The formula is for v0.6.0 now, without them; what follows is about v0.2.0's. v0.5.0's was tried on 2026-12-29: on a Mac
(Apple silicon, Homebrew's Node 26.15.1), its steps were done by hand, not with `brew install`: the four archives have
the sums it names, and from the arm64 one the script it writes runs `pisco` with the kit in `libexec`, with only
`/usr/bin` and `/bin` on the PATH, and each check of its test passes. v0.6.0's four archives have
the sums it names (2026-12-31), and on Linux x86-64 the same was done by hand with that archive, and passes. On a Mac it was not tried.

## Short answer

- **On macOS, yes: everything but wasi-sdk is declared or already there.** `depends_on "node"`, `"innoextract"`
  and `"cabextract"` bring the three that are missing on a new Mac. Python 3 and bash are macOS's own, and both
  are enough: the same build with bash 3.2.57 and Python 3.9 gives the same image, to the byte. curl, tar and git
  come with macOS and the Command Line Tools, which Homebrew needs anyway.
- **wasi-sdk stays as it is.** Homebrew has no wasi-sdk. Its `llvm` + `lld` + `wasi-libc` + `wasi-runtimes` could
  compile for `wasm32-wasip1-threads`, but at another clang (23.1.7 against wasi-sdk 34's 23.1.0). The clang
  version is in every compile key and in the config, so the images would not be the ones a checkout or CI makes.
  `pisco` keeps fetching wasi-sdk 34 by URL and sha256. That is allowed in a tap, not in homebrew-core.
- **Use `node`, not `node@24`.** Homebrew's `node` is 26 today and it only moves forward. `node@24` is keg-only
  and Homebrew has already set its dates: deprecated 2027-10-30, disabled 2028-10-30 (Node 24's end of life is
  2028-04-30). Pinning it means moving the formula to the next `node@` by hand. Node 26 ran Narbacular Drop's
  whole menu-to-level session.
- **A tap, not homebrew-core.** homebrew-core wants software built from source, 75 stars (225 for a submission by
  the owner) and a repository at least 30 days old; `Yhozen/pisco` has 4 stars and was made on 2026-11-24. A tap
  (`Yhozen/homebrew-pisco`) can install the release's archives as they are.
- **Nothing in `pisco` had to change.** The formula puts the kit in `libexec`; `pisco` finds it around itself, and
  `pisco --version` already says where (`files <Cellar>/pisco/0.2.0/libexec (a kit)`).
- **On Linux it works too, but it is heavy.** The same formula pulled 657 MB of dependencies on this machine,
  plus 674 MB of Homebrew's own glibc and gcc, because this machine's glibc (2.34) is older than the 2.39 Homebrew
  wants. On Linux, `install.sh` plus a check in `pisco` is the better default; Homebrew is one more way.

## The formula

[`packaging/homebrew/pisco.rb`](../../packaging/homebrew/pisco.rb). One `url` and `sha256` per OS and CPU (the four
archives of the release), and:

- **The kit goes whole into `libexec`.** The program is `libexec/bin/pisco`; `kit.rs` resolves its own path and
  takes the folder two levels up as its kit when `kit.json` is there and its version is the program's. Homebrew
  left the kit byte for byte as the archive has it, except `LICENSE`, which it moved to the keg's root (Homebrew
  does this with every formula; `pisco` does not read it).
- **`bin/pisco` is a short script, not a link.** It runs `libexec/bin/pisco` with Homebrew's `node` first on the
  PATH, and with `INNOEXTRACT` and `CABEXTRACT` set to Homebrew's, unless the user set them. Both matter:
  - `pisco` runs `node` from the PATH. A user with an older Node first on the PATH (nvm, a system package) would
    get that one. Tried with a fake `node` first on the PATH: the script ran Homebrew's; the program alone ran the
    fake.
  - For an extractor, `pisco` takes the lock's archive before the PATH
    ([toolchain.rs](../../crates/pisco/src/toolchain.rs)). On x86-64 Linux it would fetch the publisher's
    innoextract, and Homebrew's would sit unused.
- **python3** is `uses_from_macos "python"`: macOS's on a Mac, Homebrew's `python@3.15` on Linux (Homebrew's
  `node` needs it there anyway).
- **The test** checks `pisco --version` (the version, and the kit in `libexec`), `pisco base base/windows-x86:1`
  (the kit's bases are read), that `pisco toolchain` names Homebrew's innoextract and cabextract, and that the
  `node` it depends on is 24 or later. It needs no network.

## Who provides each requirement

| Requirement | For | Under Homebrew, macOS | Under Homebrew, Linux |
|---|---|---|---|
| Node 24 or later | `pisco run`, `[warmup]` builds | `depends_on "node"` (26.14.0 today), first on `pisco`'s PATH | same |
| Python 3 | every build of pisco 0.2.0 and earlier (`tools/recipe-gen.py`; after that `pisco gen`, and none is needed: drop `uses_from_macos "python"` at the next version) | macOS's `/usr/bin/python3` (3.9, with the Command Line Tools Homebrew needs) | `python@3.15`, through `uses_from_macos` |
| bash | every build of pisco 0.2.0 and earlier (`tools/gen-imports.sh`, `tools/stdcall-sizes.sh`; after that `pisco gen`) | macOS's `/bin/bash` 3.2: the scripts start with `#!/bin/bash`, so a Homebrew bash would not be used | the system's `/bin/bash` |
| curl, tar | fetching inputs, the toolchain, images | macOS's | the system's (Homebrew needs curl itself) |
| xz | unpacking the publisher's innoextract (`.tar.xz`) | not needed: macOS's tar reads xz, and the formula's innoextract is used | not needed: the formula's innoextract is used |
| git | a recipe from a git source | the Command Line Tools' (Homebrew needs them) | the system's (Homebrew needs git itself) |
| innoextract | a recipe's `innosetup` step (Narbacular Drop, Tag) | `depends_on "innoextract"` | same (instead of the publisher's binary) |
| cabextract | a recipe's `cab` step (Tag) | `depends_on "cabextract"` | same |
| wasi-sdk 34 | every build | `pisco` fetches it into `~/.pisco/toolchain` (192 MB download, 633 MB unpacked) | same |
| Google Chrome | `pisco run --chrome` | not declared (a cask; a formula cannot depend on one) | not declared |

## What was run (Linux x86-64)

A local tap (`brew tap-new --no-git yhozen/pisco`, the formula copied into it), and a shell with only Homebrew's
`bin`, `/usr/bin` and `/bin` on the PATH (`env -i`), so that this machine's own Node was not used:

| Step | Result |
|---|---|
| `brew install yhozen/pisco/pisco` | 47 s, 42 bottles poured, then the archive (662 files, 12 MB) |
| `brew audit --strict --online yhozen/pisco/pisco`, `brew style` | no problems (after putting the stanzas in Homebrew's order and dropping a redundant `version`) |
| `brew test yhozen/pisco/pisco` | passes |
| `pisco --version` | `pisco 0.2.0`, `files /home/linuxbrew/.linuxbrew/Cellar/pisco/0.2.0/libexec (a kit)` |
| `pisco install hello64 && pisco run hello64` | pulled from ghcr.io in 0.9 s; 7 of 7 checks pass in Node 26.14.0 |
| `pisco install narbacular-drop --yes` | 4 min 28 s: the installer fetched from DigiPen and checked, extracted by Homebrew's innoextract in 1.0 s, wasi-sdk fetched, lifted, compiled (250 s), linked. The config records `innoextract 1.9` |
| `pisco run narbacular-drop --session recipes/narbacular-drop/sessions/menu-to-level.json` | in Node 26.14.0: 38 steps, 6256 frames, every checkpoint reached, in 5.9 s (`SW_CLOCK=16667`) |
| the same build with `tools/*.sh` run by bash 3.2.57 and `python3` being 3.9.25 | the same manifest, `sha256:9e0d019b…`, so the same image to the byte |
| `tools/recipe-gen.py` on all 18 recipes, Python 3.9.25 against 3.15.2 | the same output for every recipe |

What it cost on disk, measured in the Cellar:

| What | MB |
|---|---|
| pisco itself | 14 |
| node and what it needs (icu4c, openssl, python@3.15, …) | 412 |
| innoextract and what it needs: boost is 229 of it | 323 (icu4c shared with node) |
| cabextract | 1 |
| everything `pisco` needs, together | 657 |
| Homebrew's own glibc 2.39, gcc, binutils: only on a Linux whose glibc is older than 2.39 | 674 |

Ubuntu 24.04 has glibc 2.39 and would not get the last row; Ubuntu 22.04 (2.35), Debian 12 (2.36), RHEL 9 and
Amazon Linux 2023 (2.34) would. On macOS there is no such row; the other sizes there were not measured.

## What could not be run here

- **macOS.** Nothing above ran on a Mac: not the formula's `on_macos` archives, not Homebrew's macOS bottles,
  not macOS's `/bin/bash` and `/usr/bin/python3` themselves (an old bash and an old Python on Linux stood in), and
  not BSD `awk`, `sed`, `grep`, `sort` and `mktemp`, which the two scripts use. As far as the repository's
  workflows show, no app has been built on macOS yet (`release.yml` builds `pisco` there and runs `--version`).
  The [five-minute check](#on-a-mac-five-minutes) covers it.
- **arm64 Linux**, and a Linux with glibc 2.39 or later.
- **Node 27.** What happens when Homebrew's `node` moves to the next major was not tried (below).

## Tap or homebrew-core

| | A tap (`Yhozen/homebrew-pisco`) | homebrew-core |
|---|---|---|
| Install | `brew install yhozen/pisco/pisco` | `brew install pisco` |
| What it installs | the release's archives, as they are (this formula) | a build from source: cargo for `pisco` and the lifter, then the kit. `apis/i686` is made with llvm-mingw's import libraries, which Homebrew does not have (its `mingw-w64` is GNU's, untried), so it would have to be a checked-in file or a `resource` |
| Bottles | not needed: the archives are already per OS and CPU | Homebrew's CI makes them |
| Notability | none | 75 stars, 30 forks or 30 watchers (225, 90, 90 for the owner's own submission); a repository at least 30 days old. Today: 4 stars, 1 fork, made 2026-11-24 |
| Fetching at run time | allowed | `pisco` fetches wasi-sdk, the publishers' installers and images. The rules forbid an install step that fetches, and self-updating; fetching at run time is not named, but would be argued over in review |
| Who answers for it | the owner | Homebrew's maintainers, with their own update bot |

A tap is the only one open today, and it is the one that keeps the archives that `install.sh` and the formula
install the same files.

## Linux

The formula works on Linux, and on a Linux that already uses Homebrew it is a fair answer. As the default it is
not: a user who does not have Homebrew pays for Homebrew first, and on most of today's distributions also for
Homebrew's own glibc and gcc (674 MB here) before `pisco`'s 657 MB. `install.sh` installs 12 MB.

The better default on Linux is `install.sh` as it is, and `pisco` saying what is missing when a command needs it.
Today `install.sh` notes a missing `node` once, at install time; `pisco run` without one says
`pisco: node: No such file or directory (os error 2)`, and with an older one it fails however that Node fails.
Proposed, whatever the installer (not done here):

- `pisco run` (and a build with `[warmup]`) runs `node --version` first and stops with "Node 24 or later is
  needed, this is <v>; brew install node, or https://nodejs.org" when it is not.
- A build checks `python3` and `/bin/bash` the same way before it starts, not when it reaches them.
- `pisco toolchain` prints the version of the tool it found, not the lock's (it says `cabextract 1.11` for
  Homebrew's 1.12).
- `pisco doctor` (or `pisco toolchain` with no argument) lists all of the above in one place.

**apt and dnf, by comparison** (not tried). A `.deb` and an `.rpm` would declare `nodejs`, `python3`,
`innoextract` and `cabextract` the same way. The cost is in Node: Debian 12 and Ubuntu 24.04 ship Node 18 (from
their package lists; not checked on those systems), so the package would need NodeSource's repository first, or a
Node fetched by `pisco` (the other track), and then the package declares little that matters. Hosting means an
apt repository and a dnf repository (signing keys, metadata on every release), or GitHub release files that the
user installs by hand and that then do not update. Two formats to build in `release.yml`, two to test. For what it
gives over `install.sh` plus a check, it is the most work of the three.

## Upkeep

**Each release.** The formula's four `url` and four `sha256` change; nothing else does unless a dependency changes.
By hand that is: take the release's `SHA256SUMS`, change `v0.2.0` and the four sums, run the tap's `brew test` and
`brew audit`. In `release.yml` it would be a job after the release is published (not at the draft, since the
archives can still change then): read `SHA256SUMS`, write `Formula/pisco.rb` from `packaging/homebrew/pisco.rb`
with the new version and sums, and open a pull request on the tap. That needs a token that can write to the tap
(a fine-grained token, or a GitHub App, as a secret); `GITHUB_TOKEN` cannot write to another repository.
`brew bump-formula-pr` does not handle a formula with one `url` per OS and CPU, so a small `sed` over the file
does it. `brew livecheck` on the tap says when the formula is behind.

**When Homebrew moves Node.** `node` follows Node's newest major within days. Node 27 is due on 2027-04-22 (Node's
schedule) and
`brew upgrade` would give it to every user, unasked. Our host uses only stable APIs (`worker_threads`,
`SharedArrayBuffer`, `Atomics`, WebAssembly; no `--experimental` flag), so the risk is low, but it is not zero
and it reaches users before we see it. One CI job on Node's newest major (`actions/setup-node` with
`node-version: latest` and `tests/run.sh`) would show it first. If one breaks, the formula moves to
`depends_on "node@26"` until it is fixed (keg-only: the script already puts its `opt_bin` first on the PATH).
A change of Homebrew's `python@3` or `boost` needs nothing from us: those are found by path, not linked.

**Two installs side by side.** A user with both `install.sh`'s `pisco` and Homebrew's runs whichever is first
on the PATH. Both use the same `~/.pisco` (apps, inputs, cache, toolchain), as two versions from `install.sh`
already do.

## The other two tracks

- **A Node fetched by `pisco`.** Under Homebrew it is not needed. It is still the answer for people without
  Homebrew (most Linux servers, Windows Subsystem for Linux users who do not use it, CI images), and the only
  one that pins Node: Homebrew's Node moves under us. Worth keeping as the `install.sh` path's answer, or replacing
  with the check above if a "please install Node 24" message is enough.
- **A Bun host** (`bun build --compile`). Its point is one file with no Node at all. Under Homebrew the Node
  dependency is free on macOS, so the gain there is small. It still matters for anyone who will not install a
  runtime, and on Linux servers where 412 MB of Node through Homebrew is the cost.

So: Homebrew on macOS covers the case the owner worried about most (a new Mac has no Node, innoextract or
cabextract). The other two tracks are for the machines without Homebrew.

## On a Mac: five minutes

On Apple Silicon, from a checkout of this branch (nothing is published; the tap is local and removed at the end):

```sh
brew tap-new --no-git yhozen/pisco
cp packaging/homebrew/pisco.rb "$(brew --repo yhozen/pisco)/Formula/"
brew install yhozen/pisco/pisco          # node, innoextract, cabextract and the arm64 archive
brew test yhozen/pisco/pisco
brew audit --strict --online yhozen/pisco/pisco
cd "$(mktemp -d)"
pisco --version                          # files /opt/homebrew/Cellar/pisco/0.2.0/libexec (a kit)
pisco toolchain                          # innoextract and cabextract: /opt/homebrew/opt/...
pisco install hello64 && pisco run hello64
pisco install narbacular-drop --yes      # about 4 minutes: /bin/bash 3.2, /usr/bin/python3, BSD tools, innoextract
pisco run narbacular-drop --session <checkout>/recipes/narbacular-drop/sessions/menu-to-level.json
brew uninstall pisco && brew untap yhozen/pisco   # (~/.pisco stays: rm -rf ~/.pisco removes it)
```

The Narbacular Drop build is the step that matters: it is the first app built on macOS with macOS's own bash,
Python and BSD tools. Its manifest should be `sha256:9e0d019bfa08cccb2e41563f78c2d85827d39e27c84b7559a87bf2ff289378b2`,
the one Linux made.

## Publishing the tap (what the owner would do)

1. Create the public repository `Yhozen/homebrew-pisco` (the `homebrew-` prefix is what makes
   `brew tap yhozen/pisco` find it), with `Formula/pisco.rb` copied from `packaging/homebrew/pisco.rb`.
   `brew tap-new yhozen/pisco` makes the layout and a test workflow (`brew test-bot`) to start from.
2. Check it from a machine without the local tap: `brew install yhozen/pisco/pisco`, `pisco install hello64`.
3. Add a line to [images.md](../images.md#installing-pisco) and the README: `brew install yhozen/pisco/pisco`.
4. Either update the formula by hand at each release, or add the job above to `release.yml` with a token for the
   tap.
