# Notes for agents in cloud/

cloud/ is PISCO's site on Cloudflare: one Worker at https://pisco.rccpr.tech that serves the pages and, from an R2
bucket, the apps' files (`/images/`, `/files/`, `/play/`, `/media/`) and the catalogue (`/catalogue/`, at `/` too),
with the headers a page needs to run them. It is
a pnpm workspace of its own; nothing outside cloud/ depends on it. What it serves and how is in [README.md](README.md).

## Effect

Before writing any Effect code, first read `node_modules/effect/AGENTS.md` **completely**, and follow the links in the file when required. If you need to learn more about particular Effect apis and concepts that the guide doesn't cover, search through the source code in `node_modules/effect/src`.

`effect` is pinned at 4.2.2 in `pnpm-workspace.yaml`'s catalog and is a dependency of cloud/'s root, so both paths
above are there after `pnpm install` in cloud/. `@effect/platform-node` (the catalog) and `@effect/vitest`
(`package.json`) move with it.

Types are checked with [tsrs](https://github.com/oxc-project/tsrs), the TypeScript 7 compiler in Rust; `typescript`
itself is not installed. `@effect/tsgo` has a build of tsrs with Effect's language service in it, and
`pnpm typecheck` runs that one, so an Effect error or warning fails it; suggestions show in the editor only. The options
are in `tsconfig.base.json`'s `plugins`, under the name `@effect/language-service` (that package is for TypeScript 5
and 6, and is not used). `pnpm install` puts the same build in `node_modules/tsrs`, for editors
(`.vscode/settings.json`: open `cloud/` as the folder). A module of Effect that is not stable yet is named in
`allowedUnstableApis` or `allowedExperimentalApis` before it is used.

`tsrs`, `oxlint` and `@oxlint/plugins` are the versions Vite+ runs, and `@effect/tsgo`'s README lists the ones it
supports: update the four together.

## Layout

```text
apps/infra/alchemy.run.ts   the Stack "Pisco": the bucket and the Worker. Nothing imports it
apps/site/src/              the Worker (workers types; imports nothing of Alchemy or Node)
apps/site/public/           the static pages, served through the Worker
apps/site/scripts/          Node scripts: put a tree in the bucket (put.ts), the site locally (dev.ts), the smoke file
apps/site/test/             Vitest: the real Worker in miniflare; smoke.test.ts runs against a deployed site
apps/store/                 the store's frontend (Effect UI, prerendered by Vite); its AGENTS.md first
apps/launcher/              the launcher, PISCO Play (Effect UI, client-rendered, served by pisco serve at
                            /launcher/); its AGENTS.md first
apps/launcher-mocks/        three directions for PISCO Play's look (Effect UI's kit and Tailwind, client-rendered);
                            docs/design/launcher/
packages/local/             @pisco-cloud/local: PISCO on this computer (Local), an install's steps (BuildSteps,
                            BuildProgress), the version probe; shared by the store and the launcher
.agents/skills/             skills (learn-alchemy, test-behaviour; port-a-mock, add-a-listing for the store);
                            UPSTREAM.md
```

## Commands (from cloud/)

```sh
pnpm install                 # also installs the git hooks (lefthook.yml at the repository's root, cloud/** only)
pnpm check                   # types, lint, format
pnpm test                    # the Worker in miniflare, the uploader, the rules
CI=true pnpm infra:plan --stage prod   # read-only: what a deploy of prod would do
pnpm --filter @pisco-cloud/store build # the store's pages, prerendered to apps/store/dist/
pnpm --filter @pisco-cloud/store dev   # the store with Vite, rendered on each request
pnpm --filter @pisco-cloud/launcher build # the launcher's pages, to apps/launcher/dist/ (pisco serve serves them)
pnpm --filter @pisco-cloud/launcher dev   # the launcher with Vite; the API and the player from the PISCO running here
pnpm --filter @pisco-cloud/launcher-mocks dev # the launcher's mocks (docs/design/launcher/), nothing from anywhere
# The store's pages are made from the site's catalogue. PISCO_SITE=<origin> takes another site's (and, in dev, its
# player and files); PISCO_CATALOGUE=<URL or file> another index.json.
# A build also asks GitHub for pisco's newest release (its tags and its files) and fails if it cannot
```

## Rules

1. **Agents do not deploy.** No `alchemy deploy`, `destroy` or `nuke`, no stage of your own, no object put in a bucket
   (`pnpm put`, `pnpm smoke:seed`): `cloud.yml` does that on `main` unless the owner sets `PISCO_CLOUD_DEPLOY` to `false`, or the
   owner by hand. An agent runs `plan`, with
   `CI=true`, which stops instead of creating or upgrading a state store. Write the exact command a deploy needs in your report.
2. **The account is shared.** It holds the owner's other projects. Everything this Stack declares is named
   `pisco-…`. Never change, bind or delete what is not this Stack's. If a plan shows a resource you did not declare,
   a `delete` or a `replace`, stop and report.
3. **The state store is Pisco's own** (`alchemy-state-store-pisco`), never the account's shared `alchemy-state-store`,
   which a newer Alchemy would upgrade under the other stacks (`.agents/skills/learn-alchemy`). Never run
   `alchemy state bootstrap` or pass `--yes` to a plan.
4. **Secrets stay in the environment.** `CLOUDFLARE_API_TOKEN` and `CLOUDFLARE_ACCOUNT_ID` are never printed, written
   to a file, or put in a pull request.
5. **Pins are exact**, in `pnpm-workspace.yaml`'s catalog or `package.json`. pnpm refuses a package published less
   than a day ago (`minimumReleaseAge`); wait for it, do not lower the setting.
6. **Every response is cross-origin isolated** (COOP, COEP, CORP in `apps/site/src/respond.ts`): the player needs it.
   A test that proves a header is checked by planting the bug (`.agents/skills/test-behaviour`).
7. **What another implementation can see** (the paths, the headers, the bucket's layout) changes with
   [README.md](README.md) and, where it is the image's contract, with `docs/spec/` in the same pull request.
8. Source files start with the repository's SPDX licence line, as every file here does; `reuse lint` runs on the
   whole repository, and `cloud/REUSE.toml` says what was copied from others.
