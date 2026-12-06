---
name: add-a-listing
description: Add a new app to the store: its listing (recipes/<app>/listing.toml), what the catalogue derives, and its picture. Use when an app should appear in the store's catalogue, or a card or app page shows a wrong or missing word.
---

# Add an app to the store

The store shows what the catalogue (`tools/catalogue.mjs`, its `index.json`) says. What a person reads about an
app is its listing, written beside its recipe. The keys and their rules are in
[docs/spec/catalogue.md](../../../../docs/spec/catalogue.md#listings): read that section first. The store never
holds an app's words or numbers of its own.

## 1. Write the listing

`recipes/<app>/listing.toml` (an app with no recipe yet: `listings/<app>.toml`, with `base`, `state` and `why`).
Start from one of the same `type`: `recipes/doom/listing.toml` for a game, `recipes/cowsay/listing.toml` for a
program.

- `title` is the name alone; `subtitle` tells it apart ("Atari 2600"). Not "Doom (doomgeneric with Freedoom)".
- `blurb`: one line, at most 120 characters, in a person's words. `about`: one or two short paragraphs.
- `devices`: what it takes (`keyboard`, `mouse`, `gamepad`); none for a program that only prints.
- `[get.<input>]` for each file a person gives: where to get it, and the page.
- Words of the project: app, play, run, your file, build. Not on the surface: image, recipe, base, lift, sha256,
  wasm. Machines as a person names them: "Windows, 32-bit".

## 2. Never type what is derived

`needs_gpu`, the level and its date, the bytes a click fetches, the seconds to a first picture, a build's minutes:
the catalogue derives or a release measures them. A listing that types one is wrong even when the number is right.

## 3. Its picture

- An app we build from our own sources: a frame of our own run, or for a program, what it printed (a release
  records both).
- A game we do not build from sources (Tag, MOHAA): a title card set in type, which `Poster` draws from `title`,
  `subtitle`, `year` and the machine. No box art, no frame, no footage of someone else's game.

## 4. Check it

- `node tools/catalogue.mjs` reads listings strictly: an unknown key, a missing one or a wrong kind fails.
- The store's pages are made from the catalogue at build time: build `cloud/apps/store` and look at the new card
  and app page at the three widths, light and dark (`port-a-mock`, step 5).
