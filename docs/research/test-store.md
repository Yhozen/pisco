---
date: 2026-12-12
measured:
  pisco: 5b8f7153  # main; the spike's branch changed only its own workflow
  runner: GitHub's ubuntu-latest (ubuntu-26.04, image 20261129.15.1), 4 CPUs, kernel 7.0.0-1020-azure
  strace: 6.19 (Ubuntu's package)
  fsatrace: https://github.com/jacereda/fsatrace 4d4a967293eed5bd2a0298c5be6858e3f7fccb28
  runs: 48975298848, 48977113112, 48985472936, 48990823488 (GitHub Actions, branch spike/trace-steps, not merged)
status: research; decides whether tests/run.sh keeps a step's result by what the step read
---

# A test step kept by what it read

Every pull request runs the 35 default steps of `tests/run.sh`, one after another: about 11 minutes of a 12-minute
run, whatever the change. The proof store (`tools/proofs/cache.py`) showed the way for CBMC: an answer is kept by
what CBMC would read. This page asks whether the same works for every step, with the inputs recorded by tracing the
step rather than declared by hand (as [Rattle](https://arxiv.org/abs/2007.12737) does), and whether the same record
says which steps can run at the same time.

Each default step was run alone on a GitHub runner: once untraced on a fresh tree, once untraced again (warm, the
baseline), then twice traced. Two tracers: `strace -f --seccomp-bpf` (the reference; needs ptrace) and `fsatrace`
(an `LD_PRELOAD` library; needs nothing, so it would also work in sandboxes with no `strace` and no root). The
scratch scripts are not in the repository; the traces are the runs' artifacts.

## Short answer

- **It works, and it pays.** Replayed over the last 50 merges into `main`, the traced read sets would have skipped
  33% of the step time as they are, and 56% once `tests/run.sh` is keyed by each step's own part of it. A step read
  the same files on both traced runs, in all 35 steps.
- **One file is the problem: `tests/run.sh`.** It is the only file 30 or more steps read, and 25 of the 50 merges
  changed it. Keyed as one file, every such merge runs every step. Keyed by the step's `case` line, the functions it
  calls and the shared code at the top (comments free), 5 of 50 merges run everything.
- **Steps do not write each other's files.** Apart from folders made with `mkdir -p` and cargo's own `target/`, no
  two steps write the same file. Four steps read what `build` made; `gen` also reads what other steps lifted.
  So steps can run 3 at a time after `build`.
- **`strace` costs 16%, fsatrace 1%**, against the same machine untraced. Most of `strace`'s cost is one step,
  `gen` (23 to 62 s: about 2,500 `awk` processes); without it, 10%. Without `--seccomp-bpf`, `strace` cost 242%.
- **fsatrace as published misses a kind of open.** It hooks `open`, `openat`, `fopen` and their 64-bit forms, not
  the fortified forms a program built with `_FORTIFY_SOURCE` calls (`__open_2`, `__openat_2`, ...). It missed one
  file in 35 steps (`fixtures/avx/expected.txt`, read by `diff`). With those four hooks added (50 lines of C) it
  missed none, at 1%. It still records only what succeeded, and no listing: not the folders a step listed, nor
  the paths it looked for and did not find. A key needs both (a new file in a listed folder, a missing file that
  appears), and only `strace` gives them today.
- **Keeping a run by the bytes of its `app.wasm` is not worth it.** In the lifting steps the
  time is clang compiling the lifted C, not the run: `node` 89 s of clang against 1 s of node, `win32` 108 against
  0.7, `atari2600` 283 against 0.2 (process seconds, summed over processes running at once).

## 1. What each step reads

Pass A under `strace`. Repo: files of the repository read (or stat'ed). Dirs: folders of the repository listed.
Missing: paths of the repository looked for and not found. Made: paths under `out/`, `target/` and the fixtures'
build folders. Tools: files under `~/tools`. Times are the warm untraced pass and pass A, in seconds.

| step | untraced | strace | fsatrace | repo | dirs | missing | made read | made written |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| build | 1 | 3 | 1 | 83 | 5 | 89 | 426 | 261 |
| layout | 0 | 1 | 0 | 436 | 93 | 0 | 2 | 2 |
| gen | 23 | 62 | 26 | 199 | 25 | 40 | 1983 | 4334 |
| pagebuild | 71 | 82 | 83 | 319 | 69 | 92 | 898 | 2713 |
| spec | 3 | 5 | 3 | 569 | 82 | 53 | 292 | 124 |
| store | 41 | 62 | 41 | 412 | 110 | 63 | 748 | 1419 |
| relay | 0 | 0 | 1 | 10 | 0 | 2 | 2 | 2 |
| node | 37 | 40 | 47 | 69 | 7 | 68 | 329 | 1042 |
| bench | 9 | 9 | 11 | 67 | 4 | 68 | 69 | 210 |
| loops | 17 | 19 | 22 | 113 | 5 | 75 | 168 | 438 |
| insn | 74 | 76 | 81 | 15 | 0 | 76 | 16 | 144 |
| insn32 | 107 | 109 | 119 | 17 | 1 | 74 | 24 | 282 |
| insnseq | 27 | 27 | 32 | 15 | 1 | 72 | 50 | 682 |
| cost | 17 | 17 | 21 | 12 | 2 | 14 | 23 | 405 |
| rv64insn | 0 | 0 | 0 | 2 | 0 | 0 | 0 | 1 |
| a64insn | 0 | 0 | 0 | 2 | 0 | 0 | 0 | 1 |
| win32 | 47 | 51 | 59 | 85 | 3 | 60 | 382 | 1091 |
| win64 | 7 | 8 | 9 | 68 | 4 | 68 | 68 | 210 |
| ucrt | 8 | 8 | 10 | 70 | 4 | 68 | 68 | 214 |
| wasapi | 11 | 12 | 13 | 73 | 4 | 68 | 76 | 223 |
| rawinput | 8 | 9 | 10 | 78 | 4 | 71 | 71 | 218 |
| clockthreads | 8 | 9 | 10 | 77 | 4 | 71 | 71 | 218 |
| dos | 3 | 4 | 4 | 47 | 3 | 56 | 85 | 325 |
| atari2600 | 70 | 69 | 85 | 38 | 2 | 49 | 77 | 122 |
| atari800xl | 15 | 15 | 19 | 38 | 2 | 50 | 59 | 95 |
| linux | 3 | 4 | 4 | 205 | 26 | 87 | 174 | 367 |
| microvm | 2 | 2 | 2 | 35 | 2 | 47 | 43 | 160 |
| avx | 4 | 6 | 6 | 33 | 2 | 49 | 74 | 355 |
| ffp | 1 | 2 | 1 | 5 | 0 | 49 | 449 | 898 |
| glffp | 1 | 2 | 1 | 5 | 0 | 49 | 331 | 662 |
| sm | 0 | 1 | 0 | 5 | 0 | 59 | 14 | 27 |
| gdi | 1 | 1 | 1 | 7 | 0 | 95 | 3 | 5 |
| d3dreflect | 0 | 0 | 0 | 3 | 0 | 5 | 2 | 4 |
| changelog | 0 | 2 | 0 | 143 | 1 | 1 | 1 | 2 |
| folded | 0 | 0 | 0 | 1612 | 0 | 0 | 1 | 2 |
| **total** | **619** | **717** | **723** | | | | | |

The `strace` and fsatrace columns come from two jobs on two runners; each is compared with its own untraced pass
(619 s and 719 s): 16% and 1%.

**Read twice, the same.** Passes A and B read the same files and listed the same folders, in all 35 steps.

**What steps read outside the repository** is a short list, and each item has a version that can go in a key:

| what | where | steps | in a key as |
|---|---|---:|---|
| the system's programs and libraries | `/usr`, `/etc` | 35 | the runner's image (`ImageOS`, `ImageVersion`), or `uname` and the distribution elsewhere |
| Node | `/opt/hostedtoolcache` | 24 | `node --version` |
| Rust | `~/.rustup`, `~/.cargo/registry` | 6 | `rustc -V`; the crates are `Cargo.lock` |
| the toolchains of `tools/setup-toolchain.sh` | `~/tools` | 25 | `packaging/toolchain.lock` |
| the CPU | `/proc/cpuinfo` | 6 (`avx`, `insn`, `insnseq`, `pagebuild`, `spec`, `store`) | left out on purpose; the nightly runs the instruction steps fresh |
| git's answers | `.git` | 8 (`build`, `gen`, `pagebuild`, `spec`, `store`, `linux`, `changelog`, `folded`) | see below |

**`.git`**: 8 steps ask git something: `git rev-parse` (`pagebuild`, `spec`, `store`), `git show <commit>:<file>`
(`gen`), `git log -- <file>` (`changelog`), and cargo itself, which lists a package's files from git's index
(`build`, `linux`). The files under `.git` change with every commit, so keyed by those files these steps would run
every time. Keyed by the question and its answer (the tracked files, a file's text at a named commit) they are kept
like any other.
`folded` reads the commits `docs/folded.md` names and `changelog` the commit that added each entry; those
answers do not change from one merge to the next.

## 2. The last 50 merges, replayed

For each merge into `main` (first parent; from #226 to #278), the steps a change would have run: those that read a
changed file, list a folder that gained a file, or looked for a path that now exists; then the steps that read
what those wrote. Step times are the untraced ones (619 s for all 35).

| keyed | step time | less | merges that run every step |
|---|---:|---:|---:|
| `tests/run.sh` as one file; `.git` by its files | 346 of 516 min | 33% | 25 |
| the same, with the steps that read what a run step wrote | 373 | 28% | 25 |
| comment-only changes to `tests/run.sh` free | 323 | 37% | 10 |
| and `.git` by git's answers | 252 | 51% | 10 |
| and `tests/run.sh` by each step's own part | 225 | 56% | 5 |

The 5 merges left changed shared code at the top of `tests/run.sh`.

## 3. What steps share

- **Written by two steps**: no file. Shared are folders (`out/`, `out/apis/i686`, `out/pisco-cache`, made by
  `mkdir -p`) and cargo's `target/` (each step may build `pisco`; cargo locks and keeps it fresh itself).
- **Read from another step**: `node`, `win32`, `win64` and `gen` read what `build` made (the fixtures' programs).
  `gen` also reads the `app.env` of every lifted folder it finds under `out/`: on a fresh tree, after `build`, it
  checked 8 lifted folders; after the other steps had run, 22. Its result depends on what ran before it, so its
  key must hold that listing, or it must run on a fixed set.
- **Load**: two failures were seen once each in three runs and not again: `store` under `strace` ("pisco serve:
  /launcher/assets/a.js" had no JavaScript type), and Node stopping on a trap in `pagebuild` under fsatrace. Both
  passed on the two runs after. Steps that start servers (`store`, `relay`) or Chrome (`pagebuild`, `store`)
  should run alone until measured at 3 at a time.

## 4. Inside the steps

Process seconds under `strace` (pass A of run 48977113112, without `--seccomp-bpf`, so the absolute numbers are
inflated; the shares are what matter). Seconds of processes that run at once add up.

| step | mostly |
|---|---|
| gen | `gen-imports.sh` 340 times, 2,537 `awk`, 1,022 `sed`, 916 `sort`: shell |
| pagebuild | Chrome 61 s, clang 32 s (86 runs), `pisco` 11 s |
| store | `pisco` 53 s (120 runs), clang 31 s, `tar` and `gzip` 18 s |
| node | clang 89 s (215 runs), node 1 s |
| win32 | clang 108 s (240 runs), node 0.7 s |
| atari2600 | clang 283 s (41 runs, in parallel), node 0.2 s |
| insn, insn32 | the native test programs and node, under ptrace (inflated most) |

The lifting steps spend their time compiling the lifted C. Keeping the run of an unchanged `app.wasm` would save
about a second a step. What would save time below the lifter is keeping the compile of unchanged C, which
`tools/build-app.sh`'s lift key already does across runs on one machine.

## 5. The gates of the plan

| question | go when | measured | verdict |
|---|---|---|---|
| do the tracers see the same repository files? | fsatrace misses none, else `strace` only | fsatrace as published: 1 file missed; with the fortified opens hooked: none; listings and absent paths: not recorded | `strace` only, unless fsatrace is extended |
| what does tracing cost? | under 15% | `strace` 16% (10% without `gen`), fsatrace 1% | `strace` misses by 1 point |
| the same read set twice? | yes | yes, 35 of 35 | go |
| outside the repository | a short list for the key | 5 items and git's answers | go |
| a schedule for 3 at a time | exists | yes: no shared files; `gen` and the server and Chrome steps apart | go |
| the last 50 merges | at least 30% less step time | 33% as is, 56% with `tests/run.sh` by step | go |
| inside each step | the run of an unchanged `app.wasm` worth keeping? | clang's time, not the run's | not worth it |

## What follows for `tests/kept.py`

Two gates were missed narrowly, both on the tracer. The choice:

- **`strace` in CI only.** The full record (listings, absent paths) at 16% on the steps that run: over the 50
  merges, 49% less step time instead of 56%. Machines with no `strace` run every step, as today.
- **A preload library of our own**, or fsatrace extended: the fortified opens, `opendir` and failed opens and
  stats. Then the record works in sandboxes too, at about 1%. Wrong hooks would keep a step that should have run,
  so it would be checked against `strace` on every default step, as here.

Either way:

- Key `tests/run.sh` by the step's part of it (its `case` line, the functions it reaches, the shared code at the
  top), not as one file.
- Record git's questions and answers, not the files under `.git`.
- `gen` keeps the listing of `out/*/app.env` in its key, or runs on the fixtures' folders only.
- A step that reads what `build` made is kept only when `build` left the same files (a stamp beside them).
- `store`, `relay` and `pagebuild` run alone until measured otherwise.
