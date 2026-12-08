// SPDX-License-Identifier: GPL-2.0-or-later
import { Schema } from "effect";
import { Route } from "effect/ui";

// The launcher's pages, below /launcher/ (the browser's Router is given that base).
export const LauncherRoute = Route.union({
  Library: Route.make("/"),
  // `then=play`: start the game at once (a pisco://play/<name> link, the store's "Play on this computer").
  Game: Route.make("/game/:name", {
    params: { name: Schema.String },
    search: { then: Schema.optional(Schema.Literal("play")) },
  }),
  NotFound: Route.make("/*"),
});

export type LauncherRoute = typeof LauncherRoute.Type;
