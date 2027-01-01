<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
# PISCO on a person's computer: the local server and its API, version 1

What `pisco serve` answers, and what a page (the store's library, its build page) or another program may rely on.
`pisco` is one implementation; the store's pages are written against this page, not against `pisco`'s code.
`docs/images.md` says how to start it.

## Where

- **One address: `http://127.0.0.1:7472/`**, always. The page keeps an app's saves in the browser's storage (OPFS),
  which belongs to an origin, port included: a server on another port each run would lose them. `pisco open`
  is the same server (it uses a `pisco serve` of its version that is running, or starts one of its own until
  Ctrl-C). (`PISCO_PORT` says another port, for tests only;
  `PISCO_SERVE_LOG=1` writes each request to stderr as it comes, `serve: asked`, and once it is answered, `serve: answered`.)
- It listens on `127.0.0.1` only, and answers only requests whose `Host` is `127.0.0.1:7472` or `localhost:7472`
  (`421` otherwise: a name of another site pointed at this computer gets nothing).
- Every answer carries `Cross-Origin-Opener-Policy: same-origin`, `Cross-Origin-Embedder-Policy: require-corp` and
  `Cross-Origin-Resource-Policy: same-origin`, so the page around a player is cross-origin isolated, as the player
  needs. API answers are `Cache-Control: no-store`.

## The player and the images

Besides the API, the server serves the tree of [an image over HTTP](image.md#an-image-over-http), for the apps
installed on this computer, so that the store's pages and the player are of one origin:

| Path | Is |
|---|---|
| `/play/<version>/` | the player of this `pisco`'s version ([player.md](../player.md)): `?app=<app>` runs an installed app; another version is `404` |
| `/images/<app>/<version>/index.json`, `drive.json`, `blobs/sha256/<d>` | an installed app's image (its manifest, config and modules; its files are in `drive.json`) |
| `/files/sha256/<hex>` | a file of an installed app's drive, by the sha256 of its bytes |
| `/launcher/` | the launcher's built pages ([launcher/README.md](../../launcher/README.md)), when this `pisco` has them (`PISCO_LAUNCHER`, a kit made with `--launcher`, or a checkout's `cloud/apps/launcher/dist`; else `404`). An address below it with no file is its `index.html` (the page reads the address), except a name with a dot, which is `404` |
| `/`, and every address below no other root here (`/v1/`, `/play/`, `/images/`, `/files/`, `/launcher/`, `/catalogue/`, `/media/`) | the store's built pages ([cloud/apps/store](../../cloud/apps/store/)), when this `pisco` has them (`PISCO_STORE_PAGES`, a checkout's `cloud/apps/store/dist`, or a kit made with `--store`); else `/` is a line of text and the rest `404`. The addresses are the site's: `/` is `index.html`, an address whose last segment has no dot is that `.html` (`/apps/doom` is `apps/doom.html`, `/library` is `library.html`), one with a dot is that file (`/assets/index-1a2b.js`); the query is not part of it. A segment is `[A-Za-z0-9][A-Za-z0-9._~+-]*`, or the answer is `404`. A page that is not there is the store's `404.html` with status `404`; a file that is not there is `404`. Files under `assets/` are `Cache-Control: public, max-age=31536000, immutable` (named by their content), the rest `no-cache` |
| `/catalogue/index.json` | the catalogue as this `pisco` reads it (the same as `GET /v1/catalogue`), for the store's pages, which read it from their own origin as on the web |
| `/media/<app>/<version>/<name>` | a picture or a recording of the catalogue (its `media`), fetched once from the store's site (`PISCO_STORE`) and kept in the cache; `404` when the site has not it. Opened as a page it is no page of this origin (`Content-Security-Policy: sandbox`) |

