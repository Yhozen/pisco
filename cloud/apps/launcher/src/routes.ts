// SPDX-License-Identifier: GPL-2.0-or-later
import { Schema } from "effect";
import { Route } from "effect/ui";

// The launcher's pages, below /launcher/ (the browser's Router is given that base). Two modes of the same pages
// (docs/design/launcher/): for a mouse (the library at /), and for a controller (the row at /tv, and a game's page with
// `mode=tv`).
export const LauncherRoute = Route.union({
  Library: Route.make("/"),
  Tv: Route.make("/tv"),
  // `then=play`: start the game at once (a pisco://play/<name> link, the store's "Play on this computer", A on a game
  // in the controller mode).
  Game: Route.make("/game/:name", {
    params: { name: Schema.String },
    search: { then: Schema.optional(Schema.Literal("play")), mode: Schema.optional(Schema.Literal("tv")) },
  }),
  NotFound: Route.make("/*"),
});

export type LauncherRoute = typeof LauncherRoute.Type;
