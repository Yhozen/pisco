# The catalogue

The catalogue is the list of apps a person can install, and what is known of each: what it needs, how far it is
checked, what its image is made of. It is one file, `index.json`, beside a page, `index.html`, both written by
`tools/catalogue.mjs` from the official recipes, the listed sources ([distribution.md](distribution.md#listed-sources))
and the files named below. `pisco search` reads `index.json` when it has no checkout; a store reads it to draw its
pages. Its JSON Schema is [catalogue.schema.json](catalogue.schema.json).

## Where

| Address | For | Written |
|---|---|---|
| `https://pisco.rccpr.tech/catalogue/index.json` (and `index.html`) | `pisco` after 0.2.x (`catalogue` in `packaging/registry.toml`), the store | by `.github/workflows/catalogue.yml` into `out/site/catalogue/`, and put on the site by it (`cloud/`: `pnpm put`) unless `PISCO_CLOUD_DEPLOY` is `false` |
| `https://yhozen.github.io/pisco/catalogue/index.json` | `pisco` 0.2.x, whose kits name it | **frozen**: the file `pisco` 0.2.0's release left there. Nothing writes it again; it lists 0.2.0's images, which are the ones 0.2.x runs |

`PISCO_CATALOGUE` gives `pisco` another URL or a file. `tools/catalogue.mjs --out <dir>` writes the two files into
`<dir>`; the site's folder is `out/site/`, laid out as the site is (`catalogue/` today).

## `index.json`, schema 1

A reader must refuse a `schema` it does not know, and must ignore a field it does not know: fields are added within
schema 1, and none is removed or changes its meaning. `pisco` 0.2.0 reads `schema`, and each app's `name`,
`display_name`, `base` and `install`.

| Field | Means |
|---|---|
| `schema` | 1 |
| `pisco` | the version of the `pisco` that wrote it; the images it names are that version's |
| `images` | where the official images are (`<images>/<app>:<pisco>`) |
| `builder` | added: the [builder in a page](image.md#the-builder-in-a-page) of this version, `{ pisco, bytes }`, present only once the site has its `/play/<pisco>/builder.json` (`tools/catalogue.mjs --builder <tree>`). `bytes`: what a first build fetches, every part as the site sends it to a browser that takes gzip (its gzip copy where the site keeps one), not the parts' raw sizes |
| `apps` | one entry per app, below |
| `builder` | added, from BP3 on ([building-in-the-page.md](../building-in-the-page.md#bp3-published-per-release)): the builder in the page this site publishes, `{ pisco, bytes }`: the version whose `/play/<pisco>/builder.json` and `builder/` are there, and the bytes a first build fetches (its parts as sent, with gzip). Absent or null where none is published: the store then offers no build in a tab |
| `without_recipe` | added: apps that run but have no recipe yet (none today: Daggerfall, the PS5 demo and Stockfish have recipes now): each a [listing](#listings), with `app`, `base`, `platform`, `state` (how far it runs), `why` (why there is no recipe) and `needs_gpu`. `pisco install` cannot install them, so they are not in `apps` |

Each app:

<!-- catalogue-app -->
| Field | Means |
|---|---|
| `name` | the name `pisco install` takes: `<app>`, or `@<ns>/<app>` for a listed source's |
| `app` | the recipe's `name` |
| `source` | `official`, or `git:<url>@<commit>` for a listed source's |
| `display_name` | the recipe's `[about] display_name`, or null |
| `version` | the recipe's `[about] version`, or null |
| `base` | the recipe's `from` |
| `platform` | the base's platform |
| `needs` | how it is installed: `pull` (the official image), `publisher` (its files fetched from their publisher, built on the person's machine), `yours` (the person's own files), `checkout` (built only in a checkout of the repository) |
| `image` | for `pull`: the image's reference; null otherwise |
| `unpublished` | why an app whose inputs are all `built_by` is not published (`packaging/registry.toml`), or null |
| `level` | how far it is checked ([status.md](../status.md#levels)), or null |
| `inputs` | each input: `id`, `kind` (`file`, `folder`), `file`, `how` (`built`, `publisher`, `yours`), `sha256` (a list, or null), `unpinned`, `url` (a list), `size`, `where`, and (added) `steam`: the recipe's [`[input.steam]`](recipe.md#steam), `{ app, depot, manifest, path }` (`depot` and `manifest` null when it has none), or null |
| `install` | the command that installs it, or null. An input the person gives is an `--input` in it, unless Steam ships it: `pisco` finds that one in the person's Steam libraries |
| `parts` | added: what its image holds, for an app made from this repository's sources ([below](#parts)) |
| `licences` | added: its parts' licences as one SPDX expression |
| `type` | added: its [listing](#listings)'s |
| `title` | added: its [listing](#listings)'s |
| `subtitle` | added: its [listing](#listings)'s, or null when it has none |
| `year` | added: its [listing](#listings)'s, or null when it has none |
| `maker` | added: its [listing](#listings)'s |
| `publisher` | added: its [listing](#listings)'s, or null when it has none |
| `blurb` | added: its [listing](#listings)'s |
| `about` | added: its listing's, as a list of paragraphs |
| `devices` | added: its [listing](#listings)'s |
| `controls` | added: its listing's, each `{ keys, does }` |
| `saves` | added: its [listing](#listings)'s, or null when it has none |
| `get` | added: its listing's `[get.<input>]`, each `{ how, page }` (`page` null when there is none), or null |
| `build` | added: its listing's `[build]`, or null |
| `touch` | added, experimental: its listing's [`[touch]`](#touch), `{ pad: [{ control, label }] }`, or null when it has none |
| `card` | added: its listing's [`[card]`](#card), `{ colours: [a, b], ink, motif, face }`, or null when it has none |
| `needs_gpu` | added, derived: whether it draws, so a page can say what is missing before it fetches anything (the player's `needs=webgpu`, [docs/player.md](../player.md)). Decided as the player decides it from the config (`web/image.mjs`: a Windows app draws when it has a `run.display`; a Linux app or a machine's does not; the consoles', the PS5's, DOS's and the Ataris' always do) |
| `in_tab` | added, derived: whether the [builder in a page](image.md#the-builder-in-a-page) builds it, so that a store can offer to build it in the browser with nothing installed. True for an official recipe whose inputs are all files the person drops, each pinned by `sha256` (none `built_by`, `unpinned`, a folder, or only from Steam), on a base the bundle carries (`windows-x86`, `windows-x64`, `ps5`, `atari-2600`, `atari-800xl`), with no `[warmup]`, no `[shaders] translate`, no `width = "wasm64"` and no `copy` step (`tools/in-tab.mjs`, which also names the recipes the bundle carries). A listed source's app is false: the bundle carries only the official recipes |
| `checked` | added, derived from [status.md](../status.md#levels): `level` (`builds`, `starts`, `plays`) apart from its `note`, the `oracle`, the `tests` (steps of `tests/run.sh`), and `date`, the day the app's row there last changed (from git; null where the history is not there) |
| `measured` | added, measured when the release ran its image ([below](#what-a-release-measures)): `date`, `machine`, `host`, `how`, `first_seconds`, `end_seconds`, `image` (the manifest's digest); null when not measured |
| `download` | added, derived from the image: what a page fetches, `bytes` and `gzip`, `files`, `file_bytes`, `module_bytes`; null when not measured |
| `media` | added: the site's paths of its `poster` and `recording`, or null |
| `in_tab` | added, derived, from BP3 on: whether the builder in the page builds it ([building-in-the-page.md](../building-in-the-page.md#what-is-decided), "The apps it builds"): a recipe of pinned, dropped files on a base the bundle has, with no `[warmup]`, no `[shaders] translate`, no `width = "wasm64"`, no `copy` steps and no folder or Steam-only input. Absent where the writer is older |
| `play` | added: a published app's link to the player on the same site, `/play/<version>/?app=<app>`, with `&needs=webgpu` when it draws and `&touch=<controls>` when its listing has [`[touch]`](#touch) ([player.md](../player.md)); null otherwise |
<!-- /catalogue-app -->

`tests/catalogue.mjs` (`tests/run.sh spec`) checks that what `tools/catalogue.mjs` writes is what the schema says,
the schema lists every field above and no other (`additionalProperties` is false, so that the writer is checked),
and `pisco search` reads the file.

## Listings

What a person reads about an app is written beside its recipe, in `recipes/<app>/listing.toml`, for a person who is
not a developer. A builder ignores it: the recipe stays what a builder reads. Every official recipe has one; a listed
source's recipe may (one that cannot be read is left out of its entry, and said). An app that runs but has no recipe
yet has its listing in `listings/<app>.toml`, with three keys more: `base`, `state` and `why`. The catalogue reads
them strictly (`tools/listing.mjs`): an unknown key, a missing one or a wrong kind is an error.

<!-- listing-keys -->
| Key | Required | Means |
|---|---|---|
| `schema` | yes | 1 |
| `type` | yes | `game`, `program` (something that prints, or a system) or `test` (ours, or a sample, there to check PISCO) |
| `title` | yes | its name, alone: "Tag" |
| `subtitle` | no | what tells it apart: "The Power of Paint", "Atari 2600" |
| `year` | no | the year it came out, when known |
| `maker` | yes | who made it |
| `publisher` | no | who gives it out, when not its maker: "DigiPen" |
| `blurb` | yes | one line, at most 120 characters |
| `about` | yes | one or two short paragraphs, blank lines between them |
| `devices` | yes | what it takes from the person: `keyboard`, `mouse`, `gamepad` (none for a program that only prints). Called `devices`, not `inputs`, because an app's `inputs` are its files |
| `controls` | no | `[keys, what they do]` pairs |
| `saves` | no | what it keeps, and where: in the browser, on the computer |
| `[get.<input>]` | for each input the person gives or that is fetched | `how`: where a person gets the file, in their words; `page`: the page for it (`https://`) |
| `[build]` | no | measured: a build from nothing on a person's machine: `seconds`, `installed_bytes`, the `machine` and the `date` |
| `[touch]` | no | experimental ([below](#touch)): `pad`, the gamepad's controls to draw on a touchscreen, `[control, label]` pairs |
| `[card]` | no | how the launcher draws its title card ([below](#card)): `colours`, `ink`, `motif`, `face` |
<!-- /listing-keys -->

Nothing in a listing is copied from a game we do not build: no picture, and no words of its maker's. What is
derived (`needs_gpu`, `checked`, and what a release measures) is never typed in a listing.

### Touch

**Experimental: `[touch]` may change at any time, without a new schema.** A reader that does not know its form
leaves it out; nothing else of a listing depends on it.

An app that takes a gamepad says which of its controls it uses, so that a player on a touchscreen draws those and
no others (Doom: two sticks and four buttons, of a gamepad's two sticks, a d-pad and twelve buttons):

```toml
[touch]
pad = [["left-stick", "Move"], ["right-stick", "Turn"], ["b", "Fire"], ["a", "Use"], ["x", "Run"], ["menu", "Menu"]]
```

- A control is one of the standard gamepad's, by these names: `left-stick`, `right-stick`, `dpad`, `a`, `b`, `x`,
  `y`, `lb`, `rb`, `lt`, `rt`, `view`, `menu`, `l3`, `r3`. Each may be given once.
- Its label is what the control does in the app, in a word: 1 to 12 characters, without a comma or a colon.
- The listing's `devices` must have `gamepad`: what is touched reaches the app as its gamepad, so the app and its
  runtime need nothing more.
- **A listing says what, not where.** The place, the size and the look of each control are the player's
  ([player.md](../player.md#touch)).

There is no key yet for an app that takes only a keyboard and a mouse.

### Card

The launcher, PISCO Play, shows no art of a game we do not build. It draws each app's title card from its listing:
two colours, the title in its ink and type, and a motif of ours.

```toml
[card]
colours = ["#123744", "#06121a"]
ink = "#ffffff"
motif = "portals"
face = "sans"
```

- `colours`: the card's gradient, from the top left to the bottom right: two colours, each `#rrggbb` in lower case.
- `ink`: the title's colour, `#rrggbb`.
- `motif`: what is drawn behind the title: `frame`, `portals`, `paint`, `rocks`, `chambers`, `moon`, `stripes`,
  `maze` or `pyramid`. `frame` is the app's own picture (its `media.poster`), for an app we build and show (Doom).
- `face`: the title's type: `sans`, `serif`, `mono`, or `wide` (upper case, spaced).

All four are required.

## What a release measures

When a release's images are published, `tools/publish.sh` runs each one, and records what it saw in the site's
folder (`out/site/`, never the repository):

- `measured/<app>/<version>.json`: the day, the machine (its processor, cores, system, memory, the Node it ran on),
  how it was run, and in seconds from the start: the first picture (Doom: its first frame drawn, on the null GPU) or,
  for a program, its first line (`first_seconds`), and its end (`end_seconds`). Today it is measured in Node
  (`pisco run`), not in a browser; `host` says so.
- What a page fetches (`download`): what `tools/web-export.mjs` writes of the image ([image.md](image.md#an-image-over-http)),
  the page itself apart: every file of its drive once (by sha256), its modules and its documents (`index.json`,
  `drive.json`, the manifest, the config), in bytes, and gzip-compressed as a server sends them (a file only when that
  makes it smaller).
- `media/<app>/<version>/`, for the apps of our own sources only: a **poster** (a frame of our own run, `poster.png`,
  or a program's output as text, `poster.txt`) and a short **recording** (20 s of the app with its sound,
  `recording.mp4`, made in headless Chrome; or a program's output with its times, `recording.cast`, an asciicast v2).
  Nothing of a game we do not build is recorded.

`.github/workflows/publish.yml` keeps each app's `out/site/` as an artifact, and attaches it to the release
(`site-<app>.tar.gz`); `.github/workflows/catalogue.yml` takes the release's into `out/site/` and writes the
catalogue with them (`tools/catalogue.mjs --measured out/site/measured`).

## Parts

An official image made from this repository's sources gives out other people's programs as binaries: busybox and
bash in neofetch's, perl in cowsay's, doomgeneric and Freedoom in Doom's, and musl in every Linux program. Each is
named once in `parts.toml`, at the root of the repository, with its licence and where its exact source is:

| Key of `[parts.<id>]` | Means |
|---|---|
| `title`, `version`, `home`, `what` | the part, its version, its project's page, and its place in the app in one line |
| `licence` | an SPDX licence expression |
| `url` and `sha256` | the archive of its source, as the build fetches and checks it |
| `git` and `commit` (or `tag`) | its source's repository and the commit (or tag) the build takes |
| `ours = true` and `path` | this repository's own files, at the release's tag (`v<version>`) |
| `unpinned` | why no build pins it (Rust's core library: rustup's stable toolchain) |
| `pinned_in` | the file that pins it: a build script, or `packaging/toolchain.lock` (`toolchain`: its table there) |

`[apps.<app>]` lists an app's `parts`, the `scripts` that make its inputs, and `not_in_image`: parts its scripts
fetch that its image does not hold. `tests/catalogue.mjs` checks that each part pinned by a file is pinned there
with the same `url` and `sha256` (or `git` and `commit`, or the toolchain's version), and that every URL an app's
scripts fetch, and the scripts they run, is one of its parts': a part's URL changed in a build script and not in
`parts.toml` fails it, and so does a new download.

A publisher of the official images must refuse an app that `parts.toml` does not have, or one of whose parts has
no licence or no source (`tools/publish.sh` does, before it builds anything). The catalogue's entry of such an app
has `parts` (each: `id`, `title`, `version`, `licence`, `home`, `what`, `source`) and `licences`; its image has the
same as OCI's annotations ([image.md](image.md#annotations)).
