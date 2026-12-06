// SPDX-License-Identifier: GPL-2.0-or-later
// The catalogue, and the two questions the pages ask it. The pages are made with the answers in them; a browser
// fetches index.json only when a person goes on to a page whose answer it does not have.
import { Array as Arr, Context, Effect, Layer, Schema } from "effect";
import { HttpClient, HttpClientResponse } from "effect/http";
import { Query } from "effect/ui";
import { Apps, CatalogueApp } from "./app.ts";

export class CatalogueUnreadable extends Schema.TaggedError<CatalogueUnreadable>()("CatalogueUnreadable", {
  message: Schema.String,
}) {}

// Another schema's number is refused, as the spec asks. Apps of listed sources (docs/spec/distribution.md) may come
// without the words a page needs; there are none yet, and the store shows the official ones.
const Index = Schema.Struct({
  schema: Schema.Literal(1),
  apps: Schema.Array(Schema.Record(Schema.String, Schema.Json)),
});

const IndexOfOfficial = Schema.Struct({ apps: Apps });

const decodeIndex = Schema.decodeUnknownEffect(Index);

const decodeOfficial = Schema.decodeUnknownEffect(IndexOfOfficial);

export const readIndex = Effect.fnUntraced(
  function* (json: Schema.Json) {
    const index = yield* decodeIndex(json);
    const official = yield* decodeOfficial({ apps: index.apps.filter((app) => app["source"] === "official") });

    return official.apps;
  },
  Effect.mapError(
    (error) => new CatalogueUnreadable({ message: `the catalogue is not one we read: ${error.message}` }),
  ),
);

export class Catalogue extends Context.Service<
  Catalogue,
  { readonly apps: Effect.Effect<ReadonlyArray<CatalogueApp>, CatalogueUnreadable> }
>()("store/catalogue/Catalogue") {
  // The site's own index.json, read once for as long as the page is open.
  static readonly layerHttp = Layer.effect(
    Catalogue,
    Effect.gen(function* () {
      const http = yield* HttpClient.HttpClient;

      const apps = yield* http.get("/catalogue/index.json").pipe(
        Effect.flatMap(HttpClientResponse.filterStatusOk),
        Effect.flatMap((response) => response.json),
        Effect.mapError((error) => new CatalogueUnreadable({ message: error.message })),
        Effect.flatMap(readIndex),
        Effect.cached,
      );

      return Catalogue.of({ apps });
    }),
  );
}

export class NoSuchApp extends Schema.TaggedError<NoSuchApp>()("NoSuchApp", { name: Schema.String }) {}

export class ReadApps extends Query.Service<ReadApps>()("store/ReadApps", {
  success: Apps,
  error: CatalogueUnreadable,
  staleTime: "Infinity",
}) {
  static readonly layer = this.toLayer(Effect.map(Catalogue, (catalogue) => () => catalogue.apps));
}

export class ReadApp extends Query.Service<ReadApp>()("store/ReadApp", {
  args: { name: Schema.String },
  success: CatalogueApp,
  error: Schema.Union([CatalogueUnreadable, NoSuchApp]),
  staleTime: "Infinity",
}) {
  static readonly layer = this.toLayer(
    Effect.map(
      Catalogue,
      (catalogue) =>
        ({ name }) =>
          catalogue.apps.pipe(
            Effect.flatMap((apps) =>
              Effect.fromOption(
                Arr.findFirst(apps, (app) => app.name === name),
                () => new NoSuchApp({ name }),
              ),
            ),
          ),
    ),
  );
}