`drive.json` and the files are made from the image's layers when first asked for, the same bytes as
`tools/web-export.mjs` writes. Blobs and files are `Cache-Control: public, max-age=31536000, immutable` and answer
`Range`; the documents (`index.json`, `drive.json`, the player's files) are `no-cache`, and sent gzip-compressed
when the browser takes it. Blobs and files are not compressed here: on this computer's loopback that costs time
and saves nothing. `GET /v1/apps` gives each app's `play`, the player's address for it.

## Other origins

Nothing is open to another origin, with one exception: **`GET /v1/version`** answers the store's origin on the web
(`store` in `packaging/registry.toml`: `https://pisco.rccpr.tech`), so that its page can say "PISCO is on this
computer" and link to the library here. It answers the CORS preflight with
`Access-Control-Allow-Private-Network: true`, as Chrome's Private Network Access asks of a page on the public
internet reaching `127.0.0.1`. Any other request that carries another `Origin` is refused (`403`), and so is any
other preflight.

## The token

A request that changes something (any method but `GET` and `HEAD`) must carry `Authorization: Bearer <token>`,
else `401`. The token is made when the server starts (32 random bytes, in hex) and is:

- `GET /v1/token` to a page of this origin (a browser's `Sec-Fetch-Site` must be `same-origin`, or absent for a
  program), which no other origin can read;
- in `$PISCO_HOME/serve.json` (mode 0600), with the server's port and process, for a program of this computer.

The token is the server's, not the person's: it is a second wall behind the origin checks, for a request a page of
another origin could send without a preflight.

## The API

Paths begin with `/v1/`. Bodies are JSON (`application/json`), and errors are `{ "error": "<what to do>" }` with
the status. A path or field may be added in version 1; none is removed or changes meaning. A change that would is
`/v2/`.

<!-- routes -->
| Route | Token | Answers |
|---|---|---|
| `GET /v1/version` | no | `{ pisco, abi, api, port, builds }`: the version of `pisco`, the host interface its images are for (`pisco.host/0`), the API's version (1), and whether this `pisco` builds apps. `builds` is false where it only plays them (a kit with no lifter, as the one for Windows): an install of an app that has to be built then fails before anything is fetched. A server that does not say it builds |
| `GET /v1/token` | no | `{ token }` (see above) |
| `GET /v1/apps` | no | `{ apps: [...] }`: the installed apps, each with its `name`, `display_name`, `version`, `platform`, `base`, `display`, `abi`, `manifest` (its digest), `source` (where it came from), `bytes` (what its blobs take) and `own_bytes` (what no other app shares), `saves` (whether it has saved anything on this computer), `window` (whether this computer plays it [in a window of its own](#a-window-of-its-own)), `starts` (the [other ways](recipe.md#starts) its page can start it, each `{ id, title }`: `&start=<id>` on `play`), and `catalogue`: the catalogue's entry of that name, as it is (or null) |
| `GET /v1/apps/<name>` | no | one of those |
| `DELETE /v1/apps/<name>` | yes | the app removed, and the blobs no other app names; its saves are kept. `409` while it is being installed, or runs in its window |
| `POST /v1/apps/<name>/run` | yes | the app started [in a window of its own](#a-window-of-its-own); no body. The answer is a stream that lasts as long as it runs. `404` when it is not here or is not for the native host, `409` when it runs already, or this computer has no native host |
| `GET /v1/space` | no | what PISCO keeps on this computer, in bytes: `apps`, `compiler` (the toolchain `pisco` fetched), `cache` (the build's), `inputs` (the files installs were given or fetched), `saves`, and `home`, the one folder all of it is in |
| `GET /v1/catalogue` | no | the catalogue's `index.json`, as `pisco search` reads it (read again at most once a minute); `502` when it cannot be read |
| `GET /v1/steam` | no | `{ libraries, apps }`: Steam's libraries on this computer (their folders), and each app whose input Steam ships ([`[input.steam]`](recipe.md#steam): this checkout's recipes, else the catalogue's), `{ app, input, steam, depot, found, install, depot_line, other }`: `found` is where Steam has it (`path`, `library`, `how`: `installed` or `depot`, `build`, `manifest`, `complete`, `same_manifest`: whether that manifest is the recipe's, null when either is not known) or null; `install` is the `steam://` link that installs the app, `depot_line` the console's line that downloads its depot (or null), `other` an install of the app without the recipe's depot, which is never `found` (its `path` and the `depots` it has; or null). `POST /v1/install` with the app's name then finds the input there. `502` when the catalogue cannot be read |
| `POST /v1/apps/<name>/steam` | yes | whether the Steam client on this computer accepts the app's game: `{ app, accepted, why }` ([below](#steams-answer)); no body. `404` when the app is not here, or does not ask Steam |
| `POST /v1/install` | yes | an install, queued: the body is `{ "app": "<name>", "inputs": { "<id>": "<path>" }, "fetch": true }` or `{ "file": "<path>" }`; the answer is its events as a stream (below), or with `?stream=0` the job (`202`) |
| `PUT /v1/inputs` | yes | the body is a file's bytes (a file dropped on the page), kept in the store's inputs by its sha256 if a recipe PISCO knows names it; answers `{ sha256, size, kept, apps: [{ app, input }] }`. A file no recipe names is not kept |
| `GET /v1/jobs` | no | `{ jobs: [...] }`: every install since the server started, each `{ id, app, state, events, seconds }` |
| `GET /v1/jobs/<id>` | no | one of those. `state` is `queued`, `running`, `done`, `failed` or `cancelled` |
| `GET /v1/jobs/<id>/events` | no | the job's events from its first, then as they come, until it ends: a page that was closed and opened again follows the same build |
| `POST /v1/jobs/<id>/cancel` | yes | the install stopped (below); answers `{ id, app, state, cancel, safe }` |
<!-- /routes -->

`app` is a name as `pisco install` takes it ([distribution.md](distribution.md#names)): `tag`, `@ns/app`,
`owner/repo/app`. `inputs` gives a file input by its path on this computer, as `--input <id>=<path>` does. `fetch`
is the person's yes to fetching an input from its publisher (`--yes`): the page shows the URL and the size and asks
first. Without it an input with a `url` is not fetched and the install fails saying so. `file` is a file the person
dropped, by its path (a program that knows the path, such as an application around PISCO): the app is the one whose
recipe names that file's sha256. A page, which cannot know a dropped file's path, sends its bytes with
`PUT /v1/inputs` and then installs by the app's name: the build finds the file in the store's inputs.

Installs run one at a time, in the order they were asked for. Two installs of one app are refused (`400`).

### A window of its own

An app whose recipe has [`run.native`](recipe.md#the-keys) is played on the native host ([native-host.md](../native-host.md))
where there is one: `window` is then true, and `POST /v1/apps/<name>/run` starts it, as `pisco run <name> --window`. What
is run is the image's, with the image's arguments: a request with a body is refused (`400`). The answer is a stream of
lines, as an install's:

- `{ event: "run", app, state: "running" }` at once;
- `{ event: "wait" }` every 15 s;
- `{ event: "run", app, state: "ended", code, seconds, line, log }` when its window is closed: its exit code (null when
  a signal ended it), and, when the code is not 0, the last line it printed. `log` is the file with all it printed,
  `$PISCO_HOME/logs/<name>.log`, written anew by each run.

The app is a program of its own: it goes on when the page or the server is gone. One app has one window at a time.
What it saves is in `$PISCO_HOME/saves/<name>`, as with `pisco run`, and not in the page's storage.

### Steam's answer

`POST /v1/apps/<name>/steam` is how a page of `pisco open` passes on a game's question to Steam ([host.md](host.md#steam)).
The server starts `pisco-steam <app>`, the program beside `pisco`, with the app of the image's config. That program
loads the client library of the person's own Steam (`~/.steam/sdk64/steamclient.so`, or
`~/.local/share/Steam/linux64/steamclient.so`; on a Mac the one in `Steam.AppBundle`; the home folder is the system's
record of it, not `$HOME`; on Windows `steamclient64.dll`, where the running Steam has written it in the person's
registry, `HKCU\Software\Valve\Steam\ActiveProcess`), connects to the signed-in user as that app, and lets go. The client refuses the connection
when the account may not play the app.

- `accepted` is true only when `pisco-steam` ended with code 0 and its last line is `pisco-steam: accepted <app>`. It
  prints that when the client gave it a user and says it took the program for that app. Otherwise `accepted` is false,
  and `why` says what is known.
- It ends itself after 15 s, and the server ends it after 20. It is asked one question at a time.
- App 480, Valve's example, is always a no: every account has it.
- A server with pages its `pisco` did not come with (`SW_ROOT`; `PISCO_LAUNCHER` and `PISCO_STORE_PAGES`, unless they name
  its own) answers no, and does not serve the image (`403`): a page of the same address could stand in for the player.
- Nothing is kept, and the request names no app: a request with a body is refused (`400`).
- It never starts Steam, reads no login or cookie, and prints nothing of the account. Steam's own library talks to
  Steam's own client on the computer; PISCO sends nothing to Steam's servers.

A Steam from Flatpak or Snap is not looked for yet: the answer is then no. In WSL without a Steam for Linux,
`pisco-steam` passes the question to the `pisco-steam.exe` in its own folder, if there is one, which asks the Steam of
the Windows around it; no other place is looked in.

### Stopping is safe

`POST /v1/jobs/<id>/cancel` stops the install: a queued one never starts, a running one is sent `SIGTERM` with
every process it started (the compilers), and `SIGKILL` 5 s later if any is left. Then what it left under names of
its own is removed. A build writes everything under such a name and renames it into place only when it is whole
(an image, a cache entry, a download, the compiler's folder), so what was finished is kept and nothing half made
is: a download checked by its sha256, the compiler, the pieces already compiled. The app stays as it was before
the install (an app being replaced is put back if the new one was not yet in its place). Installing it again
starts from what was kept.

## Events

`pisco install --json` and `pisco build --json` print these, one JSON object a line on stdout; the server sends the
same lines in a job's stream (`application/x-ndjson`), with the server's own (`job`, `cancelled`, `wait`) between
them. Every event has `event` and `t`, the seconds since the command started.

<!-- events -->
| Event | Fields | Means |
|---|---|---|
| `start` | `command`, `what`, `pisco` | the command began |
| `step` | `step`, `text`, and what the step is about (`input`, `program`, `url`, `host`, `total`, `kind`, `base`, `libraries`, `tool`, `version`) | a step began; `text` is what a person reads |
| `progress` | `step`, and `done` and `of` (pieces), or `bytes` and `total` (a download; `total` may be null) | how far the step is |
| `step-done` | `step`, `seconds`; `cached` when nothing had to be done again; `failed` when the command stopped in it | the step ended |
| `log` | `text`; `stderr` when a tool printed it | what `pisco` says to a person in a terminal |
| `built` | `app`, `image`, `manifest`, `seconds` | the image is written (an install then moves it into the store) |
| `done` | `app`, `dir`, `source`, `manifest` | the app is installed |
| `error` | `message` | the command stopped: what went wrong, and what to do |
| `job` | `id`, `app`, `state` | the server's: the job was queued, started, or ended in that state (always its last event) |
| `cancelled` | `id`, `app`, `removed`, `kept` | the server's: the job was stopped, and what was removed |
| `wait` | | the server's: nothing new for 15 s (the stream is alive) |
<!-- /events -->

A command ends with `done` (or `built` for a build), or with `error`. Steps do not nest: one ends before the next
begins. A step may come more than once (a Linux app reads and compiles each of its programs).

<!-- steps -->
| Step | A person reads | Is |
|---|---|---|
| `compiler` | Getting the compiler | the compiler fetched from its publisher (once, for every build), with its bytes |
| `tool` | Getting a tool the build needs | another tool of the toolchain fetched |
| `fetch` | Downloading | an input fetched from its publisher (`from: "publisher"`, `url`), or an image from a registry (`from: "registry"`, `ref`), with its bytes |
| `check` | Checking it is the right file | the input's sha256 against the recipe's |
| `unpack` | Unpacking the installer | the recipe's steps: its files out of the installer, as they would be installed |
| `read` | Reading its code | the program read and translated to C (`program`) |
| `compile` | Compiling it | the translated code compiled, in pieces (`done` of `of`): the long part |
| `system` | Adding the system it expects | the base's runtime and the recipe's libraries compiled, those already built counted as done |
| `shaders` | Preparing its shaders | an app with `[warmup]`: run once to compile its shaders |
| `pack` | Putting it together | linked, and the image written |
<!-- /steps -->
