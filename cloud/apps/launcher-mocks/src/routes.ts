// SPDX-License-Identifier: GPL-2.0-or-later
import { Schema } from "effect";
import { Route } from "effect/ui";
import { Show } from "./play.ts";

// Each direction opens on a game and a state from its address, for screenshots: `?game=tag&show=building&p=0.6`.
const search = {
  game: Schema.optional(Schema.String),
  show: Schema.optional(Show),
  p: Schema.optional(Schema.String),
};

export const MockRoute = Route.union({
  Index: Route.make("/"),
  Shelf: Route.make("/shelf", { search }),
  Couch: Route.make("/couch", { search }),
  Cases: Route.make("/cases", { search }),
  NotFound: Route.make("/*"),
});

export type MockRoute = typeof MockRoute.Type;
