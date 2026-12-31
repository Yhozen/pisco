<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
# Notes for agents: PISCO Play

Read [README.md](README.md) and [PLAN.md](PLAN.md). The pages are in `cloud/apps/launcher` (follow
`cloud/AGENTS.md` and the store's `AGENTS.md` for Effect UI); the window is `launcher/shell`.

- A change to what the launcher asks of `pisco` is a change to `docs/spec/local.md`, in the same pull request.
- Games only; nothing special-cased for one game; title cards; no accounts or analytics (README.md, "Rules").
- Say what was checked where. A Linux sandbox has only headless Chrome and Xvfb (SwiftShader); a `.dmg` needs a Mac;
  a real controller is checked by the owner.
