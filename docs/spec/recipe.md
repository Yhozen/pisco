# Recipes, schema 1

A recipe is a folder, `recipes/<name>/`, holding `recipe.toml` and what the recipe refers to (sessions, traces,
small build inputs such as a list of files). It never holds the app's own files: those are **inputs** the
user supplies, known by their sha256. A recipe is TOML 1.0.

```toml
schema = 1
name = "tag"
from = "base/windows-x86:1"
libraries = ["d3d9", "dinput8", "fmodex"]

[about]
display_name = "Tag: The Power of Paint"
version = "2008"
revision = 1

[[input]]
id = "installer"
file = "Tag_setup.exe"
sha256 = "bb69d916e788c6a658e4b75e945efd6960ce4ddef1f5cc0ce6db86efccbe8113"
where = "DigiPen's download of the game (Tag_setup.exe)"

[[extract]]
kind = "innosetup"
input = "installer"
app = 'C:\Program Files\Tag'

[[extract]]
kind = "cab"
from = 'C:\Program Files\Tag\DirectX\AUG2007_d3dx9_35_x86.cab'
files = ["d3dx9_35.dll"]
to = 'C:\WINDOWS\system32'

[run]
exe = 'C:\Program Files\Tag\Tag.exe'
display = "1024x768"

[cpu]
features = ["fpu", "tsc", "cx8"]

[dll]
"fmodex.dll" = "builtin"

[registry]
'HKLM\Software\Microsoft\Direct3D' = { DisableMMX = 1 }
```

## Reading a recipe

- A reader must refuse a recipe whose `schema` it does not know, or that has no `schema`.
- A reader must refuse a key it does not know, in every table, and a value of the wrong type. It should say which
  keys it knows.
- A reader must refuse a name that is not in the lists below (an extract kind, a CPU feature, a DLL choice, a quirk).
- Paths on the app's drive are written as the platform writes them: `C:\...` on the Windows platforms and the Xbox
  Series, `/...` on Linux. Names on a Windows drive are matched without regard to case.
- The one table that is not the spec's is `[hints.<builder>]`: a reader must ignore the tables of other builders,
  and may ignore its own.

## The keys

Every key a recipe may have, by table. A table not listed here may not appear. `tests/run.sh spec` checks that this
table and what `pisco` accepts are the same list (the rows between the two markers).

