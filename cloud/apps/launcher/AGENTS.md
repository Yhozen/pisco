<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
# Notes for agents: the launcher (PISCO Play)

The launcher is a library of games on a person's computer: one button from a game to playing it, a controller, the
whole window. It is static pages that `pisco serve` serves at `http://127.0.0.1:7472/launcher/`, so it is a page of
PISCO's own origin: it reaches the API with the server's token, and the player in a frame of the same origin. The
Electron shell (`launcher/shell/`, not here) is a window around these same pages. Commands: [README.md](README.md).

## Its three contracts

It is a second client of what exists, and changes none of them:

- the catalogue: [docs/spec/catalogue.md](../../../docs/spec/catalogue.md), read through `GET /v1/catalogue`;
- the local API: [docs/spec/local.md](../../../docs/spec/local.md) (apps, steam, install and its events, cancel),
  through `@pisco-cloud/local` (`cloud/packages/local`);
- the player's messages: [docs/player.md](../../../docs/player.md), through the store's Player.

## Rules

- **Games only**: the catalogue's `type` "game". **Nothing is special-cased for one game**, here or in `pisco`: a game
  that needs something is fixed in its recipe or its listing.
- **Title cards only** (`src/components/TitleCard.ts`, from the listing's `[card]`): no art of a game we do not build.
- **No accounts, no telemetry.** It talks to PISCO on this computer and to nothing else.
- **A person's file never leaves the computer.** The launcher names it and gives the command; it uploads nothing.
- **A click costs what it says.** Before a download from a game's maker, the person sees what, from where and how big
  (the catalogue's inputs) and says yes.
- **Effect UI, as the store's [AGENTS.md](../store/AGENTS.md) says**: the Model is a Schema, the chain is one tagged
  union (`src/play/chain.ts`), messages are facts, I/O is a Command. Read `node_modules/effect/AGENTS.md` and the
  UI guides first. No React, no other interface library. Its look is Tailwind (`src/launcher.css`), after
  [docs/design/launcher/](../../../docs/design/launcher/README.md): A for a mouse, B (`/tv`, `mode=tv`) for a pad.
- **Reuse, do not copy.** The catalogue's schema and words, the Player and its CSS come from `@pisco-cloud/store`
  (its CSS in a layer under Tailwind's utilities); the local API, BuildSteps and BuildProgress from
  `@pisco-cloud/local`.
- **The pad is a pure function** (`src/pad/pad.ts`): two snapshots in, actions out. It is off while a game has the
  window.

## Checks

- `pnpm check` and `pnpm test` in `cloud/`: a Story for each branch of the chain, Scenes for the screens by roles and
  names, the pad and the shelf as functions. Plant a wrong transition and watch a test fail before trusting it.
- `test/e2e/run.mjs` against a real `pisco serve` in headless Chrome, by hand (it needs pisco, Chrome and the network).
