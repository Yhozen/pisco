// SPDX-License-Identifier: GPL-2.0-or-later
import { Effect, Schema } from "effect";
import { Route } from "effect/ui";

// The store's pages on the web. Check and Get say they are not here until their step (PLAN.md) lands.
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
  Get: Route.make("/get"),
  NotFound: Route.make("/*"),
});

export type StoreRoute = typeof StoreRoute.Type;
