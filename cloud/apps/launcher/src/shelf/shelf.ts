// SPDX-License-Identifier: GPL-2.0-or-later
// The games a person has and can get, from what PISCO says: the catalogue's games, the apps installed, and what Steam
// has. Only games (`type` "game"), and nothing said of one game that is not said of all.
import { Schema } from "effect";
import type { InstalledApp, Steam } from "@pisco-cloud/local/Local";
import { SteamApp } from "@pisco-cloud/local/Local";
import type { CatalogueApp } from "@pisco-cloud/store/catalogue/app";
import { CatalogueApp as CatalogueAppSchema } from "@pisco-cloud/store/catalogue/app";

export const Game = Schema.Struct({
  app: CatalogueAppSchema,
  // Installed: the player's address for it (null when PISCO did not give one), and whether PISCO here plays it in a
  // window of its own instead (its native host: docs/native-host.md).
  // `starts`: the other ways its page can start it.
  installed: Schema.NullOr(
    Schema.Struct({
      play: Schema.NullOr(Schema.String),
      window: Schema.Boolean,
      starts: Schema.optionalKey(Schema.Array(Schema.Struct({ id: Schema.String, title: Schema.String }))),
    }),
  ),
  // Its inputs that Steam ships, and whether Steam has each here. Steam can ship a game in parts, each an input.
  steam: Schema.Array(SteamApp),
  // It has to be built, and the PISCO here builds nothing (it is for Windows): another computer's PISCO builds it.
  elsewhere: Schema.optionalKey(Schema.Boolean),
});

export type Game = typeof Game.Type;

const yours = ({ app }: Game) => app.inputs.filter(({ how }) => how === "yours");

// What the person still has to get: the inputs of theirs that Steam does not have here.
export const missing = (game: Game) =>
  yours(game).filter(({ id }) => !game.steam.some(({ found, input }) => input === id && found !== null));

export const hasPart = (game: Game) => missing(game).length < yours(game).length;

// What its makers give to anybody, and PISCO downloads from them once the person says yes.
export const fromMakers = ({ app }: Game) => app.inputs.filter(({ how }) => how === "publisher");

export const Shelf = Schema.Array(Game);

export type Shelf = typeof Shelf.Type;

export const shelve = (
  catalogue: ReadonlyArray<CatalogueApp>,
  installed: ReadonlyArray<InstalledApp>,
  steam: Steam,
  builds = true,
): Shelf =>
  catalogue.flatMap((app) => {
    if (app.type !== "game") {
      return [];
    }

    const here = installed.find((i) => i.name === app.name);

    return [
      {
        app,
        installed:
          here === undefined
            ? null
            : {
                play: here.play ?? null,
                window: here.window === true,
                ...((here.starts ?? []).length > 0 ? { starts: here.starts } : null),
              },
        steam: steam.apps.filter((s) => s.app === app.name),
        ...(!builds && here === undefined && (app.needs === "publisher" || app.needs === "yours")
          ? { elsewhere: true }
          : null),
      },
    ];
  });

// The groups of the library, in the order a person reads them. A game is in one.
export type GroupId = "installed" | "ready" | "free" | "steam" | "yours" | "elsewhere";

export const GROUPS: ReadonlyArray<{ readonly id: GroupId; readonly title: string; readonly what: string }> = [
  { id: "installed", title: "Installed", what: "On this computer. They start at once." },
  { id: "ready", title: "Ready", what: "Built by us. A click fetches it." },
  { id: "free", title: "Free from its maker", what: "Downloaded from its maker’s site and built here, once." },
  { id: "steam", title: "In your Steam library", what: "PISCO finds its files where Steam put them." },
  { id: "yours", title: "Needs your file", what: "Built here from a copy you have." },
  {
    id: "elsewhere",
    title: "Built on another computer",
    what: "This PISCO plays them once Linux, WSL or a Mac built them.",
  },
];

// A game's group; null for one no click can get (built only from PISCO's source).
export const groupOf = (game: Game): GroupId | null => {
  if (game.installed !== null) {
    return "installed";
  }

  if (game.elsewhere === true) {
    return "elsewhere";
  }

  const needs: Record<CatalogueApp["needs"], GroupId | null> = {
    pull: "ready",
    publisher: "free",
    yours: missing(game).length === 0 ? "steam" : "yours",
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

// The library's rows (docs/design/launcher/, direction A): what is installed, then each group with enough games to
// fill a row, then the rest together. A row of one or two games looks empty.
export const FULL_ROW = 4;

export interface Row {
  readonly id: GroupId | "more";
  readonly title: string;
  readonly what: string;
  readonly games: Shelf;
}

export const rows = (shelf: Shelf): ReadonlyArray<Row> => {
  const groups = grouped(shelf).filter((group) => group.id !== "installed");
  const rest = groups.filter((group) => group.games.length < FULL_ROW).flatMap((group) => group.games);
  const more: Row = { id: "more", title: "Get more", what: "Each says what getting it takes.", games: rest };
  // The small groups together take the place of the first of them: a click's cost decides the order, not a count.
  const first = groups.findIndex((group) => group.games.length < FULL_ROW);

  return groups.flatMap((group, i): ReadonlyArray<Row> => {
    if (group.games.length >= FULL_ROW) {
      return [group];
    }

    return i === first ? [more] : [];
  });
};

// Installed first, then what a click can get, as the controller mode's one row has them.
export const inOrder = (shelf: Shelf): Shelf =>
  GROUPS.flatMap((group) => shelf.filter((game) => groupOf(game) === group.id));
