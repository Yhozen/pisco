# Merging a pull request

A pull request passes one of two gates before it is merged. Which one is worked out from the files it changes. After the
merge, `main` runs every step again. The job to look for is `tests`: it is green when the gate passed.

- **Fast**: for what reaches little: a recipe, a Windows library with a step of its own, a change to tests alone, text.
  One runner, only the steps every gate runs and those that cover the changed files.
- **Full**: for everything else: every default step of `tests/run.sh`, in four parts side by side.

Every gate runs <!-- always -->`guard`, `steps`, `gates`, `build`, `layout`, `gen`, `spec`, `changelog` and `folded`<!-- /always -->, and `reuse lint`.

The rules are one file, [tests/gates.json](../tests/gates.json), read from the top: the first rule that names a file
decides. A file no rule names is full, and one full file makes the pull request full. So does a pull request whose files
need more than 12 steps. In `tests/run.sh` a change to comments alone counts as text. The rules are taken from `main`,
not from the pull request, and a change to them is full.

```sh
node tools/gate.mjs origin/main HEAD          # the gate of this branch, why, and its steps
node tools/gate.mjs --files rt/windows/ini.c  # the gate of a file
```

## Before the merge

1. **`tests` is green on the pull request's last commit**, and so is every other check that ran. Its log says the gate and
   the commit of `main` it ran against.
2. **The run is recent**: not older than 24 hours. It need not run again because something else was merged.
3. **Full only: run it again when `main` has since changed a full file that the pull request changes too.** Nobody has
   tested the two together. This says whether it has (`<tested>` is the commit of `main` in the log):
   ```sh
   git fetch origin; node tools/gate.mjs --again <tested> <the pull request's last commit>
   ```
4. **`main` is not red.** While it is, only the revert or the repair is merged.
5. **`cloud/` also needs the owner's approval**, for each pull request: a merge deploys the site. The log says so.
6. A pull request that changes `.github/` is read before it is trusted: GitHub runs a pull request's own copy of the
   workflows, so its `tests` is only as good as that copy. `node tools/gate.mjs`, run on `main`, says `full` for it.

A pull request of its own for each change keeps the reach small: a recipe with a fix in `rt/` is full.

## After the merge

`.github/workflows/main.yml` runs the four parts on `main`. A run is never cancelled. GitHub keeps one waiting, so merges
that come while one runs share the next run; the runs it took over end as cancelled.

## When main is red

The same workflow looks for the merge that broke it (`tools/recover.mjs`):

1. The failed steps run once more on the same commit. One that passes now is **flaky**: run the failed jobs again.
2. They run on the last commit whose run was green. One that fails there too was **not broken by a merge**, but by
   something outside: the runner, a download, a date.
3. For the others it halves the merges between the two, and runs only the failed step on each.
4. It reverts the merge it found (`git revert -m 1`) on the red commit, and runs the step there.
5. It pushes that revert as a branch `revert/<number>-<commit>`, opens a pull request for it, starts `tests` on it, and
   says on the pull request it came from which step fails, with the end of its log.

Nothing merges by itself, and nothing is pushed to `main`. Whoever merges looks at the revert and merges it when its
`tests` is green. The change lands again as a new pull request with its repair.

What it does not find is left to a person, and the run says so: a part that ended outside its steps, a revert that does
not apply, more than four failed steps (it looks for the first four). By hand, for steps and commits of your choice; it
only says what it would do unless `dry_run` is off:

```sh
gh workflow run main.yml -f steps="waits slots" [-f red=<commit>] [-f good=<commit>] [-f dry_run=false]
```

If the repository does not let workflows open pull requests (Settings, Actions, General), the branch is pushed all the
same, and the comment has the line that opens its pull request.

## The rules

What tests/gates.json says (`node tools/gate.mjs --table`; `tests/run.sh gates` checks that the two are the same).

