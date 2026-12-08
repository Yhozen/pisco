<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
# PISCO Play's mocks: three directions

The launcher today ([cloud/apps/launcher](../../../cloud/apps/launcher)) uses the store's look: a list of games, dark.
These mocks are three directions for a look of its own, after the two references the owner gave
(RecompLauncher's site and SteamOS's gaming mode), and one of ours. They are clickable: an Effect UI app styled with
Tailwind, in [cloud/apps/launcher-mocks](../../../cloud/apps/launcher-mocks), with the kit's Tabs, Dialog, Drawer,
Progress and ListNavigation. A chosen direction moves into the launcher as it is written.

```sh
cd cloud && pnpm --filter @pisco-cloud/launcher-mocks dev     # then http://localhost:5173/
```

The games are the catalogue's ten, with the store's kinds and levels and the times we measured. The one-click chain
runs on a clock instead of PISCO: consent, then the steps of a build, then starting and the player. A build that took
minutes plays in about six seconds. Arrows, Enter and Esc work in each direction; B also takes Y (details) and M
(the menu), as a pad's buttons.

## The directions

| | A · Shelf | B · Couch | C · Cases |
|---|---|---|---|
| after | RecompLauncher | SteamOS's gaming mode | ours |
| for | a mouse, a desk | a pad, a sofa, a 1280×800 screen | either |
| the library | the last game played on top; rows by what a click takes (yours, free from its maker, in your Steam library, needs your file) | one row, installed first, then "Get more"; the focused game's colours fill the screen | the games as cases on a shelf; the focused one pulled out and turned to its face |
| a game's page | slides in from the right (Drawer) | Y raises it from the bottom (Drawer) | under the shelf, always there |
| a build | in the game's page and in Downloads, with a count on the tab | in place of the blurb; the card shows how far | in place of the blurb; the spine fills with light |
| starting | the card, breathing, then the player | the card grows to fill the screen (a view transition), then the player | the same |
| the menu | tabs: Library, Get more, Downloads | a drawer from the left | a filter: All, On this computer, Get more |

![A: the library](shots/a-library.webp)
![A: a game's page while it builds](shots/a-game-building.webp)
![B: the home screen](shots/b-home.webp)
![B: a build, from the sofa](shots/b-building.webp)
![C: the shelf](shots/c-shelf.webp)
![C: a build](shots/c-building.webp)

Every screen is in [shots/](shots): `<direction>-<state>.webp`, at 1440×900 (B at 1280×800), and `overview.webp`.
A mock opens on a state from its address, as the shots were taken: `/couch?game=tag&show=building&p=0.4`
(`show` is `consent`, `building`, `running`, `detail` or `menu`); `node scripts/shoot.mjs` in the package takes them
again.

## What all three keep

- **Title cards, not box art.** We show no art of a game we do not build (launcher/AGENTS.md). Each game's card is
  its name set in type over its colours and a motif of ours (two portals, three spots of paint, a moon); Doom's is
  a frame PISCO drew. RecompLauncher's wall of box art is the one thing of it we cannot copy, and the cards are
  made to stand in for it.
- **A click says what it costs** before it costs it: from where, how big, how long the build takes, once
  (the consent).
- **How far a game is checked** (the three bars) beside its system, everywhere a game is named.
- **The steps of a build** in the person's words, with the time we measured for that game.

## Motion

One curve for things that arrive (an exponential ease out, 0.16, 1, 0.3, 1) and short times: 140 to 260 ms for a
press or a hover, 500 to 650 ms for something that moves across (the row, a drawer, a case coming out), about 1 s
for colour that fills the screen. Only transform and opacity move, so a frame costs nothing. With "reduce motion" on,
everything is a fade or nothing. The tabs' highlight slides between tabs; B's focus glides along the row and the
backdrop cross-fades under it; C's case widens and turns its face towards the person; starting a game in B and C
grows the card into the screen with a view transition.

## Decided (2026-12-08)

The launcher ([cloud/apps/launcher](../../../cloud/apps/launcher)) is A and B, two modes of one app, as SteamOS has
a desktop mode and a gaming mode. C is set aside: ten games fill its shelf, twenty-five would not fit it, and titles
set sideways are slow to read. Its motion (a filter that re-sorts, a case turning to its face) can come back in A
and B.

- **A, for a mouse**, is the library at `/launcher/`: a game on this computer large on top, then rows. A group of
  four games or more has its own row; the smaller ones go together in "Get more", in the place of the first of
  them, so that a row of one or two games does not look empty.
- **B, for a controller**, is `/launcher/tv` and a game's page with `mode=tv`. A pad's first press in the library
  opens it, and so does the shell's `--tv`. A plays (it asks first if it must), Y opens the game's page, the menu
  leads back to the library, B goes back.
- **The cards come from the listings**: `[card]` in `recipes/<app>/listing.toml`
  ([docs/spec/catalogue.md](../../spec/catalogue.md#card)). A game without one gets colours and a motif from its name.
  `frame` (Doom) is the game's own picture; the launcher's page cannot show the site's pictures (the site's
  cross-origin policy, and `pisco serve` does not serve `/media/`), so lines stand in for it there.

![The launcher: the library](shots/launcher-library.webp)
![The launcher: a game](shots/launcher-game.webp)
![The launcher, for a controller](shots/launcher-tv.webp)
![The launcher, for a controller: getting Tag](shots/launcher-tv-consent.webp)

Still open: artwork made for each game (a commission, or the game's makers' own, with their leave) in place of the
motifs; a real controller pressed through it (the pad's mapping is tested as a function, not with a pad).
