# Images

An image is what a builder makes from a recipe and its inputs, and what a host runs: a folder in the
[OCI image layout](https://github.com/opencontainers/image-spec/blob/main/image-layout.md), with one manifest whose
config and layers have PISCO's own media types.

```
oci-layout                {"imageLayoutVersion":"1.0.0"}
index.json                an image index with one manifest; its annotation org.opencontainers.image.ref.name is the app's name
blobs/sha256/<digest>     the manifest, the config and the layers, each named by its sha256
```

A host must check every blob it reads against its digest.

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
| `shaders` | layer | what the warm-up compiled ([recipe.md](recipe.md#warm-up)) and the shaders translated from the app's own files ([recipe.md](recipe.md#shaders)), in `shaders/` in the folder of the app's exe | never (below) |
| `module` | module | the module a host starts the app in | never (below) |
| `program` | module | a module of one more program (a Linux app's, a machine's), named in the config | never (below) |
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

| | Windows platforms, Xbox Series | Linux, the machine, PS5 |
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
| `platform` | the base's platform: `windows-x86`, `windows-x64`, `xbox-series`, `linux-x64`, `microvm-x64`, `ps5`, `dos`, `atari-2600`, `atari-800xl`, `react-native` |
| `base` | `base/<name>:<version>` |
| `architecture` | OCI's name of the CPU: `386`, `amd64`, `6502` (not OCI's: the Atari 2600's and 800XL's CPU), `wasm` (a React Native app: its code is no machine's) |
| `os` | the system the base imitates: `windows`, `linux`, `microvm`, `ps5`, `dos`, `atari2600`, `atari800xl`, `react-native` |
| `abi` | the host interface the modules are built for: `pisco.host/0` ([host.md](host.md)) |
| `run` | `exe` (for the machine: the kernel), `args`, and the platform's own: `display`; `initrd`, `cmdline` |
| `libraries` | the libraries the recipe names |
| `dll` | the recipe's `builtin` DLLs |
| `registry` | the registry the app sees: the base's and the recipe's, as `{ key, name, type: dword \| sz, value }`, sorted |
| `cpu` | `features`: the virtual CPU's |
| `tree` | `digest`: the `app` layer's tree digest; `files`: how many files it has |
| `source` | what the app was made from: the first input's `sha256` and the first step's `extract` kind, the `added` files (path and sha256) |
| `guest` | `bits` (32 or 64) and `image` (the lowest and highest address of the app's code, hex): what a host needs to lay out memory; `memory64`: `true` when the module imports a 64-bit memory (Memory64, up to 16 GiB: [host.md](host.md)), absent for a 32-bit one; null when nothing of the app is machine code (a React Native app) |
| `imports` | the functions the app imports (`dll!name`), for a census |
| `permissions` | what the app may be given beyond its drive ([recipe.md](recipe.md#permissions)): `network`; null for none |
| `programs` | a Linux app's programs: each path and the digest of the module that holds it |
| `side` | the machine's programs in modules of their own: each name and its module's digest |
| `lifted` | the machine's programs lifted ahead of time: the key of the image the machine takes of each (the sha256 of each loadable segment's address and of its segments that are not written, less the ELF and program headers: web/side.mjs imageKeyParts), and its module's digest |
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
/files/sha256/<hex>                         every file of every drive, once, named by the sha256 of its bytes
/play/<version>/                            the page of that version of pisco, which runs ?app=<app>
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

`drive.json` is a JSON document:

<!-- drive -->
| Field | Means |
|---|---|
| `schema` | 1 |
| `case_sensitive` | whether names on the drive are matched exactly (`true`: Linux, the machine, PS5) or without regard to case ([Files](#files)) |
| `entries` | every entry of the drive, the layers stacked and their whiteouts applied, sorted by `path` byte by byte |
<!-- /drive -->

Each entry has `path` (as in a layer: relative, `/`-separated, its case as written) and `type`: `d` a folder, `f` a
file, `x` an executable file (a platform with modes), `l` a symbolic link. A file has `sha256` (hex) and `size`,
and `mtime` (seconds since 1970) when its layer gives it one that is not 0; a link has `target`, as written. A file
larger than 64 MiB also has `pieces`: the sha256 (hex) of each MiB of it in order, the last piece what is left. A
host must refuse a `schema` it does not know. A host must check a file it reads against its `sha256`, as it checks a
blob, and the blobs against their digests; a large file it may read by ranges instead (a machine's disk, read as the
guest uses it), and then checks each piece it reads against its hash. A host that finds no `drive.json`
may read the layers instead (the page then reads the drive below `<image>/c/`, as `tools/serve.mjs` serves it from
an image's folder).

What a server sends:

| Path | `Cache-Control` | Compressed |
|---|---|---|
| `blobs/sha256/<d>`, `files/sha256/<hex>` | `public, max-age=31536000, immutable`: they never change | when it makes them smaller (`br` or `gzip`, as the browser asks) |
| `index.json`, `drive.json`, the page | short-lived (`no-cache`): a new export replaces them | yes |

Every response has `Cross-Origin-Opener-Policy: same-origin`, `Cross-Origin-Embedder-Policy: require-corp` and
`Cross-Origin-Resource-Policy: same-origin`: the page needs shared memory, which needs cross-origin isolation, and
keeps an app's saves in OPFS, which belongs to the origin. The store, the page and the images are served from one
origin. A server should answer `Range` for the files (a seek in a video, a host that reads part of a file).
