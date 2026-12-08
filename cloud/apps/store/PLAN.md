<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
# The store's frontend: the plan (2026-12-04)

The store is how a person who is not a developer uses PISCO: a catalogue, apps that run from a link, and, served
by PISCO from their own computer, their library and their builds. It is one interface in two places, built once on
Effect UI (in `effect` 4.2). **It is not being built yet.** What it stands on is being built first; this page is
what to do when that is in place. The rules for whoever writes its code are in [AGENTS.md](AGENTS.md).

## What is decided

- **The design**: [docs/design/store.md](../../../docs/design/store.md) and the mocks in
  [docs/design/store/](../../../docs/design/store/README.md), direction "Index" (paper and ink, one accent, the
  stage always dark). The mocks run real PISCO 0.2.0 apps; the owner played Doom in them on a Mac.
- **The logo**: the real one, [docs/img/pisco.png](../../../docs/img/pisco.png), in the site's bar, as the page's
  icon and in the picture of a shared link. The mocks' dot and wordmark were a stand-in. It is the only version
  there is (256 by 256 pixels, made once): smaller sizes are scaled from it; nothing is drawn larger than 256
  pixels from it (a shared link's picture puts it, at its size, on the page's background); do not redraw it.
- **Where it lives**: https://pisco.rccpr.tech, on Cloudflare, declared with Alchemy in `cloud/apps/infra`. The
  store, the player and the apps' files are one origin, because the player needs cross-origin isolation and keeps
  saves by origin.
- **No server of ours behind it**: every page is made at build time from the catalogue and hydrated. On a
  person's computer the same pages talk to `pisco`'s local server (`127.0.0.1:7472`).
- **The stack**: Effect 4.2 with Effect UI, pinned exactly; Vite; the kit's headless components under the mocks'
  CSS. No Foldkit, no React. Lint and format as the rest of `cloud/`: oxlint and oxfmt, with
  `@cloudflare/oxlint-config` and anti-slop's rules, its Effect rules included.