<!-- keys -->
| Key | Type | Required | Means |
|---|---|---|---|
| `schema` | integer | yes | 1 |
| `name` | string | yes | the app's name: lower-case letters, digits and `-`. The image's name and the key of its saves |
| `from` | string | yes | the base: `base/<name>:<version>` ([base.md](base.md)) |
| `libraries` | list of strings | no | the base's libraries the app asks for; each must be one of the base's |
| `about.display_name` | string | no | the app's name for people |
| `about.version` | string | no | the app's own version, as its makers write it |
| `about.revision` | integer | no | this recipe's revision, from 1, raised when what it builds changes |
| `about.notes` | string | no | anything a person should know |
| `input.id` | string | yes | how steps and the command line name it: lower-case letters, digits and `-` |
| `input.kind` | string | no | `file` (the default) or `folder` |
| `input.file` | string | yes | where a builder looks for it unless told: a name or path, from the recipe's folder |
| `input.files` | list of strings | no | a folder input: only these files of it, each a path below it (none twice, and none below a folder that is named too), found without regard to case; what is hashed and placed has these names, not the folder's. A name that ends in `/` is a folder: every file below it, by its own path from there; two of them whose names differ in case only are refused (for the first step's input; a `copy` step takes files only). Without `files`, all of the folder |
| `input.sha256` | string, or list of strings | one of three | the input's sha256 (a folder's: its tree digest), or several accepted ones |
| `input.built_by` | string | one of three | the input is made on the builder's machine by this script of the repository (its bytes depend on the compiler) |
| `input.unpinned` | string | one of three | the input is not pinned, and why (any version of a redistributable) |
| `permissions.network` | boolean | no | the app may be given a network ([below](#permissions)) |
| `input.url` | string, or list of strings | no | a file input pinned by `sha256`: where a builder may fetch it (`https://`, or `http://`), tried in order ([below](#inputs)) |
| `input.size` | integer | no | a file input pinned by `sha256`: its size in bytes, as its publisher's server says it |
| `input.where` | string | no | for a person: where the input comes from |
| `input.steam` | table | no | the Steam app that ships the input, where a builder may find it on the person's computer ([below](#steam)) |
| `input.beside` | list of tables | no | a file input pinned by `sha256`: the files it reads beside it (an installer's `.bin` files), each `{ file, size, sha256 }` ([below](#files-beside-an-input)) |
| `extract.kind` | string | yes | what the step does: one of the [extract kinds](#extract-kinds) |
| `extract.input` | string | some kinds | the input it reads, by `id`. A `cab` step's is a file input that is itself the cabinet, archive or bundle, in place of `from` (a redistributable its publisher has a `url` for): nothing of it is placed but the step's `files` |
| `extract.app` | string | no | where the installer's `{app}` goes (default: the folder of `run.exe`) |
| `extract.map` | table of strings | no | `innosetup`: where the installer's other folders go (`commonappdata = 'C:\...'`; `'-'`: not placed) |
| `extract.language` | string | no | `innosetup`: which language's files a GOG Galaxy installer gives, as it names them (default `en-US`; [below](#gog-galaxy-installers)) |
| `extract.root` | string | no | `zip`: only the files under this folder of the archive, without it |
| `extract.groups` | table of strings | `installshield` | where each file group goes, below `{app}` (`''` the folder itself, `'-'` not installed) |
| `extract.from` | string | `cab`, or `input` | the cabinet, the zip archive, a [WiX Burn bundle](#a-burn-bundles-files) or a [setup program of 2010](#a-setup-program-of-2010), a file an earlier step placed |
| `extract.files` | list of strings | `cab`; no for `zip` | `cab`: the files taken out of it, found without regard to case (of a bundle: by the names its packages install them as); a folder is not taken. `zip`: only these files and folders of the archive (paths below `root`, `/` between names; a folder takes everything below it), each where the archive has it; one that is not in the archive is an error |
| `extract.to` | string | `cab`, `copy` | the folder the files go to (`cab`: a file in a folder of the archive keeps that folder below it, and the archive's name) |
| `run.exe` | string | windows, linux | the program the app starts with |
| `run.cwd` | string | no | Windows: the current folder at the start, a folder of `C:` (default: `C:\title`, the folder of `run.exe`), for a game its shop starts in another folder than its program's. What it writes there is kept ([platforms/windows.md](platforms/windows.md#what-is-kept)) |
| `run.display` | string | no | windows: the screen, `<width>x<height>` or `<width>x<height>@<hz>`: its size, and its refresh rate in Hz (1 to 1000; 60 when not said), which a Direct3D 9 present that waits for the display waits for ([Windows](platforms/windows.md#a-present-and-the-display)). Its size is the largest mode a DXGI output offers ([Windows](platforms/windows.md)) |
| `run.args` | list of strings | no | its arguments (a host's own arguments replace them, as a container's command does) |
| `run.env` | table of strings | no | dos: variables of the environment the program starts with, after the runtime's own: `env = { NAME = 'value' }`, what a player's setup would `SET` ([DOS](platforms/dos.md)) |
| `run.blaster` | string | no | dos: the app's sound card is a Sound Blaster 16 with these settings, written as the `BLASTER` line of a DOS environment: `A220 I7 D1 H5 T6` ([DOS](platforms/dos.md#the-sound-card)) |
| `run.native` | list of strings | no | windows, with `run.display`: the app gains from a native host (ray tracing, which no browser has: [native-host.md](../native-host.md)), and these are its arguments there, in place of `run.args`. Where there is such a host the launcher plays it on that; elsewhere the key changes nothing |
| `run.starts` | list of tables | no | windows, with `run.display`: [other ways to start the app](#starts), beside `run.args` |
| `cpu.features` | list of strings | no | the virtual CPU's features: [the list](#cpu-features). Default: the base's |
| `cpu.processors` | integer | no | windows: the processors the system reports to the app, 1 to 32 (default 1): [Windows](platforms/windows.md#the-processors) |
| `cpu.ordered` | `true` | no | windows: each load and store of the app's code is done, in the order the code has them ([Windows](platforms/windows.md#order-between-threads)). For an app with several threads whose image does not list its ordered instructions |
| `dll` | table of strings | no | a shipped DLL (lower-case name) and the [choice](#dll-choices) for it |
| `registry` | table of tables | no | `'HKLM\Key' = { Name = value }`: a number is a REG_DWORD (0 to 4294967295), a string a REG_SZ. Added to the base's; the recipe's wins |
| `files` | table of strings | no | small text files a setup step would write: `'<path>' = "<text>"`. A file of the same path is replaced |
| `quirks` | table | no | behaviour one app depends on: [the list](#quirks) |
| `code.entries` | list | no | addresses (hex strings or integers) where code starts that the binary does not show; of a real-mode DOS program, CS in the high 16 bits and IP in the low ([DOS](platforms/dos.md)) |
| `code.base` | string | no | where the exe is loaded, in hex, if not where it was linked |
| `code.load` | list of strings | no | DLLs the app loads itself (LoadLibrary): one in the folder of `run.exe` or below it by its path from there, one elsewhere by its whole path (`'C:\Games\X\Plugins\y.dll'`); of a real-mode DOS program, its Miles sound drivers (`*.ADV`, [DOS](platforms/dos.md)) |
| `warmup.frames` | integer | `warmup` | the app is run until it has shown this many frames; what it compiles (shaders) may be kept |
| `warmup.session` | string | no | the session it is run with (a file of the recipe) |
| `shaders.translate` | list of strings | no | places on the drive (`'C:\...'`) of the app's own shader bytecode: a file, or every file below a folder; [translated](#shaders) when the image is built |
| `shaders.without` | list of strings | no | shaders among `shaders.translate`'s, by digest, that have no translation and that the app never uses ([below](#shaders)) |
| `shaders.pipelines` | string | no | a file of the recipe: a [record of the pipelines](shaders.md#the-pipelines-record) a run of the app drew with, shipped in the image as `shaders/pipelines.txt`; the page makes them when the app starts ([below](#shaders)) |
| `shaders.pipeline_wait` | integer | no | milliseconds, 0 to 1000: how long a frame may take, from the last one shown, while the page waits for pipelines its draws need; past it, a draw whose pipeline is not made is not drawn until it is (0: never waited for). The image's config has it as `run.pipeline_wait`; the page's `&pipelines=` overrides it ([below](#shaders)) |
| `hints` | table | no | `[hints.<builder>]`: one builder's own options; others ignore them |
<!-- /keys -->

`pisco`'s hints, `[hints.pisco]`:

<!-- hints.pisco -->
| Key | Type | Means |
|---|---|---|
| `split` | integer | the lifted C in this many files, compiled in parallel (default 8) |
| `opt` | string | clang's level for the lifted C (`-O0` to `-O3`, `-Os`, `-Oz`; default `-O2`), then any of LLVM's own options, each as `-mllvm -<name>=<value>`; nothing else |
| `width` | string | windows-x64: the module's memory, `wasm32` (the default: at most 4 GiB) or `wasm64` (Memory64: up to 16 GiB, for an app that needs more; Chrome and Firefox, not Safari). The config then says `guest.memory64` ([image.md](image.md#the-config)) |
<!-- /hints.pisco -->

### Starts

An app can have more than one way to start, as a game that draws with Direct3D 11 or 12. `run.args` is the usual one. Each of
`run.starts` is one more:

```toml
starts = [{ id = "dx12", title = "Direct3D 12", args = ["-dx12"], needs = ["subgroups"] }]
```

- `id`: `a` to `z`, `0` to `9` and `-`, at most 32, each once. The page's address has it: `&start=dx12`.
- `title`: what it is called, at most 60 characters. PISCO Play has a button "Play with `title`" under Play.
- `args`: its arguments, in place of `run.args`.
- `needs` (optional): the WebGPU features it needs, by their names in WebGPU. A page that lacks one, or is asked for a start the image
  has not, does not start the app and says why (its `unsupported` message, with `what: "start"`).

Arguments given when the image is run (`&args=`) replace those of a start too. The native host has `run.native` and no starts. The saves are the same for all.

## Inputs

Each `[[input]]` is a file or a folder the user supplies. It has exactly one of:

- `sha256`: the input is pinned. A builder must check it before it reads anything else of the input, and stop if
  it is none of the values given. A folder's sha256 is its [tree digest](image.md#the-tree-digest), over `files` when
  they are named, under the names the recipe gives them. The digest over the folder's own names for the same files (in
  another case) is accepted too, so a pin measured so holds.
- `built_by`: the input is made from sources by a script of the repository on the builder's machine (a local
  recipe: fastfetch, the hellos, Linux). Its bytes depend on the compiler, so the recipe has no lock.
- `unpinned`: the input is any of several versions, and the recipe says why. Its recipe has no portable lock either.

A file input pinned by its sha256 may say `url`: where anyone may fetch it, as the AUR's `source=()` and Flathub's
`extra-data` say it. It is one URL or a list, tried in order. A `url` may be only:

- **the publisher's own download** (the maker's site, or the store page's direct link that the maker gives), or
- **a copy the publisher allows** (a mirror the maker names, or one the file's licence lets anyone keep).

It is never a copy this repository or its builders keep ([distribution.md](distribution.md#what-may-be-published)),
and a recipe must not have a `url` for a file its makers do not give away. Where no such link exists (a download
behind a store's page, a file inside another package), the recipe says `where` and has no `url`. `size` is the
file's size in bytes, which a builder may show before it fetches and check against what the server says.

A builder that fetches an input:

- must ask the user before it first fetches an input of an app, showing the URL, the size and `where`. `pisco`
  asks on the terminal; `--yes` answers yes; with no terminal and no `--yes` it refuses, and says so;
- tries the URLs in order, and goes on to the next when one does not answer, is a dead link, or (with `size`) its
  server says another size, in which case it must not download the body;
- must check the sha256 before it keeps the file, and keep nothing of a file with another one;
- says, when no URL gives the file, why each did not, and the input's `where`.

### Files beside an input

An installer may keep its data in files beside it: Inno Setup's `.bin` files (`setup_x.exe` with `setup_x-1.bin`,
`setup_x-2.bin`, ...), which a GOG offline installer of more than a few GB has. A file input pinned by `sha256` names
each in `[[input.beside]]`, as its publisher names it, with its size and its sha256:

```toml
[[input]]
id = "installer"
file = "setup_game_1.0_(123).exe"
sha256 = "..."
size = 1095008
where = "GOG.com: the game's offline installer, the .exe and its .bin files"

[[input.beside]]
file = "setup_game_1.0_(123)-1.bin"
size = 4293879294
sha256 = "..."
```

<!-- beside -->
| Key | Type | Required | Means |
|---|---|---|---|
| `file` | string | yes | its name in the input's folder (a name, not a path) |
| `size` | integer | yes | its size in bytes |
| `sha256` | string | yes | its sha256 (one) |
<!-- /beside -->

A builder finds each in the folder the input is in, by its name without regard to case (`pisco` then looks in the
store's inputs by its sha256, where `pisco install` keeps each one as it keeps the input). It checks each one's size,
then its sha256, before it reads any of them, and stops when one is missing, of another size (a download that did
not finish), or of another sha256, saying which. The step that reads the input finds them beside it under the names
the recipe gives, with the input under its `file` name: Inno Setup looks for `<its name without .exe>-<n>.bin`.

How the builder finds an input is otherwise not the recipe's business. `pisco` looks for it where the command line
says (`pisco build <recipe> --input <id>=<path>`; `--source <path>` names the input the first step reads; `--with
<ID>=<folder>` and the environment variable `<ID>`, upper-case, name a folder input), then for `file` beside the
recipe, then in the store's inputs by its sha256 (`pisco install` keeps each pinned file input there), then in the
person's Steam libraries ([`steam`](#steam)), then at its `url`s.

### Steam

An input a Steam app ships may say which, in `[input.steam]` (in TOML, `steam = { app = 1812390, path = "DF/DAGGER" }`
on the input). It is where a person who has the app finds the input, as `url` is where anyone may fetch one: a
builder may look for it in the person's Steam libraries, and what it finds there is checked as any input is (a
pinned input by its sha256). It is not a download: a builder must not fetch an app from Steam itself, nor read the
person's Steam login.

<!-- steam -->
| Key | Type | Required | Means |
|---|---|---|---|
| `app` | integer | yes | the app's id on Steam: the number of its store page, `https://store.steampowered.com/app/<app>/` |
| `depot` | integer | no | the depot that holds the input, for a person whose Steam does not install the app (below) |
| `manifest` | string | no | that depot's manifest the recipe was checked with: its id, digits in a string (it does not fit TOML's integers). Needs `depot` |
| `path` | string | no | the input below the app's folder, names with `/` between them (found without regard to case); without it, the folder itself |
<!-- /steam -->

Where a builder looks, as Steam lays its files out:

- **The libraries.** Steam's folder (on Linux `~/.local/share/Steam`, or Flatpak's and Snap's; on a Mac
  `~/Library/Application Support/Steam`; on Windows the `SteamPath` of `HKCU\Software\Valve\Steam`) is a library, and its `steamapps/libraryfolders.vdf` names the others.
  Each library's `steamapps/appmanifest_<app>.acf` says the app's folder (`installdir`, below `steamapps/common/`),
  its build (`buildid`), whether Steam has all of it (`StateFlags` has 4) and each installed depot's manifest.
- **A downloaded depot.** Steam does not install a Windows game on a Mac, nor on Linux without Steam Play. A person
  who owns it can still download it with Steam's console (`steam://open/console`):
  `download_depot <app> <depot> [<manifest>]`, which writes `app_<app>/depot_<depot>/` below Steam's folder
  (`steamapps/content/` on Windows; `ubuntu12_32/steamapps/content/` on Linux;
  `Steam.AppBundle/Steam/Contents/MacOS/steamapps/content/` on a Mac). With `manifest` that is the version the recipe
  was checked with, which an installed app need not be.

`pisco` takes an app Steam has all of, then a downloaded depot, then an app Steam is still installing, and says which
folder it took and why. **An install without the recipe's depot is not taken**: when the recipe names a `depot` and the
app's `InstalledDepots` lists others but not that one, its files are another platform's (Steam installs a game's own Linux
or Mac build there) or another edition's. With no downloaded depot beside it, `pisco` says so and gives the console's line.
All this is the same for an input that a `copy` step places.
An app that Steam still installs or updates counts as unfinished then, and one that lists no depot is taken as before.
It says when the installed depot's manifest is not the recipe's. `PISCO_STEAM` (folders, `:` between them) names
Steam's folders in place of those places. `pisco steam` lists the libraries it found and the apps of the recipes it
knows that Steam has there; the local server says the same (`GET /v1/steam`, [local.md](local.md)).

A builder that does not know Steam ignores `[input.steam]`: the person gives the input as any other.

### A game that asks Steam

A game that ends when Steam's API does not start names the library `steam` and has the runtime answer for the DLL:

```toml
libraries = ["steam"]
[dll]
"steam_api.dll" = "builtin"      # a 64-bit game's is "steam_api64.dll"
```

The library asks the Steam client on the player's computer, through the host ([host.md](host.md#steam)), and passes on its
answer ([windows.md](platforms/windows.md#steam)). The app it asks about is the `app` of the `[input.steam]` that stands
beside a `sha256`: the recipe says of the files with that hash which game they are, and that is as good as the recipe. So
an official recipe names the app Steam ships those files in, which its review checks. A builder refuses a recipe with this
library when no pinned input names an app (an `unpinned` or `built_by` one does not count), or when the pinned inputs name
two. The app goes into the image's config (`run.steam_app`). Nothing on the command line sets it.

A game with an older SDK, whose program imports `SteamUser` and its like, must keep its own `steam_api.dll` beside the exe
in the image. It is not run, but only that file says which versions of the interfaces the game was built for
([windows.md](platforms/windows.md#steam)).

## Extract steps

The `[[extract]]` steps run in order and place the app's files on its drive. Each reads an input or the files earlier
steps placed. What the steps place, with `[files]` after them, is the app's file tree; its digest is the lock's.

### Extract kinds

<!-- extract-kinds -->
| Kind | Reads | Places |
|---|---|---|
| `innosetup` | an Inno Setup installer (and its `.bin` files: [`beside`](#files-beside-an-input)) | its files as innoextract 1.9 gives them with `--extract`: every file the installer carries data for, of every language and component, but its temporary ones (`deleteafterinstall`), and the folders of its `[Dirs]`; a [GOG Galaxy](#gog-galaxy-installers) installer's files rejoined, of one `language`; `{app}` at `app`, its other folders where `map` says (`'-'`: not placed). Every folder but `{app}` must be in `map` |
| `zip` | a zip archive (stored or deflated) | its files at `app` (with `root`: those under that folder; with `files`: only those), each with its time ([image.md](image.md#files)). A name that leaves the folder is refused |
| `wise` | a Wise installer, or a zip holding one `.exe` that is one | its files under `%MAINDIR%`, at `app` |
| `installshield-setup` | an InstallShield setup program (one `setup.exe` with its Disk1 folder after its image: each file four strings, its name, path, version and size in decimal, each ended by a zero byte, then its bytes stored, to the program's end; read so far: one of version 11) | its files, at `app`: those of its Disk1 folder without that folder, another with its path |
| `installshield` | the InstallShield setup a `wise` or `installshield-setup` step just unpacked (`data1.hdr`, `data<N>.cab`; the header's version 5 to 9. Read so far: a 6, and InstallShield 11's, which says 9) | instead of those files, its file groups, each where `groups` says. Every group must be placed |
| `file` | a file | the file, as `run.exe` |
| `folder` | a folder | its files, as they are, at `app` (`app = "/"`: the drive's root). With the input's `files`, only those files and their parent folders are placed, under the recipe's names for them. Other files, including keys and saves, are left out |
| `cab` | a file input (`input`), or in place of it a file by its path on the drive (`from`): a cabinet placed by an earlier step, a zip archive placed by one (an id Tech pack, `.pk4`: read when it starts as a zip does, `PK\x03\x04`), a [WiX Burn bundle](#a-burn-bundles-files) (a Visual C++ redistributable since 2012, `vcredist_x86.exe`), or a [setup program of 2010](#a-setup-program-of-2010) (that year's) | `files` of it, in `to` |
| `copy` | a folder input | its `files`, in `to` |
<!-- /extract-kinds -->

The first step is the one that unpacks the app (`innosetup`, `zip`, `wise`, `installshield-setup`, `file` or
`folder`), and there is one such step. `pisco` also needs `installshield`, when there is one, to come straight after
`wise` or `installshield-setup`, and a `copy` to
place its files in the app's folder or below it (the lifter takes the DLLs it finds beside the exe).

### GOG Galaxy installers

GOG's offline installers of the Galaxy kind (innoextract reads them since 1.7, in its `cli/goggalaxy.cpp`) keep each
of the game's files as parts (most of 10 MiB), each part a zlib stream and a file entry of its own installed to
`{tmp}\xx\yy\<its MD5>`. The installer's code rejoins them, as the entries' calls of
it say:

- on a file's first part, `BeforeInstall` is `before_install('<the file's MD5>', '<its path>', <parts>)`, or
  `before_install_dependency(...)` for one of the installer's dependencies (its `__redist` folder: DirectX, the
  Visual C++ runtimes);
- on each part, `AfterInstall` is `after_install('<the part's MD5>', <its bytes in the installer>, <inflated>)`, or
  `after_install_dependency(...)`;
- `Check` is `check_if_install('<languages, each ended by #>', '<32#64#>', '<OS>')` on a game file, and
  `check_if_install_dependency('<id>', False)` on a dependency.

An installer whose publisher names `GOG.com`, or whose publisher's, support or updates link names `www.gog.com`,
is read so (innoextract's rule). A builder:

- joins each file's parts in order, inflating each, and checks each part's sizes against its `after_install` and the
  whole file's MD5 against its `before_install`. A part missing, out of order, of another size, or a file of another
  MD5 is an error, and nothing of the installer is placed;
- places each file at its path below `{app}`, `app/<path>`, the dependencies too (`app/__redist/...`).
  innoextract writes them at the top of its output, without `app/`; the installer installs them below `{app}`. A path
  that would leave the folder (`..`, a drive, one from the root) is an error;
- places a file whose `Check` names languages only when `language` is one of them (default `en-US`), as innoextract's
  `--language` does. A `language` the installer's files do not name is an error that lists the ones they do.
  The architecture and the OS that `Check` names are not read: every such file is placed, and two for one path with
  different bytes are an error, as for any installer;
- places the rest of the installer's files as any `innosetup` step does: its temporary helpers (`{tmp}`, its
  `deleteafterinstall` pictures and DLLs) are left out, and one in another folder (`{commonappdata}`: GOG's
  `uninstall.dll`) goes where `map` says, `'-'` when it is not wanted.

### A Burn bundle's files

A `cab` step's `from` may be a bundle made by WiX's Burn: the Visual C++ redistributables since 2012
(`vcredist_x86.exe`, `vc_redist.x64.exe`), which installers carry for their games (a GOG installer in
`__redist\MSVC2012\`). Such a file is an exe, Burn's engine, with cabinets after it. Its `files` are the files its
Windows Installer packages install, each named as it installs, and they go into `to` under those names:

```toml
[[extract]]
kind = "cab"
from = 'C:\Games\X\__redist\MSVC2012\vcredist_x86.exe'
files = ["msvcr110.dll", "msvcp110.dll"]
to = 'C:\WINDOWS\system32'
```

A builder reads it as Burn does (WiX's `burn/engine/section.cpp`):

- The engine's `.wixburn` section says where its containers are. The first, the UX container, comes right after the
  engine's stub. The others come after the whole engine: up to the end of the engine's signature when the header
  names one, else up to the file's own signature, else after the UX container.
- The UX container's file `0` is the bundle's manifest. Each `<Payload>` with a `Container` is in that container
  (its `AttachedIndex`) under its `SourcePath` (`a0`, `a1`, ...), and is the file at its `FilePath` in the bundle.
- For each package (a payload ending in `.msi`), its `File` table gives each file's name (`short|long`: the long
  one), its size and its `Sequence`. Its `Media` table gives the cabinet that holds that sequence: the first row whose
  `LastSequence` is not less. The cabinet is a payload beside the `.msi`, or a stream of the `.msi` when its name
  starts with `#`. In that cabinet the file is named by its `File` key.
- A package the bundle does not install on the PC the base stands for is left out ([below](#a-packages-condition)).
- A file's size must be its `File` table's. A name two of the packages left install with different bytes is an error. A
  name they do not install is an error, as one a cabinet does not hold is.
- What a sound package does not have is an error too, in what is read of it: a chain of sectors that goes round; a
  table's or a column's name, or the `File` key or the cabinet's name of one of the `files`, of more than 1,020 bytes; a
  table, a `_StringPool` or the compound file's directory of more than 16 MiB, a `_StringData` or a mini stream of more
  than 64 MiB, a mini FAT of more than 4 MiB. In one setup program: a manifest of more than 8 MiB; a package, or a
  cabinet beside one, of more than 1 GiB; more than 1,000 packages, or 256 MiB of tables, strings and directories in all
  of them together.
- Each package, and each cabinet beside it, is taken out of the setup program's own cabinets by itself, and what lies
  before it there is unpacked to get to it. More than 16 GiB unpacked in this way, in all, are an error.
- One of the `files` that several rows install is unpacked for each row that differs, and compared. More than 100 rows
  that install it, in all the packages together, are an error, and so are more than 4 GiB unpacked to compare.

#### A package's condition

A bundle may carry packages for several kinds of PC: the x64 Visual C++ redistributable 14.40 has an ARM64 package
beside its x64 ones, with files of the same names. Burn installs a package when its `InstallCondition`, in the
manifest's `<MsiPackage>`, is true (`(VersionNT64) AND NOT (Arm64_Check = "ARM64")`). A builder reads it as Burn does
(WiX's `burn/engine/condition.cpp`), for the PC the base stands for, and leaves a package out only when its condition is
certainly false. A package without a condition stays, and so does one whose condition is not known, or cannot be read.

What is known of the PC:

| Variable | `base/windows-x64`, `base/xbox-series` | `base/windows-x86` |
|---|---|---|
| `VersionNT` | `v10.0` | set; its number is the recipe's `[registry]`'s to say, so a comparison is not known |
| `VersionNT64` | `v10.0` | not set |
| `ProcessorArchitecture` | 9 | 0 |
| `NativeMachine` | 34404 (`IMAGE_FILE_MACHINE_AMD64`) | not known |
| one that a `<RegistrySearch>` sets to the text of `PROCESSOR_ARCHITECTURE`, in `HKLM\SYSTEM\CurrentControlSet\Control\Session Manager\Environment` | `AMD64` | `x86` |

Any other variable is not known, and neither is any on a base that is not Windows. `AND`, `OR` and `NOT` of what is
not known are not known unless the other side decides (`<not known> AND <false>` is false). A payload that two packages
install is left out when both are.

The `.msi` is read as Windows Installer writes it: a compound file ([MS-CFB](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cfb/)); its tables are streams named as
Windows Installer encodes them, written column by column (`_Columns` gives each column's type), their strings in
`_StringPool` and `_StringData`.

### A setup program of 2010

The Visual C++ 2010 redistributable (`vcredist_x86.exe`, `vcredist_x64.exe`) is no Burn bundle but a program of
Microsoft's own that carries one cabinet, and a `cab` step reads it too, `files` named as its package installs them:

- The cabinet is in the file's bytes of the program's last section, past those the section has in memory: it starts at
  the section's place in the file plus its virtual size, rounded up to the file's alignment.
- It holds a Windows Installer package (`vc_red.msi`) and the cabinet that package's `Media` table names (`vc_red.cab`),
  under names with `.` folders (`.\.\.\.\vc_red.msi`), which are left out. The package is read as a Burn bundle's are.
- The PC of the app's platform is not asked, as a bundle's conditions ask it: `vcredist_x64.exe` gives its 64-bit files
  to a 32-bit app too.
- The patch beside them (`.msp`) is not applied: the files are the package's own. Those of the program Microsoft gives
  today (version 10.0.40219.325) are of version 10.0.40219.1; on a PC the patch brings later ones.
- The redistributable of 2008 SP1 is made the same way, and its files are read too. That of 2005 is refused.

## CPU features

The features the virtual CPU reports (`cpuid`, `IsProcessorFeaturePresent`, `/proc/cpuinfo`). An old app may need
fewer than the lifter supports, so that it does not take code paths that need the others.

<!-- cpu-features -->
`fpu` `tsc` `cx8` `cmov` `mmx` `fxsr` `sse` `sse2` `sse3` `ssse3` `sse4.1` `sse4.2` `popcnt` `cx16` `pclmul`
<!-- /cpu-features -->

## DLL choices

As Wine's users write them, for a DLL the app ships beside it:

<!-- dll-choices -->
| Choice | Means |
|---|---|
| `native` | the app's own copy is used (lifted with it); what a shipped DLL gets when it is not named |
| `builtin` | the base answers for it (a library must), and the app's copy is not used |
<!-- /dll-choices -->

`disabled` (the DLL is not found) is Wine's third choice; it is kept for a later schema.

## Quirks

Behaviour of the system that one app depends on and others must not get.

<!-- quirks -->
| Quirk | Value | Means |
|---|---|---|
| `vsync` | `"forced"` | every present waits for the display's next vertical blank (`run.display`'s refresh), whatever interval the app asked for: a driver's "vertical sync: force on". Without it a present waits as the app asked ([Windows](platforms/windows.md#a-present-and-the-display)). For an app that asks for no wait and whose timing breaks at a high frame rate (Narbacular Drop's timer counts a frame shorter than a millisecond as 9 ms), or that then runs as fast as the machine lets it (San Andreas with its frame limiter off). `base/windows-x86`'s Direct3D 9; refused on other bases. No wait on a virtual clock, where a frame is its time already |
| `longest_frame` | milliseconds, 1 to 1000 | the most of the host's clock that passes for the app between two presented frames. What a frame takes beyond it did not pass: not on any clock the app reads, and not for its sound ([Windows](platforms/windows.md#the-time-between-two-frames)). For an app that counts no more than so much of its own time for a frame while another part of it follows the real clock, so that long frames set the two apart (BioShock Remastered's opening: the player drowns). The Windows bases; refused on other bases. Nothing on a virtual clock, where a frame is its time already |
| `pool_work_first` | milliseconds, 1 to 1000 | a call that gives work to the thread pool (`SubmitThreadpoolWork`, `TrySubmitThreadpoolCallback`, `QueueUserWorkItem`) returns when the work's callback has returned, or after this much time, whichever comes first ([Windows](platforms/windows.md#work-given-to-the-thread-pool)). For an app that gives work and then looks at what it makes without waiting for it, so that the outcome is a race (Shadow of the Tomb Raider's list of installed languages, without which nobody speaks). The Windows bases; refused on other bases. The time is the host's, also where `longest_frame` holds the clock; on a virtual clock it is that clock's |
| `one_processor` | `true` | the app's code runs in one of its threads at a time: a thread runs until it calls the system, and what it does between two calls is one step to the others ([Windows](platforms/windows.md#the-processors)). For an app whose threads are only safe on one processor (Thief Gold: the lock of its heap is a read and then a write, and with two processors it is sometimes held for ever). `base/windows-x86`; refused on other bases, and with `cpu.processors` above 1 |
| `opengl` | `"2.1"` | `glGetString` tells the app of OpenGL 2.1, GLSL 1.20 and `GL_EXT_framebuffer_object`, and of the blend extensions beside it, instead of OpenGL 1.1 ([Windows](platforms/windows.md#opengl)). For an app that starts only with 2.1 or draws with GLSL (SteamWorld Dig). Not the default: an engine picks its way of drawing by the version and the extensions, and those that run were checked with 1.1's. The functions are there either way. `base/windows-x86`'s `opengl32`; refused on other bases |
| `heap_fill` | a byte, 0 to 255 | what a heap block the app did not ask to be zeroed holds, below 0x7F000 bytes into it (Windows' heap leaves its fill pattern there; above, it gives fresh pages, which are zero). Default: whatever the base's allocator leaves |
| `ticks_at_once` | 2 to 16 | dos: the timer's interrupts (IRQ 0) come so many together, when the last of them is due; as many come in a second as without it ([DOS](platforms/dos.md#the-timer)). For a game that draws a picture for each tick it sees and moves by whole units for the time a picture took, so that at its timer's rate it moves too little or not at all: Daggerfall draws 140 pictures a second on a fast computer, and its steps backwards come to nothing. `base/dos` only |
<!-- /quirks -->

## `[files]`

A file of `[files]` is written as text: on the Windows platforms and the Xbox Series its lines end with CR LF, on the
others with LF. It is placed after every extract step and replaces a file of the same path.

## Permissions

What an app may be given beyond its drive, its screen and its input. A host must not give an app what its config
does not list (`permissions` in [image.md](image.md#the-config)), and a store should say what an app asks for when
it is installed, as Flatpak's do. A permission is what an app may have, not what every run gives it: the user (or
the host's settings) turns it on.

| Permission | Means |
|---|---|
| `network` | a network. No base has one today, and no host of `pisco`'s gives one: the one that did was the machine's ([docs/folded.md](../folded.md#microvm-removed)) |

## The lock

`recipe.lock`, beside `recipe.toml`, is what a build of the recipe gave: the tree digest of the app's files
([image.md](image.md#the-tree-digest)). A builder that finds a lock must make the same tree digest, or stop and say
so. Only a recipe whose inputs are all pinned has a lock in the repository.

```toml
schema = 1
tree = "sha256:..."
files = 572
```

## Warm-up

`[warmup]` lets a builder run the app once, for `frames` frames (with `session`), and keep what it compiled then:
`pisco` compiles the HLSL a Direct3D app compiles at run time (D3DCompile) into WGSL, and translates the SPIR-V
modules a Vulkan app makes (vkCreateShaderModule). The result is a layer of its
own (`shaders`), never part of the tree digest. A builder may skip the warm-up; the app must then work without it
(more slowly the first time, or not at all on a host that cannot compile shaders).

## Shaders

`[shaders] translate` names the shader bytecode an app ships among its own files (an engine's shader cache), by
its place on the drive as the extract steps left it:

```toml
[shaders]
translate = ['C:\ezEngine\Output\ShaderCache\DX11_SM50']   # every file below the folder
```

A builder finds every Direct3D shader container in those files (DXBC of shader models 4.0 to 5.0, and DXIL), and
every SPIR-V module (Vulkan's: its magic, then its instructions up to its last `OpFunctionEnd`, at any byte of any
file, an exe's constant arrays too), and translates each one to WGSL for the GPU back end: `<digest>.wgsl` and
`<digest>.json`, named by the container's own digest (its bytes 4 to 20, in hex) or a module's (the first 16 bytes of
the SHA-256 of its bytes, in hex), in `shaders/` in the folder of the app's exe. They are a layer of their own,
`shaders`, with what the [warm-up](#warm-up) compiled, never part of the tree digest. A place that holds none of the
app's files is an error; a container of a stage WebGPU does not have (a geometry, hull or domain shader) is left out, and a geometry shader that
can be drawn is translated by the host ([shaders.md](shaders.md#a-geometry-shader-of-points), [and](shaders.md#a-geometry-shader-that-passes-a-triangle-on), [and](shaders.md#a-geometry-shader-that-makes-triangles)).
Any other shader that has no translation stops the build, unless `[shaders] without` names its digest: the recipe then says
that the app does not use it. A digest that none of the files has is an error too.
`pisco` translates with `tools/shader-prep.mjs` (docs/ezengine.md#the-shaders-sh), and keeps the result by the
files' sha256 and the tools'. What a DXBC shader's translation is: [shaders.md](shaders.md).

`[shaders] pipelines` names a file of the recipe's folder: a [record of the pipelines](shaders.md#the-pipelines-record)
a run of the app drew and dispatched with (`node tools/run-chrome.mjs` with `PIPELINES=<file>` writes one; the page keeps one of
each app's runs in its own storage). It goes into the same layer as `shaders/pipelines.txt`, beside the
translations. It holds shader digests and pipeline state only. A host may make its pipelines when the app starts,
before the app asks for them; one whose shaders are not in the image is made once the app has made its shaders
(Direct3D 11's vertex and pixel shaders), and passed over if it never does. `node tools/pipelines-record.mjs
<record>... --shaders <folder>` makes one record of several runs' and names the shaders it needs that the folder has no
translation of. A page gives its record out as a download when asked in its console (`swSavePipelines()`). A Direct3D 9 app's has another
form ([shaders.md](shaders.md#direct3d-9s-record)), and `node tools/d3d9-record.mjs <log>...` writes it.

Each form has one reader. The page reads its own when the app sends its first pipeline state, and only Direct3D 11,
Direct3D 12 and Vulkan send one: the runtimes of `base/windows-x64` and `base/xbox-series`, and the `d3d11` library
of `base/windows-x86`. The `d3d9` library of `base/windows-x86` reads Direct3D 9's. Either Windows base's `opengl32` draws
through the same records as Direct3D 9, sends no pipeline state and reads no record. A record that nothing reads is
shipped for nothing, and every pipeline is still made at its draw. So a builder must refuse a recipe whose file is:

- Direct3D 9's record, when the recipe's base is not `base/windows-x86` or its `libraries` have no `d3d9`;
- the page's record, when the recipe's base is `base/windows-x86` and its `libraries` have no `d3d11`, or when its
  base is any other than `base/windows-x64` and `base/xbox-series`;
- Direct3D 9's record whose first line has anything but the four sizes after `pisco d3d9 pipelines 1`.

A recipe with both `d3d9` and `d3d11` may draw with either (BioShock Remastered asks Direct3D 9 about the adapter
and draws with Direct3D 11), so either form is taken there. The sizes themselves are the runtime's to judge: it
leaves a record of another version out and says so in its log.

`[shaders] pipeline_wait` is how long a frame may take, in milliseconds from the last frame shown, while the page
waits for the pipelines its draws need. Past it, a draw whose pipeline is not made yet is not drawn: that frame
misses it, and the pipeline is drawn with once it is made. 0: a frame never waits for one. Without the key a frame
waits for all of them, as long as they take. It is for an app that must keep its frames short more than whole; it
goes into the image's config (`run.pipeline_wait`), and a host may take another policy when its user asks for one
(the page's `&pipelines=`, docs/player.md).

```toml
[shaders]
pipelines = "pipelines.txt"   # written by a run: PIPELINES=pipelines.txt node tools/run-chrome.mjs <image>
pipeline_wait = 30            # a frame waits for pipelines until 30 ms after the last one, then draws without them
```

A shader with no translation in the image (one the app compiles at run time) is not an error. A host translates a
DXBC one itself, from the bytes the pipeline state record carries ([host.md](host.md#rings)); the result must be what
the builder would have written. A DXIL or SPIR-V one without a translation draws nothing.

A SPIR-V module's translation binds as a DXIL one does, so that a host resolves it against a root signature the same
way. A descriptor (set s, binding b) is (space s, register b) of its type's class, at `@binding(b + 100 * s)` of the
class's group: a uniform buffer `cbv` in `@group(0)`; a sampled image, uniform texel buffer or input attachment `srv` in
`@group(1)`; a sampler `sampler` in `@group(2)`; a storage buffer, storage image or storage texel buffer `uav` in
`@group(3)`. A combined image sampler is an `srv` and a `sampler` at the same (s, b). Sets 0 to 8 and bindings 0 to 99
fit. Push constants are root constants at space 9, register 0 (`cbv`), read as `var<storage, read>` at `@group(0)
@binding(900)` (their offsets are std430's). The builder's `tools/shader-prep.mjs` prepares a module with spirv-opt
(combined image samplers split, spec constant operations folded) and its own steps (`web/gpu/spirv-prep.js`), then naga.
A spec constant stays a WGSL override `@id(<constant id>)`, which a pipeline's specialization sets; one naga cannot keep
(an array length, the workgroup size, an operand of an `OpSpecConstantOp` that is not a 32-bit scalar operation) is
frozen at its default. An `OpSpecConstantOp` of 32-bit scalars stays an override without `@id`, initialised from the
others, so it follows the specialization. An input attachment is a 2D texture (multisampled where it was) that the
shader loads at its pixel's position. A uniform texel buffer is a read-only storage buffer of 32-bit words that the
shader decodes by the format the override `pisco_texel_<n>_format` says (a DXGI format, default 28,
`R8G8B8A8_UNORM`), which a host sets from the view bound there ([host.md](host.md#rings)). An array of N images or
samplers is N bindings at registers b to b + N - 1: the first at the array's own `@binding`, the others at
`@binding(901)` and up of the group, in order. The vertex position's
y is multiplied by the override `pisco_ysign` (-1: Vulkan's y down; +1 for a pipeline drawn with a negative-height
viewport). The JSON says, beside `stage`, `inputs` (`{semantic: "LOC", index, location}`: a vertex input by its
location), `resources` (`{kind, space, register, count, resourceKind, group, binding}`, `push: true` for push
constants, `readonly: true` for a storage buffer no stage of the module writes, `texel: "<override>"` for a uniform
texel buffer; only those an entry point uses) and `workgroup`: `spirv: 1`; `entry` (the first entry point's WGSL name) and
`entries` (`{name, stage, wgsl}`: each one's SPIR-V name, stage, WGSL name); `specs` (`{id, type, bits}`: those kept as
overrides, their defaults' bits); `frozen` (the same, for those frozen); `ysign` (a vertex shader: `"pisco_ysign"`);
`notes` (what was changed for naga: `isnan`, `isinf`, `pointsize`, `std140 arrays (<n>)`, `every spec constant
frozen`, `structs that start past 0 (<n>)`, `input attachments (<n> reads)`, `texel buffers (<n>)`, `arrays of images
(<n>)`, and for Chrome: `<n> workgroup atomic loads uniform`, an `atomicLoad` of a workgroup atomic whose value decides
whether a barrier runs made a `workgroupUniformLoad`).
