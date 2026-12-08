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

## Not decided

- Which direction, or which parts of each: A's rows and page, B's for the sofa (the launcher's `--tv`), C's shelf.
  B and C could be one app's two modes, as SteamOS has a desktop and a gaming mode.
- Artwork made for each game (a commission, or the game's makers' own with their leave) instead of the motifs.
- The mocks pretend a real pad is pressed with the keyboard; the launcher's `Pads` already reads one.
