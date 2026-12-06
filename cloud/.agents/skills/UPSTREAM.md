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
| `uncomplect` | `skills/uncomplect/SKILL.md` | design reviews: finding braided responsibilities and fencing them apart |
| `investigate-a-failure` | `skills/investigate-a-failure/SKILL.md` | crashes, flaky tests, wrong output, slow runs |

## Written here

Three skills are PISCO's own, written for the store (`apps/store/PLAN.md`), not copied: GPL-2.0-or-later, as the
rest of the repository (`cloud/REUSE.toml`). No upstream skill for Effect UI existed when they were written; if one
appears, take it and record it in the table above.

| Skill | Use it for |
| --- | --- |
| `port-a-mock` | one mock screen to one Effect UI page: the mocks' CSS kept, compared with its screenshot |
| `embed-the-player` | the player's frame and its messages (`docs/player.md`) in the Stage |
| `add-a-listing` | a new app in the store: its `listing.toml`, what is derived and never typed, its picture |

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
- **uncomplect**: the braids are cloud/'s (HTTP policy, the Store service, infra imports, input decoding); the
  rat-stack braids about capabilities, machines, features and flags are dropped until cloud/ has them.
- **investigate-a-failure**: the principle files it links (not copied here) are summarised in place; the torn-read
  example is kept and labelled as rat-stack's; `docs/hosts.md` is named as this repository's own case.
