// SPDX-License-Identifier: GPL-2.0-or-later
// The shelf, read from PISCO each time a page shows it: what is installed changes under the page.
import { Effect, Schema } from "effect";
import { Query } from "effect/ui";
import { Local } from "@pisco-cloud/local/Local";
import { readIndex } from "@pisco-cloud/store/catalogue/Catalogue";
import { Shelf, shelve } from "./shelf.ts";

export class ShelfUnreadable extends Schema.TaggedError<ShelfUnreadable>()("ShelfUnreadable", {
  message: Schema.String,
}) {}

export class ReadShelf extends Query.Service<ReadShelf>()("launcher/ReadShelf", {
  success: Shelf,
  error: ShelfUnreadable,
  staleTime: "0 seconds",
}) {
  static readonly layer = this.toLayer(
    Effect.map(
      Local,
      (local) => () =>
        Effect.all(
          [
            local.catalogue.pipe(Effect.flatMap(readIndex)),
            local.apps,
            // Steam is a help, not a need: a PISCO that cannot read it still has the rest.
            local.steam.pipe(Effect.orElseSucceed(() => ({ libraries: [], apps: [] }))),
            local.version,
          ],
          { concurrency: "unbounded" },
        ).pipe(
          Effect.map(([catalogue, apps, steam, { builds }]) => shelve(catalogue, apps, steam, builds)),
          Effect.mapError((error) => new ShelfUnreadable({ message: error.message })),
        ),
    ),
  );
}
