# cloud/: PISCO's site on Cloudflare

One Worker, `pisco-site`, at https://pisco.rccpr.tech, and one R2 bucket, `pisco-files`, declared by the Alchemy stack
`Pisco` (`apps/infra/alchemy.run.ts`). The Worker serves the bucket's objects, the
store's pages among them, and one file of its own: the logo (`apps/site/public/pisco.png`), a copy of
`docs/img/pisco.png`. Rules for agents: [AGENTS.md](AGENTS.md).

## What it serves

| Path                                                    | From                                                                                                                                              | `Cache-Control`                       |
| ------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------- |
| `/`                                                     | the store's first page (`store/index.html`), or else the catalogue's page (below), or else a 404                                                  | `no-cache`                            |
| `/catalogue/`                                           | the catalogue's page, as `tools/catalogue.mjs` writes it, with a link to run each published app (below); `/catalogue` is sent there (301)         | `no-cache`                            |
| `/files/sha256/<hex>`                                   | the bucket, key as the path                                                                                                                       | `public, max-age=31536000, immutable` |
| `/images/<app>/<version>/blobs/sha256/<hex>`            | the bucket                                                                                                                                        | `public, max-age=31536000, immutable` |
| `/images/…` (anything else: `index.json`, `drive.json`) | the bucket                                                                                                                                        | `no-cache`                            |
| `/play/<version>/`, `/play/<version>/builder/`          | the bucket, the folder's `index.html` (any folder below `/play/<version>/`); `/play/<version>` and `/play/<version>/builder` are sent there (301) | `no-cache`                            |
| `/play/…`, `/media/…`, `/catalogue/…`, `/measured/…`    | the bucket                                                                                                                                        | `no-cache`                            |
| anything else                                           | the store (below), or else the Worker's own files (`apps/site/public/`: the logo), or else the store's `404.html` (status 404)                    | the store's below; the assets' own    |

This is the server [docs/spec/image.md](../docs/spec/image.md#an-image-over-http) asks for: content-addressed
objects never change; the documents and the page are revalidated (`no-cache`, a 304 when they have not changed).

**The store.** Its pages (`apps/store`, built by Vite) are kept in the bucket under `store/`, put by `catalogue.yml`
each time it writes a catalogue (the job `store`: the store's code from `main`, the pages made from that catalogue,
pages put after the files they name). An address that is not one of the bucket's roots is the store's: `/apps/doom` is
`store/apps/doom.html`, `/assets/<name>` is `store/assets/<name>` (`immutable`: Vite's names hold a hash of the
content), every page is `no-cache`. An address with no file is the store's `404.html` with status 404: an app added
to the catalogue after the pages were made is drawn there, in the browser. `/store/…` is not an address. Nothing is
ever deleted from `store/`: an old page still finds its files.

**The catalogue's page.** While the bucket has no store, `/` is the catalogue's page, with `<base href="/catalogue/">` so that
its relative links (`index.json`) still work. The Worker adds "Run it here" below an app's name for each app the
catalogue's `index.json` says is published (`needs` `pull`) whose image of the catalogue's `pisco` version is on the
site (`images/<app>/<pisco>/index.json`): a link to `/play/<pisco>/?app=<app>`, with `&needs=webgpu` when the
catalogue says it draws (`needs_gpu`). While the bucket has no catalogue either, `/` is a 404.

Every response, errors included, carries `Cross-Origin-Opener-Policy: same-origin`,
`Cross-Origin-Embedder-Policy: require-corp`, `Cross-Origin-Resource-Policy: same-origin` and
`X-Content-Type-Options: nosniff` and `Referrer-Policy: strict-origin-when-cross-origin`: a page of this origin is cross-origin isolated, and the player can sit in an iframe
of the same origin. Only `GET` and `HEAD` are answered (405 otherwise). A path segment must start with a letter or a
digit and use only `A-Z a-z 0-9 . _ ~ + -`; anything else under the bucket's roots is a plain 404.

**Ranges.** One range per request (`bytes=a-b`, `bytes=a-`, `bytes=-n`): 206 with `Content-Range`. A range that starts
past the end is 416 with `Content-Range: bytes */<size>`. Several ranges, or a malformed header, are answered whole
(200), as RFC 9110 allows. A ranged response is never compressed.

**Compression.** The bucket keeps a gzip copy of an object beside it, under `gzip/<key>`, when compressing saves at
least a tenth and the object is at least 1 KiB (always, for an object that is not content-addressed, so that a stale
copy is never left behind). The Worker sends it, with `Content-Encoding: gzip`, when the client's own
`Accept-Encoding` takes gzip (read from `request.cf.clientAcceptEncoding`: Cloudflare's edge rewrites the header a
Worker sees to `br, gzip`). `Content-Length` is then the compressed size; the size of the file itself is in
`drive.json`. Responses carry `Vary: Accept-Encoding` and their own `ETag`; a matching `If-None-Match` gets 304.

**Content types** come from the file's extension; a blob of an image without one is `application/wasm` if it starts
with wasm's magic, `application/json` if it parses as JSON, `application/octet-stream` otherwise. A file under
`/files/` is `application/wasm` if it starts with wasm's magic (a part of the builder in a page, so that a browser
can compile it as it arrives), `application/octet-stream` otherwise, whatever else it holds.

