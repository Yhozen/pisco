# Images: the guide to `pisco`

An app is built from a **recipe** into an **image**: a folder in the OCI image layout holding the app's files, the
runtime's files, the compiled module and a config. What a recipe, a base and an image mean, for any builder or host,
is the specification ([spec/](spec/README.md)); this page is how `pisco` does it. `pisco` (`crates/pisco`) builds, runs and inspects
images; the hosts read them through one module, [`web/image.mjs`](../web/image.mjs).

```sh
cargo build --release -p pisco -p pisco-lifter
target/release/pisco build recipes/narbacular-drop --source ~/Downloads/narbacular_drop_setup.exe   # -> out/images/narbacular-drop
target/release/pisco run out/images/narbacular-drop --session recipes/narbacular-drop/sessions/menu-to-level.json   # Node
target/release/pisco run out/images/narbacular-drop --chrome                                                    # headless Chrome
target/release/pisco open out/images/narbacular-drop                                                            # in your browser: seen and played
target/release/pisco inspect out/images/narbacular-drop [--files]
target/release/pisco census out/images/narbacular-drop      # or an app's .exe: what the base and its libraries answer for
target/release/pisco install hello32 && target/release/pisco run hello32   # by name, from the store (below)
```

The model is OCI's, with three differences:

1. **No `RUN`.** We cannot run an installer inside our own runtime. A recipe's steps run on the builder's machine,
   with a fixed vocabulary: extract the installer, place its files, set registry values.
2. **Code is layered at build time.** An app is one statically linked wasm module. A base's "libraries" are sets of
   runtime sources (with cached objects); the image carries only the linked module.
3. **App layers are never published.** The base and library layers and the recipe can be shared; the app layer
   and the module are built locally from the user's own installer, checked by its sha256. They are marked
   `org.pisco.local-only` in the manifest. Nothing of them is ever committed (`out/` is ignored).

## The format

The image's layout, media types, layer roles (`base`, `library`, `app`, `shaders`, `module`, `program`), its file
semantics, the tree digest and every field of the config are the specification's: [spec/image.md](spec/image.md),
with the config's JSON Schema in [spec/config.schema.json](spec/config.schema.json) (`tools/check-config.mjs <image>`
checks one). What is `pisco`'s own:

- **One module per program.** The lifted code, the runtime and the import tables are linked into one module
  (`app.wasm`); a Linux app's other programs are a module each (role `program`, named in the config's `programs`),
  a machine's are in the kernel's module or in side modules (`side`).
- **The CPU features are built into the module** (`rt_cpu_features`, by `pisco gen recipe`); **the registry is
  not**: the host hands the config's values to the runtime at start (`SW_REGISTRY`, one value a line:
  `<key>\t<name>\tdword|sz\t<value>`), and `rt/windows/registry.c` reads them. So a registry change leaves
  the module as it was.
- **`build`** in the config: the lift key, a hash of the lifter's sources, clang's version and levels, and the
  versions of the extractors a recipe's steps ran (`tools`).
