# Distribution

How apps get to someone who does not have this repository: what may be published, where recipes are kept, how an app
is named, and registries.

## What may be published

A recipe names a product and the sha256 of the files it is made from, and holds none of their bytes. **The user
brings their own copy**: the installer they bought, the folder they installed. A recipe, its lock and its sessions
may be published wherever recipes are kept. What is built from the user's files may not, because it is those
files: the `app` layer, the `shaders` layer, and the modules (the app's code, translated). An image marks them
`org.pisco.local-only` ([image.md](image.md#files)), and a builder or a store must not send them anywhere.

A recipe may also say where the file is given away by its publisher (`url`, with its `sha256` and `size`:
[recipe.md](recipe.md#inputs)). The user's machine fetches it from there, as an AUR package's `source=()` is fetched
and checked against its `sha256sums=()`. **No copy of an input is ever kept by this repository or its registries**,
and nothing built from one is published: a `url` is the publisher's own download or one the publisher allows,
never a copy of ours.

This is how the AUR, Lutris and Flathub's `extra-data` work with programs that cannot be redistributed: what is
shared is how to install them, not them. An app whose inputs are all `built_by` (made from the source's own code:
the hellos, fastfetch, cowsay, Linux, Doom with Freedoom) has no layer of the user's, and may be published whole, in
a registry (below).

## Sources

A **source** is a git repository with a `recipes/` folder, each recipe in `recipes/<name>/` (its `name`'s folder),
with its lock and sessions beside it. This repository is one.

- **The official source** is this repository's `recipes/`: a checkout's, or, for a builder that has none, the
  repository's (`source` in `packaging/registry.toml`) at the tag of the builder's release (`v<version>`). Its recipes are reviewed in the pull request that adds
  them, and are checked by its tests (`tests/run.sh spec`, the lock, the levels in [status.md](../status.md#levels)).
- **Any other git repository is a third party's.** No one needs to register it: a name leads to it directly, as
  skills.sh names a skill by `owner/repo`, or through a namespace, as shadcn's registries do: one the user gives
  it, or one listed in this repository's `sources.toml` ([below](#listed-sources)).

A recipe is read at one commit of its source. A builder must record which commit (below) and should let the user
choose it (`pisco install ... --rev <commit | branch | tag>`). Bases never come from a source: a recipe names one
(`from`) and the builder's own base is used, so a source can change what an app is made from, but not what runs
it.

### Listed sources

`sources.toml` at the root of this repository lists third parties' sources by namespace, as shadcn's registry
directory lists registries:

```toml
[sources]
"@ns" = "https://github.com/<owner>/<repository>.git"
```

A source is listed by a pull request that adds its line. Then `@ns/<app>` leads to it with no `pisco source add`:
the builder carries the list (`pisco`'s kit does). The user's own namespaces win over listed ones, name by name.
**Listed is not reviewed.** A listed source is still a third party's. Its recipes are read under the rules below,
and the builder says whose recipe it is before it uses the user's files. Listing gives a short name, not trust.

### Third-party recipes

A recipe of a source other than the official one must be refused when:

- an input is `built_by`: that runs a script of the source's on the user's machine. A third party's inputs are the
  user's files, known by their sha256;
- an input's `file`, or `warmup.session`, leads outside the recipe's folder (`/`, `\`, `..`): an input is looked
  for by its plain file name;
- it is not in the folder of its `name`.

A builder must say that a recipe is a third party's before it uses the user's files. Everything else a recipe may
say holds as for any recipe: it is read strictly, and it runs no code ([README.md](README.md)).

## Names

An app is installed by a **name** that leads to a recipe:

| Name | The recipe |
|---|---|
| `<app>` | `recipes/<app>/` of the official source (a checkout's, or the official repository's at `v<version>`) |
| `<owner>/<repo>/<app>` | `recipes/<app>/` of `https://github.com/<owner>/<repo>` |
| `@<ns>/<app>` | `recipes/<app>/` of the git repository the user named `@<ns>` (`pisco source add @<ns> <git url>`), or else the one `sources.toml` lists as `@<ns>` ([listed sources](#listed-sources)) |
| `<git url>#<app>` | `recipes/<app>/` of any git repository |
| a folder | the recipe in that folder (`recipe.toml`) |

`<app>` and `<ns>` are lower-case letters, digits and `-`, as a recipe's `name` is ([recipe.md](recipe.md)). Once
installed, the app is known by its `name` alone, whatever name led to it; a second install of that `name` replaces
the first, and keeps what the app saved.

An installed image's entry in `index.json` says where its recipe came from, as `org.pisco.source`: `official` (a
checkout's `recipes/`), `dir:<the folder>`, `git:<url>#<app>@<commit>` (the official repository's too, without a
checkout), or `oci:<reference>@<digest>` (pulled from a registry, below).

## Installing an app

One command installs any app, by one of three paths, chosen by the recipe's inputs. This is Arch's split: binary
repositories for what the project builds, the AUR for the rest.

| The app's inputs | `pisco install <name>` | What this repository hosts |
|---|---|---|
| all `built_by` (made from this repository's sources) | pulls the official image ([below](#the-official-images)) | the image |
| files their publisher gives away (`url` and `sha256`) | fetches each from its publisher, checks it, builds the app on the user's machine | the recipe only |
| files the user owns | asks for each (`--input <id>=<path>`), checks it, builds the app on the user's machine | the recipe only |

In a checkout, an app of the first row is built from the checkout's sources, as any other, unless the user asks for
the official image (`pisco install <app> --pull`). `--pull` of an app of another row is refused: it is never pulled.

## Registries

An image may be pushed to, and pulled from, any registry that speaks OCI's
[distribution API](https://github.com/opencontainers/distribution-spec): its manifest under a tag, its config and
layers as blobs. ghcr.io is where this repository's are kept (`ghcr.io/<owner>/<repository>:<tag>`).

- A builder or store must refuse to push an image with a layer marked `org.pisco.local-only`, and a host must refuse
  to pull one.
- A pull checks every blob against its digest, and the manifest's `artifactType` (an app,
  [image.md](image.md#media-types)). A manifest may be named by its digest (`@sha256:<hex>`), which then must be the
  digest of what the registry gives.
- A pulled app is installed by the `name` its manifest says (`org.opencontainers.image.title`) unless the user gives
  another, and its `org.pisco.source` is `oci:<reference>@<manifest digest>`.

### The official images

The official source's apps whose inputs are all `built_by` are published by this repository, at the place
`packaging/registry.toml` names (`images`: `ghcr.io/yhozen/pisco` today; `PISCO_REGISTRY` says another): an app as
`<images>/<app>:<version>` and `<images>/<app>:latest`, where `<version>` is the version of the `pisco` that built it.
An image is tagged with the builder's version, not the app's, because the host interface is still `pisco.host/0`
([host.md](host.md)): an image and the host that runs it change together. The same file lists the official recipes
whose inputs are all `built_by` and that are not published, each with why (`[unpublished]`). Each published app's
parts, their licences and the exact sources they are built from are in `parts.toml` ([catalogue.md](catalogue.md#parts)),
on the image as annotations ([image.md](image.md#annotations)) and in its catalogue entry; an app that `parts.toml`
does not have in full is not published. Nothing made from an
input that is not `built_by` is published there, whoever made it.

A pulled module is code someone else compiled: a host runs it as it runs any app, in its sandbox, for the host
interface version its config says ([host.md](host.md)).