<!-- gates -->
| Files | Gate | Steps besides those every gate runs |
|---|---|---|
| `tests/gates.json`, `tests/gates.mjs`, `tools/gate.mjs`, `tools/recover.mjs`, `.github/**` | full | all: the rules, and the workflows |
| `cloud/**`, `lefthook.yml` | full, and the owner's approval | all: the site: a merge deploys it |
| `rt/windows/ioport.c` | fast | `unreal64`, `ioport`, `filewaits`: completion ports |
| `rt/windows/ini.c` | fast | `win32sdl`, `unreal64`: .ini files |
| `rt/windows/version.c` | fast | `win32api`, `win64api`: version resources |
| `rt/windows/station.c` | fast | `win32api`, `unreal64`: window stations |
| `rt/windows/user32_more.c` | fast | `pointer`, `smallcalls`: small functions of user32 |
| `rt/windows/registry.c` | fast | `win64api`, `unreal64`, `registrykept`, `registrykeptgfx`: the registry |
| `rt/windows/ws2_32.c` | fast | `win32api`, `win64api`, `unreal64`, `loopback`, `streams`: sockets |
| `rt/windows/services.c` | fast | `apcs`: the service control manager |
| `rt/windows/dsound.c` | fast | `winaudio`, `dsound3d`: DirectSound |
| `rt/windows-x64/wasapi.c` | fast | `wasapi`: WASAPI |
| `rt/windows-x64/network.c`, `rt/windows-x64/security.c`, `rt/windows-x64/winhttp.c` | fast | `win64api`, `unreal64`: a PC without a network, security descriptors |
| `rt/windows-x64/galaxy64.c`, `rt/windows-x64/geforce.c`, `rt/windows-x64/tobii.c`, `rt/windows-x64/xess.c` | fast | `win64libs`: libraries that answer for what is not there |
| `rt/windows-x64/steam.c` | fast | `steam64`: Steam's 64-bit library |
| `rt/windows-x86/steam.c` | fast | `steam`: Steam's 32-bit library |
| `rt/windows-x86/galaxy.c` | fast | `win32api`: GOG Galaxy's 32-bit library |
| `rt/windows-x86/rawinput.c` | fast | `win32sdl`, `rawinput`: raw input for 32-bit programs |
| `rt/windows-x86/rpcrt4.c` | fast | `win32sdl`: UUIDs |
| `rt/**`, `bases/**` | full | all: the runtime: every app links it |
| `crates/**`, `Cargo.toml`, `Cargo.lock` | full | all: the lifter, pisco, the shader translators |
| `web/**` | full | all: the GPU back end, the page, Node's host |
| `tests/run.sh`, `tests/step.sh`, `tests/steps.sh` | full | all: the list of steps, and what runs them |
| `fixtures/hello/**`, `fixtures/threads/**`, `fixtures/cxx/**`, `fixtures/dll/**`, `fixtures/msvc/**`, `fixtures/bench/**`, `fixtures/bench-native/**`, `fixtures/perf32/**`, `fixtures/a64bench/**`, `recipes/hello32/**`, `recipes/hello64/**`, `recipes/linux-hello/**` | full | all: programs many steps use |
| `tests/guard.mjs`, `tests/layout.sh`, `tests/gen.sh`, `tests/spec.sh`, `tests/catalogue.mjs`, `tests/folded.mjs` | fast | a step every gate runs |
| `tools/gen-host-spec.mjs` | fast | it writes docs/spec/host.md, which `spec` compares with the sources |
| `tests/dotnet.sh`, `tests/dotnet-glsl.c`, `tests/wgsl-chrome.mjs`, `fixtures/dotnet-hello/**` | fast | `dotnet`: a .NET Framework program; CI installs the .NET SDK for it |
| `tests/pagebuild.mjs`, `tests/pagebuild-builder.mjs` | fast | `pagebuild` |
| `tests/store.sh`, `tests/files.mjs`, `tests/registry.mjs`, `tests/open-saves.mjs` | fast | `store` |
| `tests/steam.sh` | fast | `steam` |
| `fixtures/steam/**` | fast | `steam`, `steam64` |
| `tests/steam64.sh`, `fixtures/steam64/**` | fast | `steam64` |
| `tests/bigapp.sh` | fast | `bigapp` |
| `tests/bigapp.mjs` | fast | `bigapp`, `bigfile` |
| `tests/big-file.sh`, `tests/big-file.mjs` | fast | `bigfile` |
| `fixtures/bigread/**` | fast | `bigapp`, `bigfile`, `pagereads` |
| `tests/serve-cache.mjs` | fast | `servecache` |
| `tests/page-reads.sh`, `tests/page-reads.mjs`, `tests/page-ahead.mjs` | fast | `pagereads` |
| `tools/debug-run.mjs`, `tests/debug-run.mjs` | fast | `debugrun`, `debugsend`, `debugkit`, `debugpage`: what is read of a debug run |
| `tools/debug.mjs`, `tools/debug/**`, `tests/debug-send.mjs`, `tests/debug-addresses.json` | fast | `debugsend`, `debugkit`, `debugpage`: a debug run on its way: the launcher, the sender, the collector; a kit is made of them, and the page's server keeps runs as the collector does |
| `tests/debug-kit.mjs` | fast | `debugkit`: a test for another computer: its steps, its kit |
| `tests/debug-page.mjs` | fast | `debugpage`: a debug run of a game in a page |
| `tests/page-stops.sh`, `tests/page-stops.mjs`, `tests/stops.mjs` | fast | `stops` |
| `tests/regress.sh`, `fixtures/switch/**` | fast | `node` |
| `fixtures/loops/**` | fast | `loops` |
| `fixtures/order/**` | fast | `order` |
| `fixtures/calls/**` | fast | `calls` |
| `fixtures/memgrow/**` | fast | `memgrow` |
| `fixtures/x87/**`, `fixtures/mmx/**`, `fixtures/crt32/**`, `fixtures/switch32/**` | fast | `win32` |
| `fixtures/crt64/**` | fast | `win64` |
| `fixtures/win32api/**` | fast | `win32api` |
| `fixtures/win32sdl/**` | fast | `win32sdl` |
| `fixtures/desktop32/**`, `tests/gfx/desktop32-pad.sh` | fast | `desktop32` |
| `fixtures/pointer/**`, `tests/pointer.sh` | fast | `pointer` |
| `fixtures/win64api/**` | fast | `win64api` |
| `fixtures/unreal64/**` | fast | `unreal64` |
| `fixtures/win64libs/**` | fast | `win64libs` |
| `tests/vfs/**` | fast | `vfs` |
| `fixtures/seh32/**` | fast | `seh32`, `seh32dll` |
| `fixtures/ucrt/**`, `fixtures/zone/**` | fast | `ucrt` |
| `fixtures/wasapi/**`, `tests/audio/wasapi.sh` | fast | `wasapi` |
| `fixtures/xaudio2/**`, `tests/audio/xaudio2.sh` | fast | `xaudio2` |
| `tests/audio/winaudio.sh` | fast | `winaudio` |
| `tests/audio/after-return.sh` | fast | `soundreturn` |
| `fixtures/winaudio/**` | fast | `winaudio`, `soundreturn` |
| `fixtures/dsound3d/**`, `tests/audio/dsound3d.sh` | fast | `dsound3d` |
| `tests/audio/tones.py` | fast | `winaudio`, `dsound3d` |
| `tests/audio/ring.mjs` | fast | `ring` |
| `tests/rawinput.sh` | fast | `rawinput` |
| `fixtures/rawinput/**` | fast | `rawinput`, `steer` |
| `fixtures/smallcalls/**`, `tests/smallcalls.sh` | fast | `smallcalls` |
| `fixtures/codepages/**`, `tests/codepages.sh` | fast | `codepages` |
| `tests/steer.sh` | fast | `steer` |
| `tests/chrome-ends.sh` | fast | `chromeends` |
| `fixtures/clockthreads/**`, `tests/clockthreads.sh`, `tests/clock-threads.mjs` | fast | `clockthreads` |
| `fixtures/threads-end/**`, `tests/threads-end.sh` | fast | `threadsend` |
| `fixtures/waits/**`, `tests/waits.sh` | fast | `waits` |
| `tests/widths.sh` | fast | `apcs`, `slots`, `loopback`, `streams`, `regions` |
| `fixtures/slots/**` | fast | `slots` |
| `fixtures/apcs/**` | fast | `apcs` |
| `fixtures/loopback/**` | fast | `loopback` |
| `fixtures/streams/**` | fast | `streams` |
| `fixtures/regions/**` | fast | `regions` |
| `fixtures/ioport/**`, `tests/ioport.sh` | fast | `ioport` |
| `fixtures/polls/**`, `tests/polls.sh` | fast | `polls` |
| `tests/dos.sh` | fast | `dos` |
| `tests/atari2600.sh` | fast | `atari2600` |
| `tests/atari800xl.sh` | fast | `atari800xl` |
| `fixtures/linux-hello/**`, `fixtures/linux-proc/**`, `fixtures/linux-files/**`, `tests/memories.cjs` | fast | `linux` |
| `fixtures/avx/**`, `fixtures/sse41/**`, `tests/avx.sh` | fast | `avx` |
| `tests/gfx/d3d9-ffp.sh`, `tests/gfx/d3d9-ffp.c` | fast | `ffp` |
| `tests/gfx/d3d9-sm.sh`, `tests/gfx/d3d9-sm.c` | fast | `sm` |
| `tests/gfx/gl-ffp.sh`, `tests/gfx/gl-ffp.c` | fast | `glffp` |
| `tests/gfx/gl-arb.sh`, `tests/gfx/gl-arb.c` | fast | `glarb` |
| `fixtures/opengl/**`, `tests/gfx/opengl.sh` | fast | `opengl` |
| `fixtures/opengl64/**`, `tests/gfx/opengl64.sh` | fast | `opengl64` |
| `tests/gfx/gl-glsl64.sh`, `tests/gfx/gl-glsl64.c` | fast | `glglsl64` |
| `fixtures/sdl64/**`, `tests/sdl64.sh` | fast | `sdl64` |
| `fixtures/longjmp64/**`, `tests/longjmp64.sh` | fast | `longjmp64` |
| `fixtures/dxbc/**`, `tests/dxbcdiff.sh`, `tests/dxbccompare.mjs` | fast | `dxbcdiff` |
| `tests/gdi/**` | fast | `gdi` |
| `tests/d3dreflect.c` | fast | `d3dreflect` |
| `tests/spirv.mjs`, `tests/spirv-known.txt` | fast | `spirv` |
| `tests/spirv-inline.mjs` | fast | `spirvinline` |
| `tests/copied.mjs` | fast | `copied` |
| `tests/shadow.mjs` | fast | `shadow` |
| `tests/sent.mjs` | fast | `sent` |
| `tests/explicit.mjs` | fast | `explicit` |
| `tests/pipelines.mjs` | fast | `pipelines` |
| `tests/explicit-draws.mjs` | fast | `explicitdraws` |
| `tests/bad-group.mjs` | fast | `badgroup` |
| `tests/view-formats.mjs` | fast | `viewformats` |
| `tests/uploads.mjs` | fast | `uploads` |
| `tests/uavclear.mjs` | fast | `uavclear` |
| `tests/viewplaces.mjs` | fast | `viewplaces` |
| `tests/gfx/d3d11-many.sh` | fast | `d3d11many` |
| `tests/gfx/d3d11-pools.sh` | fast | `d3d11pools` |
| `tests/gfx/gpu-replay.sh`, `tests/replay.mjs` | fast | `gpureplay` |
| `tests/drawcost/**` | fast | `drawcost` |
| `tests/gfx/d3d11-cbs.sh` | fast | `d3d11cbs` |
| `fixtures/d3d11-many/**` | fast | `d3d11many`, `d3d11pools`, `gpureplay`, `drawcost`, `d3d11cbs` |
| `fixtures/d3d11-formats/**`, `tests/gfx/d3d11-formats.sh` | fast | `d3d11formats` |
| `fixtures/longest-frame/**`, `tests/longest-frame.sh` | fast | `longestframe` |
| `fixtures/pool-first/**`, `tests/pool-first.sh` | fast | `poolfirst` |
| `fixtures/one-processor/**`, `tests/one-processor.sh` | fast | `oneprocessor` |
| `tests/gfx/d3d9-interval.sh`, `tests/busy-reader.mjs` | fast | `vsync9` |
| `tests/gfx/d3d9-window.sh` | fast | `window9` |
| `tests/gfx/picture.sh` | fast | `picture` |
| `tests/gfx/d3d9-pixels.sh` | fast | `d3d9pixels` |
| `fixtures/d3d9/**` | fast | `vsync9`, `window9`, `picture`, `d3d9pixels` |
| `fixtures/ddraw/**`, `tests/gfx/ddraw.sh` | fast | `ddraw` |
| `fixtures/d3d11-draws/**`, `tests/gfx/d3d11-draws.sh` | fast | `d3d11draws`, `d3d11drawsgfx` |
| `tests/gfx/d3d11-pipes.sh` | fast | `d3d11pipes`, `d3d11pipesgfx` |
| `fixtures/d3d11-pipes/**` | fast | `stops`, `d3d11pipes`, `d3d11pipesgfx` |
| `fixtures/d3d11-queries/**`, `tests/gfx/d3d11-queries.sh` | fast | `d3d11queries`, `d3d11queriesgfx` |
| `fixtures/device-lost/**`, `tests/gfx/device-lost.sh`, `tests/gfx/device-lost-native.mjs` | fast | `devicelostgfx` |
| `fixtures/d3d11-times/**`, `tests/gfx/d3d11-times.sh` | fast | `d3d11times`, `d3d11timesgfx` |
| `fixtures/d3d11-typed/**`, `tests/gfx/d3d11-typed.sh` | fast | `d3d11typed`, `d3d11typedgfx` |
| `fixtures/d3d11-numbers/**`, `tests/gfx/d3d11-numbers.sh` | fast | `d3d11numbers`, `d3d11numbersgfx` |
| `fixtures/d3d11-points/**`, `tests/gfx/d3d11-points.sh` | fast | `d3d11points`, `d3d11pointsgfx` |
| `fixtures/d3d11-layers/**`, `tests/gfx/d3d11-layers.sh` | fast | `d3d11layers`, `d3d11layersgfx` |
| `tests/gfx/d3d11-geometry.sh` | fast | `d3d11geometry`, `d3d11geometrygfx` |
| `fixtures/d3d11-geometry/**` | fast | `pipelines`, `d3d11geometry`, `d3d11geometrygfx` |
| `fixtures/d3d11-writes/**`, `tests/gfx/d3d11-writes.sh` | fast | `d3d11writes`, `d3d11writesgfx` |
| `fixtures/d3d11-targetless/**`, `tests/gfx/d3d11-targetless.sh` | fast | `d3d11targetless`, `d3d11targetlessgfx` |
| `fixtures/d3d11-alike/**`, `tests/gfx/d3d11-alike.sh` | fast | `d3d11alike`, `d3d11alikegfx` |
| `fixtures/d3d11-copies/**`, `tests/gfx/d3d11-copies.sh` | fast | `d3d11copies`, `d3d11copiesgfx` |
| `fixtures/d3d12/**`, `tests/gfx/d3d12.sh` | fast | `d3d12`, `d3d12gfx` |
| `fixtures/d3d11-early/**`, `tests/gfx/d3d11-early.sh` | fast | `d3d11early`, `d3d11earlygfx` |
| `fixtures/d3d11-views/**`, `tests/gfx/d3d11-views.sh` | fast | `d3d11views`, `d3d11viewsgfx` |
| `tests/gfx/floatscan.sh`, `tests/gfx/floatscan.html`, `tests/gfx/floatscan.txt` | fast | `floatscangfx` |
| `tests/gfx/uploads.sh`, `tests/gfx/uploads.html`, `tests/gfx/uploads.txt` | fast | `uploadsgfx` |
| `fixtures/vulkan/**`, `tests/gfx/vulkan.sh` | fast | `vulkan` |
| `fixtures/below-root/**`, `tests/below-root.sh` | fast | `belowroot` |
| `fixtures/file-waits/**`, `tests/file-waits.sh`, `tests/file-waits.mjs`, `tests/slow-reads.mjs` | fast | `filewaits` |
| `fixtures/user-folders/**`, `tests/user-folders.sh`, `tests/failed-store.mjs` | fast | `userfolders`, `userfoldersgfx` |
| `fixtures/registry-kept/**`, `tests/registry-kept.sh` | fast | `registrykept`, `registrykeptgfx` |
| `tests/gfx/bioshock.sh`, `tests/gfx/crimsonland.sh`, `tests/gfx/desire.sh`, `tests/gfx/desireplay.sh`, `tests/gfx/doom.sh`, `tests/gfx/doominput.sh`, `tests/gfx/doominput-chrome.mjs`, `tests/gfx/doomtouch-chrome.mjs`, `tests/gfx/mohaa.sh`, `tests/gfx/mohaa-chrome.sh`, `tests/gfx/montezuma800xl.sh`, `tests/gfx/nd.sh`, `tests/gfx/ndplay.sh`, `tests/gfx/pbr.sh`, `tests/gfx/prey.sh`, `tests/gfx/rottr.sh`, `tests/gfx/sottr.sh`, `tests/gfx/st.sh`, `tests/gfx/strife.sh`, `tests/gfx/tag.sh`, `tests/gfx/tagplay.sh`, `tests/gfx/vvvvvv.sh`, `tests/gfx/xcl.sh`, `tests/galaxy.sh`, `tests/vc2010.sh`, `tests/dxbcgame.sh`, `tests/audio/fmodex.sh`, `tests/audio/fmodex-compare.py` | fast | steps that need a game or another's file: no runner has them, so neither gate runs them |
| `recipes/daggerfall/**`, `recipes/fastfetch/**` | fast | `store`: recipes the store's step uses |
| `recipes/**` | fast | a recipe: `gen` and `spec` read every one |
| `docs/**`, `changelog/**`, `README.md`, `AGENTS.md`, `CLAUDE.md`, `THIRD_PARTY.md`, `LICENSING.md` | fast | text |
| anything else | full | all |
<!-- /gates -->
