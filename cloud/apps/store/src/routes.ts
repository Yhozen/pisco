// SPDX-License-Identifier: GPL-2.0-or-later
import { Effect, Schema } from "effect";
import { Route } from "effect/ui";

// The store's pages: on the web, and the same pages served by PISCO on a person's computer.
export const StoreRoute = Route.union({
  Home: Route.make("/"),
  // What a person looks for is in the address, so a link or a reload shows the same apps.
  Apps: Route.make("/apps", {
    search: {
      q: Schema.optional(Schema.String),
      kind: Schema.Literals(["all", "here", "free", "yours"]).pipe(
        Schema.withDecodingDefaultKey(Effect.succeed("all" as const)),
      ),
      type: Schema.Literals(["all", "game", "program"]).pipe(
        Schema.withDecodingDefaultKey(Effect.succeed("all" as const)),
      ),
      // The machines' ids, with commas between them.
      system: Schema.optional(Schema.String),
    },
  }),
  App: Route.make("/apps/:name", { params: { name: Schema.String } }),
  Check: Route.make("/check"),
  // `app`: the one a person came from, to say its own steps.
  Get: Route.make("/get", { search: { app: Schema.optional(Schema.String) } }),
  // On a person's computer, served by PISCO (S5): what is installed, what is building, and one build followed.
  Library: Route.make("/library"),
  // On the web (`where=web`, S6): a build in this tab, of the file kept in this browser by its sha256 (`input`).
  Build: Route.make("/build", {
    search: {
      job: Schema.optional(Schema.String),
      app: Schema.optional(Schema.String),
      where: Schema.optional(Schema.Literal("web")),
      input: Schema.optional(Schema.String),
    },
  }),
  NotFound: Route.make("/*"),
});

export type StoreRoute = typeof StoreRoute.Type;