**The builder in a page** of a release (`docs/spec/image.md#the-builder-in-a-page`) is `/play/<version>/builder.json`,
its page `/play/<version>/builder/`, and its parts under `/files/sha256/`, beside the drives' files. `publish.yml`'s
job `builder` puts them from the release's `builder-<version>.tar.gz`.

## Putting files in the bucket

`pnpm put <tree> [--bucket pisco-files]` puts a folder laid out as the site serves it (`images/`, `files/`, `play/`:
what `tools/web-export.mjs` writes; `catalogue/`, `measured/`, `media/`: what `tools/catalogue.mjs` and the release's
measurements write) through Cloudflare's API. Content-addressed objects already there are
skipped (so one put before a change to its type keeps the type it was put with: a module put under `files/` before
it was sent as `application/wasm` stays `application/octet-stream` until it is removed and put again), and one whose
content's sha256 is not its name is refused. Content-addressed objects go first, the rest
after, so an `index.json` never names a blob that is not there yet. It reads `CLOUDFLARE_API_TOKEN` (R2 write) and
`CLOUDFLARE_ACCOUNT_ID`. With `--dry-run` it reads and checks the tree the same way, prints each object's key, type
and size, and puts nothing; it needs no secret.

`publish.yml` does it for each app it publishes, after pushing it to the registry: `tools/web-export.mjs` writes the
image and the page to `out/site/`, and `pnpm put ../out/site` puts them. Only for a real publication (never a dry
run), and unless `PISCO_CLOUD_DEPLOY` is `false`, and only when the secrets are there.

**Locally**, `pnpm dev [<tree>] [--port 8788]` runs the same Worker in miniflare with the tree put in a local bucket,
through the same code as `pnpm put`: `http://127.0.0.1:8788/play/<version>/?app=doom`.

## Debug runs

A developer's debug run (a game started to be looked into, never by PISCO Play or `pisco run`) sends its measurements here. The
Worker `pisco-debug`, at https://pisco-debug.rccpr.tech, takes them into the private bucket `pisco-debug-runs`. It only
adds: no address reads, lists, changes or deletes, and what a file holds is not looked at. The site's Worker has no part in it.
The debug launcher sends to it (`tools/debug.mjs`, [docs/debug-runs.md](../docs/debug-runs.md)), and a developer's own computer
takes runs at the same addresses with the same answers: `tests/debug-addresses.json` is sent to both, by this Worker's tests too.

| Address (`PUT`)                        | Is                                                                                                                                           | At most               |
| -------------------------------------- | -------------------------------------------------------------------------------------------------------------------------------------------- | --------------------- |
| `/runs/<run>/samples/<number>.json.gz` | one sample; `<number>` has six digits                                                                                                        | 256 KiB, 120 a minute |
| `/runs/<run>/files/<name>`             | anything else: a log, a crash report, a picture. `<name>` is small letters, digits and `-`, with one or two endings. `end.json` is sent last | 8 MiB, 10 a minute    |

