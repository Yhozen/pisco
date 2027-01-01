# Images

An image is what a builder makes from a recipe and its inputs, and what a host runs: a folder in the
[OCI image layout](https://github.com/opencontainers/image-spec/blob/main/image-layout.md), with one manifest whose
config and layers have PISCO's own media types.

```
oci-layout                {"imageLayoutVersion":"1.0.0"}
index.json                an image index with one manifest; its annotation org.opencontainers.image.ref.name is the app's name
blobs/sha256/<digest>     the manifest, the config and the layers, each named by its sha256
```

A host must check every blob it reads against its digest. One exception: a file layer of more than 1 GiB in a
folder on the host's own disk, written there by a builder or by a pull that checked it, a host may read without
reading it through first, by the offsets of the files the app asks for (an app of 22 GB starts at once). A host that
serves such a layer's files to a page still gives each one's sha256 in `drive.json`, and the page checks them
([An image over HTTP](#an-image-over-http)).

## Media types

| Media type | What it is |
|---|---|
| `application/vnd.oci.image.manifest.v1+json` | the manifest (OCI's), with `artifactType` below |
| `application/vnd.pisco.app.v1` | the manifest's `artifactType`: a PISCO app |
| `application/vnd.pisco.app.config.v1+json` | the config ([below](#the-config)) |
| `application/vnd.pisco.layer.v1.tar` | a file layer: an uncompressed tar of files on the app's drive |
| `application/vnd.pisco.module.v1.wasm` | a module: compiled code a host runs (WebAssembly) |

A host must refuse an `artifactType` it does not know.

## The manifest

`schemaVersion` 2, `mediaType` OCI's, `artifactType`, `config`, `layers` and the annotations
`org.opencontainers.image.title` (the app's `name`) and `org.pisco.base` (the base, `base/<name>:<version>`).

### Annotations

A publisher may add annotations to the manifest; they change its digest, not the config, the layers or the tree
digest. The official images ([distribution.md](distribution.md#the-official-images)) have, from `parts.toml`
([catalogue.md](catalogue.md#parts)):

| Annotation | Value |
|---|---|
| `org.opencontainers.image.source` | the repository its recipe and build scripts are in |
| `org.opencontainers.image.revision` | the commit it was built from |
| `org.opencontainers.image.version` | the version of the `pisco` that built it |
| `org.opencontainers.image.licenses` | its parts' licences, one SPDX expression |
| `org.opencontainers.image.url` | its entry in the catalogue |
| `org.pisco.parts` | its parts as a JSON list: each `title`, `version`, `licence`, and its source (`url` and `sha256`, `git` and `commit` or `tag`, or `url` and `ours` for this repository's files) |

A host must not need any of them to run the image.

### Layers

Each layer has the annotation `org.pisco.layer.role`, and `org.opencontainers.image.title`:

<!-- roles -->
| Role | Media type | Holds | Shared |
|---|---|---|---|
| `base` | layer | the base's drive ([base.md](base.md)): its folders, files and the placeholders of the DLLs it answers for | by every app FROM the base |
| `library` | layer | one per library the recipe names: a placeholder for each DLL it answers for | by every app that names it |
| `app` | layer | the app's files: what the recipe's extract steps and `[files]` placed | never (below) |
| `shaders` | layer | what the warm-up compiled ([recipe.md](recipe.md#warm-up)), the shaders translated from the app's own files and the record of pipelines a recipe ships ([recipe.md](recipe.md#shaders)), in `shaders/` in the folder of the app's exe | never (below) |
| `module` | module | the module a host starts the app in | never (below) |
| `program` | module | a module of one more program (a Linux app's), named in the config | never (below) |
<!-- /roles -->

File layers come first, in the order of the table; `module` is the first module. A layer that is never shared has
the annotation `org.pisco.local-only` = `"true"`: it is made from the user's own files, and must not be published
([distribution.md](distribution.md#what-may-be-published)). The app's own layers (`app`, `shaders`, `module`,
`program`) are local-only unless every input of the recipe is `built_by`: then the app is made from the
repository's own sources, and may be pushed to a registry as a whole.

## Files

The file layers stacked, lowest first, are the app's drive. A later layer's file replaces an earlier one's, and an
entry `.wh.<name>` removes `<name>` from the layers below (OCI's whiteouts).

A layer is a tar (ustar, with a pax `path` record for a name ustar cannot hold) of entries whose paths are relative to
the drive's root (`C:\` on the Windows platforms, `/` on the others), `/`-separated, without `.` or `..`. A builder
must write them so that the same files give the same bytes: entries sorted by path, a folder before what it holds,
uid and gid 0, no other records. Layers are not compressed, so a host may read a file at its offset in the
blob.

A file's mtime (seconds since 1970, in the ustar field) is the time a `zip` step's archive gives it: its NTFS extra
field's (`0x000a`, tag 1, a FILETIME, whole seconds), else its extended timestamp's (`0x5455`), else its DOS date and
time read as UTC. Every other entry has mtime 0: folders, links, a `copy` step's files (a user's own copies, whose
times differ from one user to another), `[files]`, and what the builder makes itself. A zip's times are part of the
input, so the same inputs still give the same layer. A host gives the app a file's time when it is not 0
([host.md](host.md): `mtime`); for the others the runtime answers a fixed time. Some apps need the real one: ezEngine
compares its shader cache's sources' times with those it was built with.

How the drive behaves is the platform's:

| | Windows platforms, Xbox Series | Linux, PS5 |
|---|---|---|
| names | matched without regard to case (ASCII); a name keeps its case | matched exactly |
| modes | none: folders are 0755, files 0644 in the tar | a file is executable (0755) or not (0644) |
| links | none | symbolic links (tar type `2`), their target as written |

Two names on a Windows drive that differ only by case are one name: a builder should warn of them, and which one a
host finds is not said.

## The tree digest

The digest of a file tree, the same whatever wrote it (a builder's layer, a folder on a disk):

1. one line for each entry: `<type>\t<data>\t<path>\n`, where `<path>` is as in a layer (no leading `/`);
   - a folder: type `d`, data `-`;
   - a file: type `f` (or `x` when it is executable, on a platform with modes), data its sha256 in hex;
   - a symbolic link: type `l`, data its target;
2. the lines sorted by `<path>`, byte by byte;
3. the sha256 of them all, one after the other: written `sha256:<hex>`.

A path with a tab or a line break has no tree digest; a builder must refuse it. The tree digest of the `app` layer
is the config's `tree.digest`, and is what a recipe's lock holds: two conforming builders must make the same one.
A file's time is not in it: a lock made before files had times still holds.

## The config

A JSON document, written with sorted keys and no white space, that depends only on what the image was built from.
[config.schema.json](config.schema.json) is its JSON Schema; every image a test builds is checked against it.

<!-- config -->
| Field | Means |
|---|---|
| `schema` | 1 |
| `name` | the app's name, the recipe's `name` |
| `about` | the recipe's `[about]`: `display_name`, `version`, `revision` (each may be null) |
| `platform` | the base's platform: `windows-x86`, `windows-x64`, `xbox-series`, `linux-x64`, `ps5`, `dos`, `atari-2600`, `atari-800xl`, `react-native`, `dotnet` |
| `base` | `base/<name>:<version>` |
| `architecture` | OCI's name of the CPU: `386`, `amd64`, `6502` (not OCI's: the Atari 2600's and 800XL's CPU), `wasm` (a React Native or a .NET app: its code is no machine's) |
| `os` | the system the base imitates: `windows`, `linux`, `ps5`, `dos`, `atari2600`, `atari800xl`, `react-native`, `dotnet` |
| `abi` | the host interface the modules are built for: `pisco.host/0` ([host.md](host.md)) |
| `run` | `exe`, `args`, and the platform's own: `display`; `env`, a DOS app's `run.env` (absent without it); `blaster`, a DOS app's sound card (absent without the recipe's); `pipeline_wait`, the recipe's `[shaders] pipeline_wait` (null without it); `cwd`, the recipe's `run.cwd`, when it has one (the host sets `SW_CWD` to it); `steam_app`, for an app with the library `steam` only: the Steam app its host asks the local Steam client about ([host.md](host.md#steam)), from the recipe's pinned input; `native`, the recipe's `run.native`, when it has one: the arguments on a native host; `starts`, the recipe's [`run.starts`](recipe.md#starts), when it has some: each `{ id, title, args, needs }` |
| `libraries` | the libraries the recipe names |
| `dll` | the recipe's `builtin` DLLs |
| `registry` | the registry the app sees: the base's and the recipe's, as `{ key, name, type: dword \| sz, value }`, sorted |
| `cpu` | `features`: the virtual CPU's |
| `tree` | `digest`: the `app` layer's tree digest; `files`: how many files it has |
| `source` | what the app was made from: the first input's `sha256` and the first step's `extract` kind, the `added` files (path and sha256), and, when a `cab` step reads an input of its own, `inputs`: the sha256 of each by its `id` |
| `guest` | `bits` (32 or 64) and `image` (the lowest and highest address of the app's code, hex): what a host needs to lay out memory; `memory64`: `true` when the module imports a 64-bit memory (Memory64, up to 16 GiB: [host.md](host.md)), absent for a 32-bit one; null when nothing of the app is machine code (a React Native or a .NET app) |
| `imports` | the functions the app imports (`dll!name`), for a census |
| `permissions` | what the app may be given beyond its drive ([recipe.md](recipe.md#permissions)): `network`; null for none |
| `programs` | a Linux app's programs: each path and the digest of the module that holds it |
| `build` | how this builder made it (tool versions, its keys); free for each builder |
<!-- /config -->

A host must ignore `build`, and may ignore `imports`. Arguments given when an image is run replace `run.args`, as a
container's command replaces its image's.

## An image over HTTP

A page cannot read a registry (ghcr.io asks for a token and sends no CORS headers), and a file read out of a tar
layer by its offset can be neither compressed nor shared between versions. So an image a page runs is exported to
plain files, each file of its drive stored once under its sha256 (`tools/web-export.mjs` writes this tree; `pisco`'s
local server and the hosted site serve it):

```
/images/<app>/<version>/index.json          the image's index.json, as in its layout
/images/<app>/<version>/blobs/sha256/<d>    the manifest, the config and the modules (not the file layers)
/images/<app>/<version>/drive.json          the file layers stacked (below)
/files/sha256/<hex>                         a file by the sha256 of its bytes, once: a drive's, or the page builder's
/play/<version>/                            the page of that version of pisco, which runs ?app=<app>
/play/<version>/builder.json                the builder in a page of that version: its parts (below)
/play/<version>/builder/                    its page and its workers, which read ../builder.json
```

`<version>` is the version of `pisco` that built the image, and the page of the same version runs it: the host
interface is version 0 ([host.md](host.md)), so a page runs only images of its own version. The files are at
`../../../files/sha256/` from the image's folder; a server need know nothing of images to serve the tree.
The page also plays the same tree kept in its origin's OPFS, below `pisco-build/` (`?app=<app>&from=opfs`,
[player.md](../player.md)). There each file's size must be the one `drive.json` gives, and `index.json` is written
last. What writes there (the builder in the page, and the store, [building-in-the-page.md](../building-in-the-page.md)):

- a file the person dropped is kept as `pisco-build/inputs/sha256/<hex>`, the sha256 of its bytes;
- every file is written as `<name>.writing~` and moved to its name once closed, so a closed tab leaves no file of a
  real name half written; a `.writing~` file is never read, and is removed when found;
- a build holds the Web Lock `pisco-build` while it runs, one at a time in the origin; what removes an image or the
  builder's parts takes the same lock, and does nothing while it is held. An image removed loses its `index.json`
  first, and a file of `files/sha256/` stays while another image's `drive.json` names it.
- the builder asks `navigator.storage.persist()` when a build starts and does not wait for the answer. Until the
  browser grants it, what is kept below `pisco-build/` (the builder's parts, the cache, the apps built) can be evicted
  when the browser runs short of storage; a player given an image that was evicted ends with 125.

`drive.json` is a JSON document:

<!-- drive -->
| Field | Means |
|---|---|
| `schema` | 1 |
| `case_sensitive` | whether names on the drive are matched exactly (`true`: Linux, PS5) or without regard to case ([Files](#files)) |
| `entries` | every entry of the drive, the layers stacked and their whiteouts applied, sorted by `path` byte by byte |
<!-- /drive -->

Each entry has `path` (as in a layer: relative, `/`-separated, its case as written) and `type`: `d` a folder, `f` a
file, `x` an executable file (a platform with modes), `l` a symbolic link. A file has `sha256` (hex) and `size`,
and `mtime` (seconds since 1970) when its layer gives it one that is not 0; a link has `target`, as written. A file
larger than 64 MiB also has `pieces`: the sha256 (hex) of each MiB of it in order, the last piece what is left. A
host must refuse a `schema` it does not know. A host must check a file it reads against its `sha256`, as it checks a
blob, and the blobs against their digests; a large file it may read by ranges instead (a game's archive, read as the
app uses it), and then checks each piece it reads against its hash. A host that finds no `drive.json`
may read the layers instead (the page then reads the drive below `<image>/c/`, as `tools/serve.mjs` serves it from
an image's folder).

What a server sends:

| Path | `Cache-Control` | Compressed |
|---|---|---|
| `blobs/sha256/<d>`, `files/sha256/<hex>` | `public, max-age=31536000, immutable`: they never change; with an `ETag` (the hash will do), without which a browser does not keep a `Range` it was sent, and a `Range` with another `If-Range` answered whole (`pisco open` and `tools/serve.mjs` do; the site's Worker does not look at `If-Range` yet) | when it makes them smaller (`br` or `gzip`, as the browser asks) |
| `index.json`, `drive.json`, `builder.json`, the page | short-lived (`no-cache`): a new export replaces them | yes |

A blob or a file whose first four bytes are a WebAssembly module's (`\0asm`) is sent as `Content-Type:
application/wasm`, so that a browser can compile it as it arrives and keep its code; any other blob or file with no
extension as `application/octet-stream` (a blob that is JSON, the manifest and the config, may be sent as
`application/json`).

Every response has `Cross-Origin-Opener-Policy: same-origin`, `Cross-Origin-Embedder-Policy: require-corp` and
`Cross-Origin-Resource-Policy: same-origin`: the page needs shared memory, which needs cross-origin isolation, and
keeps an app's saves in OPFS, which belongs to the origin. The store, the page and the images are served from one
origin. A server should answer `Range` for the files (a seek in a video, a host that reads part of a file).

### The builder in a page

A release of `pisco` also publishes a builder that runs in a browser tab with nothing installed
([docs/building-in-the-page.md](../building-in-the-page.md)): `pisco` and the lifter for WebAssembly, a kit, a
sysroot and a compiler, each a file under `/files/sha256/`, listed by `/play/<version>/builder.json`. The release
attaches the same tree as `builder-<version>.tar.gz` (`tools/builder-bundle.sh` makes it). Its parts are at
`../../files/sha256/<hex>` from `builder.json`. The catalogue says when a version's builder is published
([catalogue.md](catalogue.md), `builder`). `pisco serve` does not serve it.

`builder.json` is a JSON document:

| Field | Means |
|---|---|
| `schema` | 1. A builder must refuse a `schema` it does not know |
| `pisco` | the version of `pisco` it is; the images it builds are that version's, run by `/play/<pisco>/` |
| `clang_version` | the first line of its compiler's `--version`, which the build records in every lift key and in the config's `build.clang`; a compiler that says another refuses to run |
| `compiler` | which compiler its parts carry: `clang-wasm` (clang and lld from wasi-sdk 34's own LLVM, so its images are `pisco build`'s, digest for digest). Absent: YoWASP's clang (an older bundle) |
| `apps` | the apps whose recipes its kit carries, each `{ name, inputs }`: the recipe's name and its inputs in order, each `{ id, sha256 }`, the input's `id` and the sha256s its recipe pins it by (a list; empty when it pins none) |
| `parts` | each part by name, `{ sha256, size }`: the file `/files/sha256/<sha256>` of `size` bytes |

The parts: `pisco` (`pisco.wasm`), `lifter` (`lifter.wasm`), `kit` (a tar of a kit's `bases/`, `rt/`,
`apis/i686/`, `kit.json` and `recipes/<app>/` for each of `apps`, as they are at the release's tag), `sysroot` (a tar
of the C part of wasi-sdk 34's `wasm32-wasip1-threads` sysroot, at wasi-sdk's own paths; with `clang-wasm`, also
wasi-sdk's `bin/clang.cfg` and clang's own headers, `lib/clang/23/include`), and the compiler's: with `clang-wasm`,
`clang`, one WebAssembly module, run as a WASI command with `argv[0]` `/wasi-sdk/bin/clang` (or `/wasi-sdk/bin/wasm-ld`
for the link); without, YoWASP's clang, `clang.js` and its modules `clang.core` to `clang.core4`, and
`clang.resources` (a tar of clang's own headers). `licenses` is a tar of the licence texts of what the other parts
carry of others' work, a folder each (`<who>/<file>`: wasi-libc's, compiler-rt's, and the compiler's: LLVM's for
clang, lld and the libc++ linked into clang-wasm, or YoWASP's): a builder does not read it. A builder must check
each part it uses against its sha256 first. The recipes in the kit are the official ones `tools/in-tab.mjs` names
(the catalogue's `in_tab`), and `hello32`, which the tests build.