- **Deploying**: the Worker by `cloud.yml` (Alchemy) on `main`; the pages by `catalogue.yml`, into the bucket under
  `store/`, each time it writes a catalogue ([cloud/README.md](../../README.md#what-it-serves)).
- **GitHub Pages stays the changelog's.** The catalogue moves to the site; the old file there is frozen for 0.2.x.

## What it waits for

| It needs | From | Why |
|---|---|---|
| the player's messages and its embed mode (W1) | the page, `web/browser` | the Stage shows the player's states; the mocks read them from outside the frame, which a real page must not |
| `cloud/`: the workspace, `effect` installed at its root, the site on Cloudflare (C0) | `cloud/` | this folder becomes a package of that workspace |
| apps served as plain files from the site (W0, C2) | the page, the cloud | "Runs here" |
| the catalogue's new fields and each app's listing (C3) | `tools/catalogue.mjs`, `recipes/*/listing.toml` | the cards and pages show a title, a maker, a line about the app, its controls, what a click costs: none of it is in `index.json` 0.2.0 |
| a build a page can follow, and the local server (U0) | `pisco` | the library and the build's steps, on a person's computer |
| a yes or a no on building in the page (X0) | `docs/research/` | whether `/build?where=web` is built at all |

## The skills to have

Kept as owned copies under `cloud/.agents/skills/<name>/`, with `cloud/.claude/skills/<name>` a relative link to
each and an `UPSTREAM.md` saying where each came from and at which commit (the way the owner's other projects on
this stack keep them).

| Skill | From | For |
|---|---|---|
| Effect and Effect UI's own guides | the installed package: `node_modules/effect/AGENTS.md` and `ai-docs/src/90_ui/` | everything; not a skill to install, the first thing to read (AGENTS.md says how) |
| `test-behaviour` | rat-stack (`npx skills add joelhooks/rat-stack`) | choosing a Story, a Scene or a property test, and planting a bug to prove a test |
| `learn-alchemy` | rat-stack | deploying the site: how a stack is planned and applied |
| `add-a-capability` | rat-stack | only when the store gets an API (search of sources nobody listed, reports); not before |
| `port-a-mock` | to write here | one mock screen to one Effect UI page: keep `tokens.css` and `store.css`, map the mock's parts to the kit's, compare with the mock's screenshot at three widths, light and dark |
| `add-a-listing` | to write here | a new app in the store: its `listing.toml`, what is derived and never typed, the title card when the art is not ours |

`uncomplect`, `investigate-a-failure` and `embed-the-player` were in this table until 2026-12-08: removed as unused
(`cloud/.agents/skills/UPSTREAM.md`). The player's frame and messages are in `docs/player.md` and `src/player/`.

No skill for Effect UI exists upstream today (rat-stack's are for Effect, Alchemy and tests; Foldkit's is for the
library Effect UI continues). If one appears, take it and record it in `UPSTREAM.md`.

## The order, when it starts

| # | What | Passes when |
|---|---|---|
| S0 | The package: Vite, Effect UI rendered at build time and hydrated, the mocks' `tokens.css` and `store.css` brought in unchanged, the three skills written, the SiteBar with the real logo, light and dark | one page builds to HTML that is readable with scripts off; a Scene finds the bar's links by role; the bar matches the mock but for the logo |
| S1 | The catalogue (`/apps`) and an app's page for each kind, from the catalogue's `index.json`: KindBadge, LevelMeter, Poster (frame, text, title card), AppCard, Facts, Command | the pages match the mocks' screenshots at three widths, light and dark; every number on them is the catalogue's |
| S2 | The Stage and the Player: the real player in its frame, every state of `docs/design/store/player.html`, the home page with an app one click away | Doom plays from the home page of a deployed preview; with WebGPU off the stage says so and shows the recording, having fetched nothing of the app |
| S3 | "Do you have the file?" (`/check`): a dropped file's fingerprint computed in the page, matched against the catalogue | Tag's installer is named; a near miss and an unknown file get their answers; the network panel shows no upload |
| S4 | "Get PISCO" (`/get`), and the step from the web to a person's computer | the command shown is the release's; a page of the web finds a local PISCO when one is running, and says nothing when none is |
| S5 | The store on a person's computer: the same build carried in the kit, the library, a build followed step by step from `pisco`'s events | on a clean machine: start PISCO, drop Narbacular Drop's installer, watch it build, play |
| S6 | Building in the page, only if X0 said yes | as X0's page sets it |

S0 to S5 are done. S5: `pisco serve` serves the built pages at every address that is not its own, with the
catalogue and its pictures (`docs/spec/local.md`); a kit carries them (`pisco kit --store`, PISCO Play's kit has
them). The bar finds that it is served by PISCO (`/v1/version` of its own origin) and links the library in place of
"Get PISCO". `/library` polls `/v1/apps`, `/v1/space` and `/v1/jobs` every two seconds, takes a dropped installer
(`PUT /v1/inputs`, then an install of the app whose recipe names it) and removes an app; `/build?job=` follows a
job's events into the steps of `BuildProgress`. Checked in this sandbox: hello32 installed through the API and
followed on `/build` to Run, the library listing it. Not checked here: Narbacular Drop's installer dropped on a
clean Mac (no copy of it here); that is the owner's check.

S6 waits: X0 said building in the page can be done, and put the work in the backlog as X1, an estimate of 2 to 3
weeks ([builder-in-the-page.md](../../../docs/research/builder-in-the-page.md)). The page S6 needs is the one S5
made; S6 starts when X1 does.

An address with no file answers with the store's `404.html` (status 404): an app added after the pages were made is
drawn there, from the site's catalogue. `catalogue.yml` makes the pages again from each catalogue it writes and puts
them on the site.

S1 to S4 replace the plain catalogue page the site started with; it stays at `/catalogue/`. The old catalogue on GitHub Pages keeps answering:
`pisco` 0.2.0 reads it.

## Waiting for the owner

From the mocks ([store.md](../../../docs/design/store.md), its last section), none of them needed before S0:

1. The words: "Runs here", "Free download", "Your copy"; "Plays", "Starts", "Builds".
2. For a game we do not build (Tag, MOHAA): a title card only, or a frame of our own run.
3. Whether the test programs are in the store at all.
4. For a "Your copy" app that is free elsewhere: a link to where it is.
5. On a person's computer: an application of its own, or `pisco open` in the browser. Answered for games (2026-12-08): an
   app of its own, PISCO Play ([launcher/README.md](../../../launcher/README.md)); S5 shares its local client and its
   build-progress view (`cloud/packages/local`).
6. "Ask for it": a public GitHub issue with a file's name, size and fingerprint, when the person clicks.
7. No analytics, said in one line.
8. Windows for the store on a person's computer: when, and through what.

## Not checked by the mocks

A real phone, Safari, Windows, and the Mac's own fonts (the screenshots used Inter, Source Serif 4 and JetBrains
Mono in their place). Each is a check of S1 or S2.
