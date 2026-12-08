# Agent skills: where they came from

## Source

[joelhooks/rat-stack](https://github.com/joelhooks/rat-stack), `skills/` at
`6ca2d60467d6c166580ca0343bcae2f3eca5b790` (2026-12-03), copied by hand on 2026-12-04. MIT licence, copyright (c)
2026 Joel Hooks; `LICENSE` in this folder is rat-stack's licence file. https://ratstack.sh/llms.txt is the reference
they point to.

| Skill | Upstream | Use it for |
| --- | --- | --- |
| `learn-alchemy` | `skills/learn-alchemy/SKILL.md` | the Pisco stack, its state store, reading a plan without changing anything |
| `test-behaviour` | `skills/test-behaviour/SKILL.md` | picking a test's shape; planting a bug |

## Written here

Two skills are PISCO's own, written for the store (`apps/store/AGENTS.md`), not copied: GPL-2.0-or-later, as the
rest of the repository (`cloud/REUSE.toml`). No upstream skill for Effect UI existed when they were written; if one
appears, take it and record it in the table above.

| Skill | Use it for |
| --- | --- |
| `port-a-mock` | one mock screen to one Effect UI page: the mocks' CSS kept, compared with its screenshot |
| `add-a-listing` | a new app in the store: its `listing.toml`, what is derived and never typed, its picture |

## Removed

On 2026-12-08, as unused: nothing in cloud/'s notes or in another skill sent an agent to them, and none had changed
since it was added.

- `uncomplect` and `investigate-a-failure` (rat-stack's `skills/uncomplect/`, `skills/investigate-a-failure/`):
  methods for design reviews and for finding a failure's cause, with little of cloud/ in them.
- `embed-the-player` (written here): the Player is built (`apps/store/src/player/`), with other message names than
  the skill gave. The player's contract is `docs/player.md`.

## Ownership

These are owned copies, adapted to cloud/. No skills CLI manages them: an update by a CLI would replace the
adaptations. To take an upstream change, diff rat-stack's `skills/` between the commit above and the new one, port
what applies, and update this file.

## Layout

`cloud/.agents/skills/<name>/` holds the files; `cloud/.claude/skills/<name>` is a relative link to it. Edit the
files under `.agents/skills/`.

## What was changed, and why

Every skill: rat-stack's file names, commands and pages (its `VISION.md`, `.brain/`, Foldkit client, capabilities,
cartridges, its lint plugins) are replaced by cloud/'s, or said not to exist here ("No fence yet"); the site-rendered
code excerpts, empty in a checkout, are replaced by excerpts of cloud/'s tests; the `plain` and `diagram` front
matter, used by rat-stack's site, is dropped.

- **learn-alchemy**: rewritten around the Pisco stack: its own state store and why, a plan with `CI=true` that
  cannot change the account, agents never deploy, and the gotchas found while building it.
- **test-behaviour**: the Foldkit Scene section is dropped (no interface here yet); the HTTP section is new: the real
  Worker in miniflare, and the same checks run against the deployed site.