`<run>` is when it began, UTC, and four to sixteen letters or digits of chance: `20261230-141502-a1b2c3`. The bucket keeps a file as
`runs/<yyyymmdd>/<label>/<run>/samples/…` or `…/files/…`, for 90 days.

A request has `Authorization: Bearer <key>` and says its `Content-Length`. The answers:

| Status        | Means                                                                                   | The sender            |
| ------------- | --------------------------------------------------------------------------------------- | --------------------- |
| 201           | kept                                                                                    | is done               |
| 200           | a file of this name was there and stays as it was: the first answer was lost            | is done               |
| 429, 503      | too many at once, or the bucket or the database did not answer; `Retry-After` says when | tries again later     |
| any other 4xx | 401 no known key, 404 no such address, 405 not `PUT`, 411 no length, 413 too large      | gives up, and says so |

**Testers.** A tester makes a key and tells the maintainer its fingerprint, the key's sha256. The key stays with the tester. The
D1 database `pisco-debug-testers` has a label and a fingerprint each (`apps/debug/migrations/`), and the Worker asks it at every
upload. So a tester is let in, or taken out, without a deploy, from the next upload on. What was sent stays. A key that got out can add
files under its label until then, and nothing else.

```sh
pnpm debug:testers key ~/.pisco/debug-key      # a tester: a new key into that file, its fingerprint on the screen
pnpm debug:testers add <label> <fingerprint>   # the maintainer; a label is no person's name
pnpm debug:testers revoke <label>
pnpm debug:testers list                        # labels only
```

All but `key` take the login below, with D1 edit. The limits are Cloudflare's own: approximate, and counted in each of its locations
apart.

**Reading** takes a login to the account (`CLOUDFLARE_API_TOKEN` with R2 read, `CLOUDFLARE_ACCOUNT_ID`):

```sh
pnpm debug:runs list --days 7     # each run: whether it ended, is going, or was cut short (no end.json)
pnpm debug:runs pull <run>        # its files, into out/debug-runs/<run>/<label>/
```

The bucket and the database are protected: a stack without them is refused, not carried out. Its files hold what a run is made of, a game's pictures among it,
so nothing of it goes into the repository.

## Deploying

`.github/workflows/cloud.yml` does it: a pull request that touches `cloud/` gets a plan (read-only); a push to `main`
deploys `prod`, puts the smoke test's file and runs the smoke test, one deploy at a time (the concurrency group
`site-deploy`). The deploy runs unless the repository variable `PISCO_CLOUD_DEPLOY` is `false`: unset, merging
deploys; set it to `false` to stop. The site moved from its placeholder stack (`PiscoPlaceholder`, now destroyed) on 2026-12-04.
The secrets are `CLOUDFLARE_API_TOKEN` and `CLOUDFLARE_ACCOUNT_ID`.

By hand, from `cloud/`, with `CLOUDFLARE_API_TOKEN` and `CLOUDFLARE_ACCOUNT_ID` set (the token needs Workers Scripts, D1, Workers
R2 Storage, Workers Routes / custom domains on `rccpr.tech`, and DNS on `rccpr.tech`):

```sh
pnpm install --frozen-lockfile
CI=true pnpm infra:plan --stage prod     # must show only pisco-… resources, and no delete or replace
pnpm infra:deploy --stage prod           # the domain pisco.rccpr.tech must be free (the placeholder destroyed first)
pnpm smoke:seed                          # puts the smoke test's one file (324 KB) in pisco-files
pnpm smoke                               # checks https://pisco.rccpr.tech (PISCO_SITE=<url> for another); the builder
                                         # in a page too, once the catalogue names one (skipped before)
```

State lives in the Worker `alchemy-state-store-pisco`, never the account's shared store.

## Developing

`pnpm check` (types with `tsrs`, then `vp lint`, Effect's rules in it, and `vp fmt --check`: Vite+ 1.12.0, its config in `vite.config.ts`), `pnpm test` (`vp test`) (the Worker in miniflare, the uploader, the rules), `pnpm test:rules`
(anti-slop's own rule tests). The git hooks (`lefthook.yml` at the repository's root) run `pnpm check` before a commit
and `pnpm test` before a push, only when a file under `cloud/` changed; `.github/workflows/cloud.yml` runs the same.