- **The lock**: `pisco build --lock` writes `recipe.lock` (the tree digest of the app's files) for a recipe whose
  inputs are all pinned; a build that finds one stops when its files differ.

### How hosts read an image

[`web/image.mjs`](../web/image.mjs) parses the documents and the tars and stacks the file layers into a drive. A
file keeps its layer's mtime (a zip's files have theirs, every other file 0); the hosts answer the runtime's
`host_mtime` with it, and `rt/vfs.c` gives it to GetFileAttributesExW, FindFirstFile, GetFileInformationByHandle,
`_stat64` and `_fstat64` (a file with none gets the fixed time it always had).
`web/run-node.mjs <image>` reads the blobs from the folder (checking every digest, but a file layer's of more than
1 GiB: [Large apps](#large-apps)); in the browser the page
(`web/browser/main.js`, `?image=<url>`) fetches and checks the documents and the module, and the workers read the
drive from `tools/serve.mjs`, which serves an image's drive below `<image>/c/`. The runtime's file system
(`rt/vfs.c`) sees the drive under its writable overlay: the title's folder as before (`C:\title`, relative paths),
and the rest of `C:\` (`C:\WINDOWS\win.ini`). What the app writes stays where M5 put it, outside the image:
`SW_SAVES` in Node, OPFS in the browser (keyed by the image's app, so saves survive a rebuild).

Without an image, both hosts run a compiled app from a folder, `<app.wasm> <exe>`. For a program below its game's root,
as Unreal Engine's are, `SW_ROOT` names the root ([spec](spec/platforms/windows.md#the-drive); `tests/run.sh belowroot`):

```sh
SW_ROOT=<game> node web/run-node.mjs out/x/app.wasm <game>/X/Binaries/Win64/X.exe
SW_ROOT=<game> node tools/run-chrome.mjs out/x/app.wasm <game>/X/Binaries/Win64/X.exe
```

For a web server, an image is exported to plain files (`node tools/web-export.mjs <out> <image>...`,
[spec/image.md](spec/image.md#an-image-over-http)): its documents and modules below `images/<app>/<version>/`, its
drive as `drive.json`, each of its files once below `files/sha256/`, and the page below `play/<version>/`, which runs
`?app=<app>`. Any server that sends the isolation headers serves that tree; `tools/serve.mjs <port> <out>` does, and
compresses (Doom's click: 31.3 MB of files, 9.9 MB sent). The workers then answer the drive from `drive.json` and
read a file by its hash, checking it; `tests/run.sh web` runs the pulled images both ways.

The old invocation keeps working: `node web/run-node.mjs app.wasm <the app's .exe>`.

## Recipes

A recipe is `recipes/<app>/recipe.toml`, schema 1: [spec/recipe.md](spec/recipe.md) has every key. In short:

```toml
schema = 1
name = "narbacular-drop"
from = "base/windows-x86:1"                 # bases/windows-x86/1/base.toml
libraries = ["d3d9", "dinput8", "fmod3"]    # the base's libraries the app links; checked against its imports

[[input]]                                   # what the user supplies, known by its sha256
id = "installer"
file = "narbacular_drop_setup.exe"          # looked for beside the recipe unless `pisco build --input installer=<path>`
sha256 = "0966948f..."                      # (or built_by = "<script>": made here; or unpinned = "why")

[[extract]]                                 # in order: innosetup, zip, wise, installshield-setup, file or folder
kind = "innosetup"                          # first; then installshield (after wise or installshield-setup), cab, copy
input = "installer"

[run]
exe = 'C:\Program Files\Narbacular Drop\Narbacular Drop.exe'
display = "640x480"

[cpu]
features = ["fpu", "tsc", "cx8"]            # the virtual CPU; default: the base's
[dll]
"fmod.dll" = "builtin"                      # the base answers for this shipped DLL
[quirks]
heap_fill = 0xCD
[registry]
'HKLM\Software\Microsoft\Direct3D' = { DisableMMX = 1 }
[hints.pisco]                               # pisco's own: the lifted C in 16 files, clang's options for it
split = 16
opt = "-O1"
```

`pisco build <recipe> --input <id>=<path>` names an input (`--source <path>`: the one the first step reads; `--with
<ID>=<folder>` as before). `pisco recipe <recipe> --json` prints the recipe as `pisco` reads it: `tools/build-app.sh`
(`RECIPE=...`) and `pisco gen` take that, so `pisco` is the one reader of recipes.

What the steps do here:

Every step is read inside `pisco` (`crates/pisco/src/installers.rs`), without running the installer and without
an outside tool, on every machine a release is made for:

- `innosetup`: read with the [inno](https://crates.io/crates/inno) crate, as innoextract 1.9 gives it with
  `--extract`: each `{constant}` a folder of its name (`{app}` is `app`), every language and component, the
  installer's temporary files left out, the folders of its `[Dirs]` made. Every folder other than `{app}` must have
  a place in `map` (`'-'`: not placed). Two files for one path with different bytes are refused (innoextract chooses
  by their versions and times, which `pisco` does not). Tag's and Narbacular Drop's extractions are innoextract's,
  byte for byte. A GOG Galaxy installer's files are rejoined from their zlib parts, each checked by its MD5, below
  `{app}`, of one `language` ([spec/recipe.md](spec/recipe.md#gog-galaxy-installers)); its `.bin` files are named in
  the input's `[[input.beside]]`. Each file is streamed to disk: BioShock Remastered's 22 GB installer, 916 files,
  in 145 s with 18 MB of memory at most (`tests/run.sh galaxy`). The crate is carried in `crates/third_party/inno`
  with one change: a file entry keeps its condition, which tells a Galaxy installer's parts.
- `zip`: stored or deflated; `wise`, `installshield-setup` and `installshield`: read from their formats. An
  InstallShield setup program is held in memory once and its cabinets' files are written as they are inflated: the
  demo of Prey, 471 MB, with 476 MB of memory at most.
- `cab`: read with the [cab](https://crates.io/crates/cab) crate (stored, MSZIP and LZX), as `cabextract -F`
  gives the named files. Its `from` may be a zip archive (an id Tech pack, `.pk4`), read as the `zip` step reads one,
  a WiX Burn bundle (the Visual C++ redistributables since 2012) or the 2010 one's setup program: the files
  its Windows Installer packages install, by those names, read from its containers, packages and cabinets
  ([spec/recipe.md](spec/recipe.md#a-burn-bundles-files); `crates/pisco/src/msi.rs` reads the `.msi`, `condition.rs` which packages are for the PC).
- `copy`: from a folder input (`--input <id>=<folder>`, or the environment variable `<ID>`), into the app's folder
  or below it, where the lifter finds the DLLs beside the exe.
- `[warmup]`: the image is run in Node until `frames` presents (SW_EXIT_FRAMES), D3DCompile logging each source
  (SW_HLSL_CAPTURE=1) and vkCreateShaderModule each SPIR-V module (SW_SPIRV_CAPTURE=1); `tools/hlsl-prep.mjs`
  compiles the sources (dxc: DXC, or ~/tools/dxc/dxc under Wine, or on a Mac ~/tools/dxc-macos/bin/dxc) and translates them and the modules (dxil2spv,
  spirv-opt, naga): the image's `shaders` layer, in the app's folder.

## Bases and libraries

`bases/<name>/<version>/base.toml` defines what a recipe's `from` names: one base per runtime, and the only list of
the runtime's files (`pisco sources <base | recipe>` prints an app's; `tools/build-app.sh` asks it; `tests/run.sh
layout` checks that no other list exists and that every file is in a base):

| Base | Runtime | Sources | Apps (recipes) |
|---|---|---|---|
| `base/windows-x86:1` | Windows x86 | `rt/*.c`, `rt/windows/*.c`, `rt/windows-x86/*.c` | hello32, Narbacular Drop |
| `base/windows-x64:1` | Windows x64 | `rt/*.c`, `rt/windows/*.c`, `rt/gdk/*.c`, `rt/windows-x64/*.c` | hello64, SimpleTriangleDesktop, SimplePBR (folders the user built), Desire (a zip) |
| `base/xbox-series:1` | Xbox Series | `rt/*.c`, `rt/gdk/*.c`, `rt/xbox-series/*.c` | Doom (`out/doom/game`, built by tests/gfx/doom.sh) |

What a base promises its apps (`platform`, `stability`, `provides`, `[cpu]`, `[registry]`, `[files]`, each
library's `provides`) is the specification's: [spec/base.md](spec/base.md). `[impl]` is `pisco`'s: the runtime's
sources (`rt/*.c`, `rt/windows-x86/*.c` less the libraries'), their optimisation level, and each library's sources
(`[impl.libraries.d3d9] sources = ["rt/windows-x86/d3d9*.c"]`). `pisco base <base>` prints what a base promises;
`pisco base <base> --check` (in `tests/run.sh layout`) checks each `provides` against the `IMP(dll, ...)` of its
sources. `pisco build` refuses an app that imports from a library its recipe does not name, and says which ones it
needs (`pisco census <exe>`); it says so when a base is experimental.

## Installing pisco

Without a checkout, `pisco` is one archive per OS and CPU (Linux and macOS, x86-64 and arm64) in this repository's
GitHub releases, made by `.github/workflows/release.yml` on a tag `v<version>`:

```sh
curl -fsSL https://github.com/Yhozen/pisco/releases/latest/download/install.sh | sh   # or: sh packaging/install.sh [version]
export PATH="$HOME/.pisco/bin:$PATH"
pisco --version
```

`packaging/install.sh` checks the archive for this machine against the release's `SHA256SUMS`, unpacks it into
`$PISCO_HOME/kit/<version>` and links `$PISCO_HOME/bin/pisco` to its program. `PISCO_HOME` defaults to `~/.pisco`.

**On Windows** (x86-64, from the first release after 0.5.0), in PowerShell:

```powershell
irm https://github.com/Yhozen/pisco/releases/latest/download/install.ps1 | iex   # or: powershell -ExecutionPolicy Bypass -File install.ps1 [version]
```

`packaging/install.ps1` does the same there, with Windows' own `curl.exe` and `tar.exe` and no administrator:
`$PISCO_HOME\bin\pisco.cmd` starts the installed version, and PISCO Play is put in the Start menu (`pisco-play.exe`:
`pisco launcher` with no console; what it says is in `$PISCO_HOME\logs\launcher.log`). The programs are not signed, so
Windows may ask before it starts them. To remove it, remove the folder and the shortcut. This `pisco` plays apps and builds none:

- `pisco install doom`: an app we publish is pulled. The catalogue says which, and git is not needed.
- Any other is refused before anything is fetched. Install it with `pisco` in WSL, on Linux or on a Mac, then give Windows
  the folder it is in there: `pisco install \\wsl.localhost\<distribution>\home\<you>\.pisco\apps\<app>`.

Run **`pisco upgrade`** to get the latest stable release. If your copy predates this command, run the install line
above again. The command uses the copy of `install.sh` built into `pisco`. When the checksum matches the one kept at
installation, it skips the archive download. Otherwise it checks and unpacks the archive. It switches the link only
for a newer version. The previous kit, installed apps and saves stay in place. To get the new version's image of an
app, install it again with `pisco install <app>`.

The command works on the active installation made by `install.sh`, or on Windows by `install.ps1`, whose copy it has there. For Homebrew use `brew upgrade pisco`. In a
checkout, pull the changes and rebuild with Cargo.

These commands use other tools on the machine.

| To | Needs |
|---|---|
| run an app (`pisco run`) | Node 24 (`--chrome`: Google Chrome too) |
| play one in a window of its own (`pisco run --window`) | Node 24 and the native host's add-on ([native-host.md](native-host.md)), on Windows or Linux |
| see and play one (`pisco open`) | a browser with WebGPU (`pisco` serves the page itself) |
| build one (`pisco build`, `pisco install` of an app that is built here) | curl and tar. The compiler is fetched ([below](#the-toolchain)); the installers are read by `pisco`, and the import table and the recipe's CPU are made by it (`pisco gen`: no bash or Python 3 since BP1) |
| take a recipe from a git source | git |

A Homebrew formula over v0.5.0's archives, `packaging/homebrew/pisco.rb`, declares Node, the one thing `pisco`
needs that macOS has not (curl, tar and git are the system's). It is not published (no tap yet).
[research/homebrew.md](research/homebrew.md) has what it was tried on and what publishing it takes.

The experimental release runs apps with no Node at all ([the Bun host](#the-experimental-bun-host)).

### Without the repository: a user's guide

```sh
pisco search                         # every app: the catalogue (https://pisco.rccpr.tech/catalogue/; 0.2.x: https://yhozen.github.io/pisco/catalogue/)
pisco install hello32                # made only from this repository's sources: the official image is pulled
pisco install narbacular-drop        # given away by its publisher: shown, asked, fetched from DigiPen, checked, built here
pisco install mohaa --input installer=~/Downloads/mohaaspdemo.zip   # your own file: checked by its sha256, built here
pisco install daggerfall              # your own file, in your Steam library: found there, built here (pisco steam lists them)
pisco install @ns/app                # a listed source's (sources.toml), or one you named: pisco source add @ns <git url>
pisco open narbacular-drop           # in your browser (WebGPU): its picture, its sound, the keyboard and the mouse
pisco run hello32                    # in Node, in the terminal: what it prints (no screen: a game runs unseen there)
pisco list; pisco remove hello32
pisco launcher                       # PISCO Play's pages, games only, in Chrome's app mode (launcher/README.md)
```

**Run or open.** `pisco run <app>` is the Node host. It has no screen and no keyboard: a program that prints
(the hellos, fastfetch, cowsay) is all there, and an app that draws (Doom, Narbacular Drop, Tag) runs unseen, its
frames going to a null GPU. That is what the tests and scripted sessions use, and `pisco run` says so when such an
app is started from a terminal. With `--window` it is on the native host: full screen, with the keyboard, the mouse and the
sound ([native-host.md](native-host.md)). `pisco open <app> [--port <n>] [--browser <name> | --no-browser] [-- arguments]` is for a person: it
serves the player (`web/browser`, [player.md](player.md)) and the app on this machine at
`http://127.0.0.1:7472/play/<version>/?app=<app>`, as the tree of [an image over HTTP](spec/image.md#an-image-over-http).
`pisco` serves it itself: Node is not needed to see and play an app. When a `pisco serve` of the same version is
running it is used instead (for an installed app). Always that port (the page keeps an app's saves by its origin, port included: a port of its
own each run, as before, lost them), prints the address,
and opens it in Chrome when Chrome is there, otherwise in the system's default browser (`--browser <name>`
names another: a program, or on macOS an application; `--browser default` is the system's; `--no-browser` only
prints). Chrome first, because the page is tested in it and a default browser may have no WebGPU (Safari before
macOS 26), in which case the page only says so in its log. The page
draws with WebGPU, plays the app's sound and takes the keyboard and the mouse once clicked. It is tested in Chrome.
What the app saves there stays in the browser's storage, not in `~/.pisco/saves`. Ctrl-C stops the server.

The catalogue says, for each app, which of the three it is, the sha256 and `where` of each file it needs, how far it
is checked, and the command. Nothing is built for an app that is pulled. An app that is built here needs the
toolchain, which `pisco` fetches the first time ([below](#the-toolchain)), and takes minutes the first time
(Narbacular Drop: about 4 minutes on 4 cores; the cache makes a second install take seconds). Everything `pisco`
keeps is in `~/.pisco` ([the store](#the-store)): removing that folder removes it all, the user's saves included.

**Games you have on Steam.** A recipe whose input a Steam app ships says which (`[input.steam]`,
[spec/recipe.md](spec/recipe.md#steam)), and `pisco` looks for it in your Steam libraries before it asks you for a
path: `pisco install daggerfall` finds Steam's `DF/DAGGER` folder by itself. `pisco steam` lists the libraries it
found, and for each such app whether Steam has it, where, and whether it is the version the recipe was checked with.
Steam does not install a Windows game on a Mac. There, a game you own can still be downloaded with Steam's console
(`steam://open/console`, then the `download_depot` line `pisco steam` prints), and `pisco` finds it where the console
put it. `pisco` only reads Steam's files: it never starts Steam, never reads your login, and fetches nothing from
Steam. What it finds is checked as any input is, and the game is built on your computer; nothing of it is sent
anywhere. `PISCO_STEAM` names Steam's folder when it is not in one of Steam's usual places.
A game that itself asks Steam at its start needs Steam running and signed in: `pisco run` and `pisco open` then ask the
Steam client on your computer whether it accepts the game, and pass on its answer. Without a yes the game does not start.
([research/steam.md](research/steam.md) has why it works this way, and what a publisher could add.)

### PISCO on this computer, for a page

`pisco serve` is the same store for a page: an HTTP server on `http://127.0.0.1:7472/`, with an API under `/v1/`
(the installed apps with the catalogue's fields and their sizes, the space PISCO takes and by what, the catalogue,
installs by name or by a dropped file, their events as a stream, cancelling one, removing an app). What it answers,
to whom, and the token a change needs are the specification's: [spec/local.md](spec/local.md). The store's
library and build pages are written against it (`docs/design/store.md`).

`pisco install --json` and `pisco build --json` print what the server streams: one JSON object a line, for each
step as a person would name it (getting the compiler, downloading with its bytes, checking, unpacking, reading its
code, compiling piece n of m, adding the system it expects, putting it together), with the seconds each took
([spec/local.md](spec/local.md#events)).

```sh
pisco serve &                                                     # until Ctrl-C
tok=$(node -pe 'require(process.env.HOME + "/.pisco/serve.json").token')
curl -sN -H "Authorization: Bearer $tok" http://127.0.0.1:7472/v1/install -d '{"app":"narbacular-drop","fetch":true}'
```

Stopping an install (`POST /v1/jobs/<id>/cancel`, or Ctrl-C on `pisco install`) is safe: everything a build makes is
written under a name of its own and renamed into place when whole, so what was finished (a download checked by its
sha256, the compiler, compiled pieces) is kept and the app stays as it was. What it left half made is removed: by
the server at once, and after a Ctrl-C by the next `pisco install` or `pisco build` (each of its leftovers names the
process that made it, and one whose process is no longer running is removed).

### The catalogue

`node tools/catalogue.mjs --out <dir>` writes `index.json` and `index.html` from the official recipes and the listed
sources (`sources.toml`; `--sources <file>` reads another list). A listed source's recipe that a third party may
not have is left out, and it says why. For each app: its base, what it needs (`pull`, `publisher`, `yours`, or
`checkout` for one that is not published), each input's sha256, URLs, size and `where`, its level
([status.md](status.md#levels)) and the command; what a person reads about it (`recipes/<app>/listing.toml`, beside
the recipe, which a builder ignores; `listings/<app>.toml` for an app that runs with no recipe yet), and the parts of
an official image with their licences and sources (`parts.toml`): [spec/catalogue.md](spec/catalogue.md). `.github/workflows/catalogue.yml` writes it into `out/site/catalogue/`
when the recipes change on `main` and when a release is published, keeps it as the run's artifact `site`, and puts it
on `https://pisco.rccpr.tech/catalogue/` (`cloud/`: `pnpm put`; the variable `PISCO_CLOUD_DEPLOY` = `false` stops it). The catalogue of `pisco` 0.2.0, on GitHub
Pages, is left as it was for 0.2.x's kits ([spec/catalogue.md](spec/catalogue.md#where)). Without a checkout,
`pisco search` reads that `index.json` (`catalogue` in `packaging/registry.toml`; `PISCO_CATALOGUE` says another
URL or file), and the user's own namespaces from their git repositories. When the catalogue cannot be read, it
reads the official recipes instead. `tests/store.sh` checks the page and `index.json` against the recipes. When a release's images are published, `tools/publish.sh` also
measures each one (its first picture or line, its end, what a page fetches) and makes a poster and a short recording of
it, into `out/site/` ([spec/catalogue.md](spec/catalogue.md#what-a-release-measures)).

### Cutting a release

What the owner does, once the version in `crates/pisco/Cargo.toml` (and `crates/lifter/Cargo.toml`) is the one to
release, and is on `main`:

1. `git tag v<version> && git push origin v<version>`. `release.yml` builds the four archives and the builder in a
   page (`builder-<version>.tar.gz`, [building-in-the-page.md](building-in-the-page.md)) and makes a **draft** release
   with them, the kit for Windows (tried on Windows by `tests/windows-kit.ps1`), `SHA256SUMS`, `install.sh` and
   `install.ps1`. It refuses a tag that is not `v` and the crate's version.
2. Read the draft (`gh release view v<version>`: the five archives, `builder-<version>.tar.gz`, each in `SHA256SUMS`),
   try `install.sh` from it, then publish it. Publishing starts `publish.yml`, which builds and pushes the official
   images to ghcr.io and puts each on the site, one job per app, and puts the builder (its job `builder`). When it
   ends, `catalogue.yml` writes the catalogue and the store's pages for the new version. Until the release is
   published, the site keeps the last version's catalogue (`catalogue.yml` puts nothing while `v<version>` of main's
   crate is a draft or missing), and an app gets a play link only once its job has measured and put it. An app whose
   job failed: run `publish.yml` again for it (`-f dry_run=false -f apps=<app>`), then `catalogue.yml` by hand.
3. The first time only: each image is a package of the owner's on ghcr.io (`ghcr.io/yhozen/pisco/<app>`). Make each
   package public (its settings on GitHub, "Change visibility"), so that a pull needs no login, and link it to the
   repository if GitHub did not.
4. Check from a machine with no checkout: `install.sh`, `pisco install hello32`, `pisco run hello32`,
   `pisco search`. On the site: `/catalogue/index.json` names the version and a `builder`, `/play/<version>/builder.json`
   and `/play/<version>/builder/` answer, and the store's Play opens an app.
5. Change the four urls and sha256 of `packaging/homebrew/pisco.rb` (the release's `SHA256SUMS`), in a pull request.

Both workflows can be run by hand as dry runs first (Actions, "Run workflow"): release.yml keeps the archives as
the run's artifacts, and publish.yml pushes to a test registry inside each job.

The experimental release (the Bun host, [below](#the-experimental-bun-host)) is cut the same way, from a commit of
`main` whose crate version is that of the last stable release (its kits pull that release's images):

1. `git tag v<version>-bun.<n> && git push origin v<version>-bun.<n>` (`v0.2.0-bun.1` first). `release.yml` builds
   the four hosts on one Linux runner and the four kits with them, tries each on its own machine with no Node
   (`try-bun`: Linux x86-64 and arm64, macOS arm64, and macOS x86-64 under Rosetta), and makes a **draft
   prerelease**.
2. Read it, try it (`curl -fsSL https://github.com/Yhozen/pisco/releases/download/v0.2.0-bun.1/install.sh | sh -s
   0.2.0-bun.1`), and publish it as a prerelease. A prerelease is never `latest`: the default `install.sh` still
   takes the stable release, and `publish.yml` and `catalogue.yml` do nothing for it.

### The kit

What `pisco` reads besides its recipe and inputs (the bases, the runtimes' sources, the hosts, the scripts a build
runs) is a checkout's, or a **kit**'s: the files `packaging/kit.toml` lists, copied from a checkout by
`pisco kit <folder> [--bin <folder>]`, with `bin/pisco`, `bin/lifter`, `bin/pisco-steam`, `apis/i686` (the 32-bit import libraries'
functions, so that no llvm-mingw is needed) and `kit.json` (the version, and the lifter's hash, which every lift
key holds). A release's archive is one kit. `pisco` uses, in order: `SW_ROOT`; the checkout it is in
(`target/release/pisco`); the kit it is in (`<kit>/bin/pisco`); the checkout of the current folder;
`$PISCO_HOME/kit/<its version>`. `pisco --version` says which. Outside a checkout there is no `cargo`: the lifter is
the kit's, its cache is `$PISCO_HOME/cache`, and `pisco build` writes `out/images/<name>` in the current folder. A
build from a kit makes the image a checkout of the same commit makes, to the byte (`tests/store.sh`).

A kit for Windows is made on Linux: `pisco kit <folder> --bin <the folder of pisco.exe, pisco-steam.exe and pisco-play.exe>`, all
built with `cargo build --release -p pisco --target x86_64-pc-windows-gnullvm` and llvm-mingw. It has no
lifter, so it plays apps and builds none. A release's has PISCO Play's pages and the native host's add-on, without Microsoft's
shader compiler (Vulkan needs none; Direct3D 12 has no ray queries without it). An image built elsewhere is installed from its folder: `pisco install <image folder>`. `--native
<folder>` puts the native host's add-on in a kit, `--launcher <folder>` PISCO Play's pages.

### The experimental Bun host

**Highly experimental, and not tested.** Bun moves fast, so nothing in `tests/run.sh` or in CI runs an app on this
host: the release workflow only builds it and packs it. What is said below was measured once, on 2026-12-03, with
Bun 1.4.5, and is not checked again. If it breaks, `PISCO_HOST=node` or the stable release is the answer.

A kit made with `pisco kit <folder> --host <file>` has `bin/pisco-host`: `web/run-node.mjs` and what it imports,
compiled by `bun build --compile` into one program (`tools/build-host.sh`). `pisco run` then runs the image with it,
and the machine needs no Node. Only the experimental release has it (tags `v<version>-bun.<n>`, prereleases); the
stable release and the default `install.sh` are as before. To install it, and to go back:

```sh
curl -fsSL https://github.com/Yhozen/pisco/releases/download/v0.2.0-bun.1/install.sh | sh -s 0.2.0-bun.1
pisco --version        # host /home/<you>/.pisco/kit/0.2.0/bin/pisco-host (experimental: Bun)
curl -fsSL https://github.com/Yhozen/pisco/releases/latest/download/install.sh | sh   # the stable release again
```

Both are pisco 0.2.0, so each replaces the other in `$PISCO_HOME/kit/0.2.0`; installed apps and saves stay.
`PISCO_HOST=node` makes `pisco run` use `node` even when the kit has the host; `PISCO_HOST=<file>` uses that host
(in a checkout: `tools/build-host.sh out/pisco-host`, then `PISCO_HOST=out/pisco-host pisco run <app>`).
`pisco --version` says which one runs images.

- **Bun 1.4.5**, pinned in `packaging/toolchain.lock` by URL and sha256 for each machine. The four hosts are
  cross-compiled on one Linux runner (`tools/setup-toolchain.sh bun-all`, then `tools/build-host.sh <out> <os-cpu>`,
  under a second each): the Bun that builds is the runner's, the Bun each host is made of is its machine's
  (`--compile-executable-path`). x86-64 uses Bun's baseline builds (no AVX2). The host reads no `.env` or
  `bunfig.toml`.
- **Sizes:** the host is 109 MB on Linux (x86-64 and arm64), 98 MB on macOS x86-64, 89 MB on macOS arm64. It adds
  40 to 51 MB to a kit's archive (gzip): Linux x86-64's goes from 3.7 MB to 55.0 MB.
- **What ran (2026-12-03):** every app below printed what it prints in Node, byte for byte, and ended with the same exit code
  (Linux x86-64, 4 cores, `SW_CLOCK=16667`; the official 0.2.0 images, hello32 built here, Narbacular Drop installed
  from DigiPen's download; two runs each):

  | App | Node 24.22 | The Bun host |
  |---|---|---|
  | hello64 (start-up and end) | 0.23 s | 0.10 s |
  | hello32, linux-hello | 0.23 s, 0.27 s | 0.10 s, 0.13 s |
  | fastfetch | 0.30 to 0.39 s | 0.25 to 0.34 s |
  | neofetch (bash, busybox: processes, pipes) | 11.3 s | 8.6 s |
  | cowsay (perl) | 2.3 s | 1.9 s |
  | Doom, `-hashframes -timedemo demo1`, `SW_PACE=off` (7,156 frame hashes) | 25.5 s | 29.3 s |
  | Narbacular Drop, `--session level1-portals.json` (7 checkpoints, 6,484 frames, the same sound samples) | 9.7 s | 10.6 s |
  | Stockfish 19, `bench` (`tests/regress.sh sf`: 2,497,913 nodes) | 103k to 112k nodes/s | 102k nodes/s |

  Bun's AVX2 build gave Doom 28.0 s, Narbacular Drop 10.8 s: not worth leaving out machines without AVX2. With
  Bun standing in for `node` (`BUN_BE_BUN=1`), `tests/run.sh node bench win32 dos atari2600 atari800xl linux`
  passes as with Node: the threads fixture (shared memory, `Atomics.wait`), fork, execve and pipes. A kit with the host, installed by `install.sh`, ran hello32, hello64, linux-hello
  and Doom with an empty PATH (no node, no bun); in CI that day, hello64 and linux-hello on all four machines.
- **What does not:** A `[warmup]` build (Desire's) still runs `tools/hlsl-prep.mjs` with `node` (it needs dxc and a
  checkout anyway).
- **The stack:** Bun ignores a worker's `resourceLimits.stackSizeMb`, so `PISCO_STACK_MB` does nothing there.
  Node's default for pisco is 64 MB (`STACK_MB` in `web/run-node.mjs`, there since the first commit). No app we
  could run needs it: on Node with `PISCO_STACK_MB=1`, every app in the table above, Stockfish 19's bench
  (2,497,913 nodes) and the steps above give the same output as at 64 MB. A Bun worker went 179,614 wasm frames
  deep, Node's 3.4 million at 64 MB. Not checked here, for want of their files: Tag, MOHAA, Desire, XCL's app,
  Daggerfall and the PS5 demo.
- **`--chrome`** runs `tools/run-chrome.mjs` through the host (`BUN_BE_BUN=1`: the host is then Bun itself), and
  `tools/serve.mjs` the same way; with no node on the PATH, hello32 printed what it prints with Node. `pisco open`
  needs no host: `pisco` serves the page itself.
- **Licence:** Bun is MIT, but it links JavaScriptCore and WebKit (LGPL-2.0-or-later and BSD), tinycc (LGPL-2.1) and
  BSD, MIT and Apache libraries statically ([THIRD_PARTY.md](../THIRD_PARTY.md)). A kit with the host carries Bun's
  notice beside it (`bin/pisco-host.LICENSE.md`, Bun's `LICENSE.md` at its tag, by sha256), and `LICENSES/` has the
  LGPL-2.1 text. As we read the LGPL (2.1, section 6), shipping a program with it linked in obliges us to three
  things: carry the notices (done); let a user change the library and relink (the host's own code is in the kit as
  source, `web/`, and `BUN_RUNTIME=<their Bun> tools/build-host.sh` makes the host from another Bun); and give access
  to the library's source from where the program is given. Bun's source is public at `bun-v1.4.5`, and WebKit's at
  the commit Bun pins (`oven-sh/WebKit` `d6375c7`). The strict reading wants them beside the release: attaching
  their source archives to the prerelease does that. Our own code in the host stays GPL-2.0-or-later, which the
  LGPL allows.

### The toolchain

The tools a build runs are listed in `packaging/toolchain.lock`, each by its publisher's URL and sha256 for each OS
and CPU it has a binary for. `tools/setup-toolchain.sh` reads the same list. When a build first needs a tool that is
not on the machine, `pisco` fetches it into `$PISCO_HOME/toolchain/`. It checks the sha256 before it unpacks the
archive, and refuses a download with another sha256 without keeping it. A download that fails in a way a second try
can mend (no connection, one cut short, a server's 403, 408, 429 or 5xx) is tried again after 1, 3 and 9 seconds; a
dead link (404) is not:

| Tool | When | Where it comes from |
|---|---|---|
| wasi-sdk 34 (clang, wasm-ld) | every build | its publisher's archive, for all four machines (about 190 MB) |
| clang-wasm (clang and lld for `wasm32-wasip1`) | the page's builder ([building-in-the-page.md](building-in-the-page.md)), not a build here | one module built from wasi-sdk 34's LLVM by `tools/build-clang-wasm.sh`, a release of this repository (`clang-wasm-895aa2c`), the same for every machine |

The installers a recipe's steps take apart need no tool: `pisco` reads them itself ([Recipes](#recipes)).
innoextract and cabextract stay in the lock for `tools/setup-toolchain.sh` only, to compare `pisco`'s extraction
with theirs. `WASI_SDK` names another wasi-sdk. In a checkout, where `tools/setup-toolchain.sh` puts it (`~/tools`)
comes first. `pisco toolchain` says where it is. `pisco toolchain fetch wasi-sdk` fetches it now, before the first
build. `pisco toolchain fetch clang-wasm` keeps the module as it is, in `toolchain/clang-wasm-<sha>/`.

## The store

`pisco install <recipe>` puts an app in the store, and `pisco run <name>` runs it from any folder; `pisco list`
says what is installed and `pisco remove <name>` takes it away. `<recipe>` is a name
([spec/distribution.md](spec/distribution.md#names)): `tag` for one of `recipes/` (the official source),
`owner/repo/tag` for a GitHub repository's, `@ns/tag` after `pisco source add @ns <git url>`, `<git url>#tag`, or a
recipe's folder. An official app whose inputs are all `built_by` is pulled
([spec/distribution.md](spec/distribution.md#installing-an-app)): always without a checkout, and in one with
`--pull`; any other app is built on this machine. Without a checkout the official recipes are this repository's at
the tag of `pisco`'s release (`packaging/registry.toml`; `PISCO_OFFICIAL_SOURCE` says another git repository),
fetched as any git source: one commit, only its `recipes/`. `@ns` is the user's (`pisco source add`) or one the
repository's `sources.toml` lists, which the kit carries ([spec/distribution.md](spec/distribution.md#listed-sources);
`pisco source list` marks those). `pisco search [words]` looks in the official source and every `@ns`. The store is `$PISCO_HOME`
(`~/.pisco`):

```
blobs/sha256/<digest>   every app's blobs, once: apps FROM one base share its layer, apps that name a library its layer
apps/<name>/            an image layout whose blobs/ is a link to ../../blobs: a host reads it as any image folder
saves/<name>/           what the app keeps between runs (SW_SAVES; `--saves` says another place), kept across installs
logs/<name>.log         what the app printed the last time PISCO Play ran it in a window of its own
tmp/                    an install builds here, then moves the app into apps/ by one rename
inputs/sha256/<sha256>  each pinned file input an install was given or fetched (a hard link when it can be), so
                        installing again needs no --input; removing an app leaves them (they are the user's files)
sources/                one checkout of each git source, at the commit last installed from
sources.toml            the user's namespaces: @ns = "<git url>" (over the listed ones of the repository's sources.toml)
kit/<version>/          pisco's files, without a checkout (packaging/install.sh)
toolchain/              the compiler and the extractors, fetched when a build first needs them
cache/                  the build's cache, without a checkout
```

An input whose recipe says where its publisher gives it away (`url`: Tag and Narbacular Drop, from DigiPen) is
fetched when it is not in the store's inputs ([spec/recipe.md](spec/recipe.md#inputs)). First `pisco` shows the
URL, the size and `where` and asks; `--yes` answers. With no terminal and no `--yes` it refuses, so a script must
say `--yes`. A list of URLs is tried in order. A server that says another size than the recipe's is not
downloaded from, and a file with another sha256 is not kept. When nothing gives the file, `pisco` says why each URL
did not and prints `where`. `pisco install narbacular-drop --yes` needs nothing else.

`pisco push <name> ghcr.io/<owner>/<name>:<tag>` sends an app made only from this repository's sources to a
registry, and `pisco pull <ref> [--as <name>]` installs one from there ([spec/distribution.md](spec/distribution.md#registries)).
Credentials: `PISCO_REGISTRY_TOKEN` (and `PISCO_REGISTRY_USER`), or for ghcr.io `GITHUB_TOKEN` or `gh auth token`
(pushing needs `write:packages`); curl gets them in a file of headers, not on its command line. `localhost` and
`127.0.0.1` are spoken to in http.

The official images ([spec/distribution.md](spec/distribution.md#the-official-images)) are pushed by
`.github/workflows/publish.yml` when a release is published: one job per app of `tools/publish.sh --list`, each
making the app's inputs (the script its recipe's `built_by` names), building it, **running it once** (what it prints
must be what the app is known to print: the hellos' checks, fastfetch's and neofetch's recorded output, a cow,
Doom's timedemo; an image that does not run is not pushed), pushing `:<version>` and
`:latest` and pulling it back into an empty store. One image is published again by hand:
`gh workflow run publish.yml -f dry_run=false -f apps=<app>`. By hand it is a dry run by default, and so it is on a pull request: the same
builds, pushed to `tests/registry.mjs` inside the job. `tools/publish.sh <app>` does one app on any machine
(`PISCO_REGISTRY=127.0.0.1:<port>/pisco PISCO_REGISTRY_TOKEN=secret` with `node tests/registry.mjs out out/rport`).

`index.json`'s entry says where the app came from (`org.pisco.source`). `pisco inspect` and `pisco census` take an
installed app's name too. Removing an app removes the blobs no other app names. `out/images` stays where the tests
build.

## The build and its cache

`pisco build` does, in order (the log on stderr says what each step found in the cache, and how long it took; the
manifest digest is the last line on stdout):

1. **the source**: its sha256 against the recipe's;
2. **extraction** (read inside `pisco`, [Recipes](#recipes)): into `<cache>/extract/<sha256>-innosetup-<language>`, once per installer and language. `--compare <folder>`
   sets the extracted `{app}` against another installation (a Wine prefix's) and prints the differences. Each
   `cab` step is taken out of its cabinet once per cabinet and list of files, into
   `<cache>/extract/<sha256>-innosetup-<language>-cab-<key>`. A zip goes to `<cache>/extract/<sha256>-zip`, its files' times
   in `.times` beside them (one `<seconds>\t<path>` a line): they become the `app` layer's mtimes
   ([spec/image.md](spec/image.md#files)), and a zip's extraction made before pisco kept them is made again. With
   `--files-only` the build stops here: the app's files are checked against the recipe's lock, and nothing is
   compiled (no compiler is fetched). `copy` step's files are copied into the
   extraction, whose folder then ends in `-add-<key>`, the key being their names and sha256s. A `folder` step's
   extraction is hard links to the folder's files, under the names the recipe's `files` give them. What chooses an
   extraction's files is in its folder's name: `-only-<key>` for `files` (a folder input's, a `zip` step's),
   `-groups-<key>` for an `installshield` step's `groups`. An extraction of more than 2 GiB does not stay in the cache
   ([Large apps](#large-apps));
3. **lifting**: the lifter and clang on the lifted C, once per **lift key**: the sha256 of the images the lifter
   reads (the exe and every shipped DLL that is not `builtin`), the lifter (its version and a hash of its sources
   and `Cargo.lock`; `pisco` builds it first), the runtime's headers the lifted C reads (`rt/cpu.h`, `rt/modules.h` and
   what they include, such as `rt/avx.h`; a cartridge's `rt/atari-2600/atari.h` or `rt/atari-800xl/a8.h`;
   `build.rs` `lift_headers`), the lifter's options, clang's version and the recipe's `opt`, and each variable of the
   environment the lifter reads that changes the C it writes (`build.rs` `LIFT_ENV`: `LIFTER_AGAIN`,
   `LIFTER_LOCAL_REGS`, `LIFTER_PART_BYTES`, the RV64 and AArch64 front ends' `RV2C_*` and `A2C_*`, ...; one that only
   prints to stderr or writes a debugging file of its own is `LIFT_ENV_NOT`, and a unit test fails on a variable the
   lifter reads that is in neither). Unset, they add nothing to the key. Set, each one counts on every platform (the
   lifter picks its front end by the program's machine), and the image's config records the key: a shell that exports
   `RV2C_CHUNK` lifts a Windows app again and gives it another digest, with the same C. `<cache>/lift/<key>/` holds
   the C and the objects. A build that stops while it compiles (Ctrl-C, clang killed when memory runs out) leaves
   its lifted C and the objects it finished; the next build of the same key takes them up and compiles only the
   rest. ezEngine's MeshRenderSample is 8 files of 25 MB of C, about 8
   minutes each: one failed file used to cost all 40 minutes again;
4. **the runtime**: each source compiled once per key: its own bytes, every header, table, included source and
   font under `rt/`, the flags and clang's version (`<cache>/rt/<key>.o`); the import table
   (`pisco gen imports`, which `tools/build-app.sh` uses too) and the CPU features are compiled once per content;
5. **the link**, once per set of objects (`<cache>/link/<key>.wasm`);
6. **the image**: the layers, the module, the config, the manifest and the index, into `out/images/<name>` (`--out`).
   A file layer is written to its blob as its tar is made, or taken from the image it replaces when the same files
   made it before ([Large apps](#large-apps)).

The C a module is built with besides the runtime is made inside `pisco` (`crates/pisco/src/gen.rs`), the bytes three
scripts used to make (`tests/run.sh gen` compares them): `pisco gen imports <guest bits> <lifted dir> <out.c>
<runtime sources...>` (the import table, with a 32-bit app's stdcall sizes from the import libraries' tables:
`apis/i686` in a kit, `out/apis/i686` made with llvm-mingw's `llvm-nm` in a checkout), `pisco gen recipe
[recipe.json]` (the CPU features and quirks) and `pisco gen lifter-options <recipe.json>`, where `recipe.json` is
`pisco recipe --json`'s. A build needs no python3.

Every program a build starts (the lifter, clang, the link, curl, node) is a job for a runner
(`crates/pisco/src/runner.rs`): natively a process. The steps above are the phases prepare (1 and 2), lift, compile
(3's C and 4), link and pack, and `pisco page <phase> <request.json>` (not in the usage) runs one of them and
writes its jobs as JSON for a page to run ([building-in-the-page.md](building-in-the-page.md#the-jobs)).

The cache (`out/pisco-cache`, `--cache`) only saves time: an image never depends on what was in it. A change of the
recipe's registry, display or arguments touches only the config: nothing is lifted, compiled or linked again, and
the module blob is the same (tests/images.sh measures it). Objects are built with `-ffile-prefix-map` for the
repository and the cache, so no path of the build machine reaches them (stb_truetype's `assert` would carry its
own path otherwise), and two checkouts in different places give the same bytes. The module is linked as
`app.wasm` in a folder of its own: wasm-ld writes the output file's name into the module's name section, and the
first version of `pisco`, linking to a temporary name, made the second clean build differ by those two bytes.

### Large apps

An app of gigabytes (BioShock Remastered: 22.3 GB in 764 files, the largest 417 MB) is built and run without its
files being held in memory, and a build needs the disk for one more copy of them: the image.

- **The build reads each file a MiB at a time.** The tree digest hashes the files as they are read; a file reached
  twice (a folder's file, and its extraction's link to it) is hashed once. Each file layer's tar is written to its
  blob as it is made, hashed on the way (`oci.rs` `Tree::write_tar`, `Layout::put_tree`), so the bytes are those a
  tar made in memory had (the same digests as before). A file whose size or time changed after it was hashed is
  refused (`changed while the build ran`). A file of 8 GiB or more is refused: the tar's size field holds less.
- **A folder's extraction is links.** `extract = "folder"` hard-links the folder's files into the cache, so it takes
  no disk where the cache is on the folder's disk (elsewhere they are copied, and the log says how many). A later
  build uses it only while its links are still the folder's files (the same device and inode), else extracts again.
  A `copy` step's file replaces a link; it never writes through it into the user's folder.
- **A large extraction goes into its layer.** When an extraction's own files hold more than 2 GiB
  (`build.rs` `KEEP_EXTRACTION`), each file is removed from the cache once it is in the `app` layer, and the folder
  after the image is made. A `.consumed` file in the folder says a build began to; a later build then extracts again.
  So an installer's 22 GB is on the disk once while the build runs (the extraction shrinks as the layer grows), not
  twice; the cost is that a build of the same installer extracts it again: with its image still there (its layer
  then taken, below), that build needs the disk for the extraction a while, one more copy of the app. A `folder`
  input needs none (links). `--files-only` removes it too. `[files]` and a cabinet's files stay.
- **A layer made before is taken, not written.** `<cache>/layers/tree-<key>.json` names the blob a tree's tar was,
  by a key of each entry's path, kind, mode, time and sha256 (`Tree::layer_key`). When the image being replaced
  (`--out`) or the store holds that blob, it is linked into the new image: a build after a change of the runtime or
  of the recipe's settings writes no 22 GB. When an `app` layer of more than 2 GiB must be written anew, the image at
  `--out` is removed first, so the old one is not on the disk beside it. The cache links to no blob: an image removed
  frees its disk.
- **Where each file is.** `<cache>/layers/<digest>.json` keeps, for each file of a layer the build wrote, its offset
  in the blob, its sha256 and, above 64 MiB, its pieces' hashes. `pisco open` makes `drive.json` from it, reading the
  tar's headers only; for a layer it has no record of (built elsewhere, pulled, the cache emptied) it reads the files
  once for their hashes and keeps the record.
- **The hosts read a file when the app asks for it, by ranges.** Node (`web/image.mjs` `CHECK_LAYER`) and
  `pisco open` (`web.rs`) check a file layer of up to 1 GiB against its digest when they start, and only read a
  larger one's headers: the builder hashed it as it wrote it, `pisco install` as it pulled it
  ([spec/image.md](spec/image.md)). `pisco inspect` reads the headers only. `tools/serve.mjs` sends a file from its
  layer as a stream. The page checks each file against `drive.json`: one of up to 64 MiB is fetched whole and hashed
  in JavaScript, a larger one by its 1 MiB pieces as the app reads them. A worker keeps what it fetched up to
  256 MiB (`worker.js` `HELD`), at most 64 of them pieces (`PIECES`), what was read longest ago going first; what is
  read again after that is fetched again (from the browser's cache, a piece too: the server sends the hash as its
  `ETag`) and checked again. A file read a little at a time, with pauses, as a film or music is,
  has its next pieces (1 to 4, as many as it read in a row) fetched before the app gets to them (`ahead.js`): Prey's
  television is a film of 100 s in 10 pieces, and each stopped the game for a round trip. A file being loaded is read
  without pauses and has nothing fetched ahead: the app would wait for the same bytes. Below `<image>/c/`
  (`tools/serve.mjs`) and in an app run from a folder nothing has a hash to check, and each file above 1 MiB is read by
  pieces. An exported image's files of 1 to 64 MiB could be too if `drive.json` had their pieces' hashes: not done, and
  a game that reads a little out of many such files would gain from it
  ([BioShock's textures](bioshock.md#the-textures-arrive)).
- **Threads.** A read that waits for the disk or the server holds no lock (`rt/vfs.c`): the app's other threads open,
  read and write files meanwhile, and several read one file at once. A browser sends one request for a URL at a time,
  for its cache: the page asks for a folder's files past the cache, so those reads go on together too. An exported
  image's, which the cache keeps, still go one after another (`tests/run.sh filewaits`).
- **What it does not change.** A file the app opens to write is copied whole into the app's memory (`rt/vfs.c`'s
  overlay): fine for saves and settings, not for a 400 MB pack. So is a file it maps (`CreateFileMapping`), but one of 64 MiB or more
  that is only read, of which each view reads its part ([memory.md](memory.md#a-mapped-file-2026-12-31)).
  `tools/web-export.mjs` stores each file once more below `files/sha256/` (it reads them a MiB at a time): exporting
  a 22 GB app needs 22 GB more disk. A zip of 4 GiB or more (zip64) is refused; a zip is read by its entries, one
  in memory at a time; a Wise installer is read whole.
- **Measured** on a 16 GB M1 Mac (2026-12-18). An app made on the fly (`tests/bigapp.mjs`: 178 files, 3.22 GB, the
  largest 403 MB), built before and after this change to the same manifest digest:

  | | before | after |
  |---|---|---|
  | `pisco build` | 62 s, 2,590 MB of memory at most | 35 s, 53 MB |
  | Node starts it (`bigread ini`) | 2.8 s: the layer read through to be checked | 0.08 s |
  | Node reads every file | 4.6 s, 221 MB | 2.7 s, 257 MB |
  | `pisco open` | 3,080 MB held by the server, the page up after about 25 s | 7 MB, the page up at once |
  | Chrome reads every file (619 requests, 3.23 GB) | the page's process grows to 3.4 GB: every file kept | it stays between 1.9 and 2.3 GB: what a worker lets go waits for a garbage collection |
  | `tools/web-export.mjs` | 8.1 s, 1,607 MB | 4.8 s, 144 MB |

  BioShock Remastered's folder (913 files, 22.39 GB, the largest 417 MB) with `fixtures/bigread` added, through a
  recipe kept outside the repository: `--files-only` 92 s and 8 MB; the build 237 s, 32 MB of memory at most, the
  disk 21.7 GB fuller (its 22.39 GB layer; the extraction was links); built again unchanged 85 s, its layer linked.
  Node: started and read three ranges of the largest file in 0.08 s; read every file back, the same bytes as the
  folder's, in 16.6 s with 176 MB. `pisco open`: `drive.json` in 0.12 s from the build's record (974 entries, 50 with
  pieces), and the page read the ranges in 4 s (168 requests, 9.7 MB). From GOG's installer instead (the `.exe` and
  its four `.bin` parts): 538 s (the parts hashed, 141 s to extract, the layer written as the extraction went), 53 MB
  of memory at most, and the disk at most 22.5 GiB fuller (`df` of the whole disk, which other work moved too: the
  extraction's 20.9 GiB, then the layer growing as it shrank).

## Tests

`tests/run.sh images` (tests/images.sh): hello32, hello64, Doom and Narbacular Drop (one app of each base) built twice
each with empty caches (the same manifest digests), their shared base layer, a registry-only rebuild, then `pisco run` of the menu-to-level session in
Node, with the checkpoints `tests/run.sh nd` checks, and the image's registry read by advapi32.

`tests/run.sh bigfile` reads one file of 7.66 GB, around 2 GiB, 4 GiB and its end, in an app run from a folder.

`tests/run.sh bigapp` (tests/bigapp.sh): an app of 3 GiB made on the fly outside the repository (`BIGAPP_MB`), built
three times (its tree digest; built again with a file changed, the builder's peak memory and disk; unchanged, its
layer taken from the image), then read back by `fixtures/bigread` in Node and in Chrome, whole and by ranges, with
`config.ini` written and read back ([Large apps](#large-apps)).
