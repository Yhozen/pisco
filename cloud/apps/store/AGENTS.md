<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
# Notes for agents: the store's frontend

This folder is PISCO's store: the catalogue and the apps that run from a link on the web, and a person's library
when PISCO serves it from their computer. The design is decided: [docs/design/store.md](../../../docs/design/store.md)
and the mocks beside it, direction "Index".

## Effect UI

Read the Effect section of [cloud/AGENTS.md](../../AGENTS.md) first. For the interface, read
`node_modules/effect/ai-docs/src/90_ui/01_basics/LLMS.md` (in `cloud/`) before any component, then the page the task
needs; `90_ui/index.md` lists them.

Effect UI's APIs are marked experimental and may change in a minor release. `effect` is pinned exactly; when a
guide and the installed source disagree, the source is right. Do not use Foldkit, React, or another interface
library, and do not take Effect UI code from memory or from the web.

## The rules of this frontend

- **The mocks are the design.** The components keep the mocks' names (SiteBar, TabBar, KindBadge, LevelMeter,
  Poster, AppCard, Stage, Player, FileDrop, BuildStep, Facts, Command) and their look. A change to how something
  looks is a change to the design: say so in the pull request, with before and after.
- **Styles are Tailwind classes, in the TypeScript.** `src/theme.css` is the mocks' `tokens.css` as Tailwind's theme
  (colours, sizes, motion, light and dark), shared with the launcher; `src/ui/style.ts` has the classes more than
  one page uses (type roles, layout, `button(tone, size)`). There is no other CSS file. A class string is written
  whole, as Tailwind reads the source to find them; a value that changes with the data picks one of a few whole
  strings (a `Map`, as `marks.ts` does). State shows through `data-*` and `aria-*` attributes the classes read
  (`data-[state=done]:`, `aria-[current=page]:`), which the tests use too.
- **The logo is the real one**: [docs/img/pisco.png](../../../docs/img/pisco.png), the glass of pisco on ice. It
  is the mark in the site's bar, the page's icon and the picture a shared link shows. It is the only version (256
  pixels): scale it down, never up, never redraw it. An orange dot means "running", never the logo.
- **One direction of data.** The Model is a Schema. Messages are facts that happened (`ClickedPlay`,
  `PlayerReportedFirstFrame`), never orders. `init`, `update` and `view` are pure; everything else is a Command
  that comes back as a Message, a failure included. A page's state is a tagged union, never a set of booleans.
- **No network in a view, no server of ours.** Every page is made at build time from the catalogue
  ([docs/spec/](../../../docs/spec/README.md) has its format) and then hydrated; the browser then reads the site's
  `index.json` once, and what it says wins (`src/catalogue/Catalogue.ts`). On a person's computer the same
  pages talk to `pisco`'s local server. There is no database and no analytics.
- **A click costs what it says.** Nothing of an app is fetched before the click. A number on the screen (the
  megabytes a click fetches, the seconds to a first picture, a build's minutes) comes from the catalogue, where it
  was measured; never type one in.
- **The player is a frame, not a component of ours.** It is the page of `web/browser`, in an iframe of the same
  origin, spoken to by messages (its contract is [docs/player.md](../../../docs/player.md)). It starts on a click, fades in
  over its poster, and lends the keyboard back when asked.
- **The words a person meets**: app, play, run, your file, build; "Runs here", "Free download", "Your copy";
  "Plays", "Starts", "Builds". Not on the surface: image, recipe, base, lift, sha256, wasm. Machines are named as a
  person names them ("Windows, 32-bit"). Write in the project's plain style: short sentences, what was measured,
  no marketing.
- **Nothing of someone else's game**: no box art, no frame, no footage of an app we do not build from our own
  sources. Such an app has a title card set in type.
- **A person's file never leaves their computer**, and the store says so where it matters. Its fingerprint is
  computed in the page.
- **Keyboard, contrast, reduced motion** are part of done. The motion rules are in `docs/design/store.md`.

## Checks

- `cloud/`'s lint (oxlint with `@cloudflare/oxlint-config` and anti-slop, its Effect rules included) and format
  check pass. Fix what they report; a rule turned off for one line says why.

- A Story for every `update` that has a branch; a Scene for every page, driven by roles and names, not by classes.
  Plant a wrong transition and watch the test fail before trusting it.
- Each page against its mock's screenshot (`docs/design/store/shots/`), at phone, tablet and desktop widths, light
  and dark.
- The page is usable before any app is fetched.
- Not checked yet: a real phone, Safari, Windows, and the Mac's own fonts (the screenshots use Inter, Source Serif 4
  and JetBrains Mono in their place).
