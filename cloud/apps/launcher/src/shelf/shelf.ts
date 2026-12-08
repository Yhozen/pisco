// SPDX-License-Identifier: GPL-2.0-or-later
// The games a person has and can get, from what PISCO says: the catalogue's games, the apps installed, and what Steam
// has. Only games (`type` "game"), and nothing said of one game that is not said of all.
import { Schema } from "effect";
import type { InstalledApp, Steam } from "@pisco-cloud/local/Local";
import type { CatalogueApp } from "@pisco-cloud/store/catalogue/app";
import { CatalogueApp as CatalogueAppSchema } from "@pisco-cloud/store/catalogue/app";

export const Game = Schema.Struct({
  app: CatalogueAppSchema,
  // Installed: the player's address for it (null when PISCO did not give one).
  installed: Schema.NullOr(Schema.Struct({ play: Schema.NullOr(Schema.String) })),
  // Steam has the file it needs, on this computer.
  inSteam: Schema.Boolean,
});

export type Game = typeof Game.Type;

export const Shelf = Schema.Array(Game);

export type Shelf = typeof Shelf.Type;

export const shelve = (
  catalogue: ReadonlyArray<CatalogueApp>,
  installed: ReadonlyArray<InstalledApp>,
  steam: Steam,
): Shelf =>
  catalogue.flatMap((app) => {
    if (app.type !== "game") {
      return [];
    }

    const here = installed.find((i) => i.name === app.name);

    return [
      {
        app,
        installed: here === undefined ? null : { play: here.play ?? null },
        inSteam: steam.apps.some((s) => s.app === app.name && s.found !== null),
      },
    ];
  });

// The groups of the library, in the order a person reads them. A game is in one.
export type GroupId = "installed" | "ready" | "free" | "steam" | "yours";

export const GROUPS: ReadonlyArray<{ readonly id: GroupId; readonly title: string; readonly what: string }> = [
  { id: "installed", title: "Installed", what: "On this computer. They start at once." },
  { id: "ready", title: "Ready", what: "Built by us. A click fetches it." },
  { id: "free", title: "Free from its maker", what: "Downloaded from its maker’s site and built here, once." },
  { id: "steam", title: "In your Steam library", what: "PISCO finds its files where Steam put them." },
  { id: "yours", title: "Needs your file", what: "Built here from a copy you have." },
];

// A game's group; null for one no click can get (built only from PISCO's source).
export const groupOf = (game: Game): GroupId | null => {
  if (game.installed !== null) {
    return "installed";
  }

  const needs: Record<CatalogueApp["needs"], GroupId | null> = {
    pull: "ready",
    publisher: "free",
    yours: game.inSteam ? "steam" : "yours",
    checkout: null,
  };

  return needs[game.app.needs];
};

export const grouped = (
  shelf: Shelf,
): ReadonlyArray<{ readonly id: GroupId; readonly title: string; readonly what: string; readonly games: Shelf }> =>
  GROUPS.flatMap((group) => {
    const games = shelf.filter((game) => groupOf(game) === group.id);

    return games.length === 0 ? [] : [{ ...group, games }];
  });
