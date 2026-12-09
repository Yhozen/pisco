// SPDX-License-Identifier: GPL-2.0-or-later
// The catalogue, and the two questions the pages ask it. The pages are made with the answers in them, and shown with
// them at once; the browser then reads the site's index.json, once, and every page is drawn from that.
import { Array as Arr, Cause, Context, Effect, Layer, Option, Schema } from "effect";
import { HttpClient, HttpClientResponse } from "effect/http";
import { AsyncResult } from "effect/reactivity";
import { Query } from "effect/ui";
import { Apps, Builder, CatalogueApp } from "./app.ts";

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

const IndexBuilder = Schema.Struct({ builder: Schema.optionalKey(Schema.NullOr(Builder)) });

const decodeBuilder = Schema.decodeUnknownEffect(IndexBuilder);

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

// The index's `builder`, or null where it has none.
export const readBuilder = Effect.fnUntraced(
  function* (json: Schema.Json) {
    const { builder } = yield* decodeBuilder(json);

    return builder ?? null;
  },
  Effect.mapError(
    (error) => new CatalogueUnreadable({ message: `the catalogue's builder is not one we read: ${error.message}` }),
  ),
);

export class Catalogue extends Context.Service<
  Catalogue,
  {
    readonly apps: Effect.Effect<ReadonlyArray<CatalogueApp>, CatalogueUnreadable>;
    readonly builder: Effect.Effect<Builder | null, CatalogueUnreadable>;
  }
>()("store/catalogue/Catalogue") {
  // The site's own index.json, read once for as long as the page is open.
  static readonly layerHttp = Layer.effect(
    Catalogue,
    Effect.gen(function* () {
      const http = yield* HttpClient.HttpClient;

      const index = yield* http.get("/catalogue/index.json").pipe(
        Effect.flatMap(HttpClientResponse.filterStatusOk),
        Effect.flatMap((response) => response.json),
        Effect.mapError((error) => new CatalogueUnreadable({ message: error.message })),
        Effect.cached,
      );

      return Catalogue.of({
        apps: Effect.flatMap(index, readIndex),
        builder: Effect.flatMap(index, readBuilder),
      });
    }),
  );
}

export class NoSuchApp extends Schema.TaggedError<NoSuchApp>()("NoSuchApp", { name: Schema.String }) {}

// Not "Infinity": an answer that came in a page made at build time is then read again as the page starts. The site's
// catalogue changes without the store being built again.
const staleTime = "1 hour";

const isUnreadable = Schema.is(CatalogueUnreadable);

// When the catalogue cannot be read again, what the page was made with is still the best answer. An app that is no
// longer in it is another matter: that is an answer.
export const lastRead = <A, E>(result: AsyncResult.AsyncResult<A, E>): AsyncResult.AsyncResult<A, E> =>
  AsyncResult.isFailure(result) && Option.exists(Cause.findErrorOption(result.cause), isUnreadable)
    ? Option.getOrElse(result.previousSuccess, () => result)
    : result;

export class ReadApps extends Query.Service<ReadApps>()("store/ReadApps", {
  success: Apps,
  error: CatalogueUnreadable,
  staleTime,
}) {
  static readonly layer = this.toLayer(Effect.map(Catalogue, (catalogue) => () => catalogue.apps));
}

export class ReadApp extends Query.Service<ReadApp>()("store/ReadApp", {
  args: { name: Schema.String },
  success: CatalogueApp,
  error: Schema.Union([CatalogueUnreadable, NoSuchApp]),
  staleTime,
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

export class ReadBuilder extends Query.Service<ReadBuilder>()("store/ReadBuilder", {
  success: Schema.NullOr(Builder),
  error: CatalogueUnreadable,
  staleTime,
}) {
  static readonly layer = this.toLayer(Effect.map(Catalogue, (catalogue) => () => catalogue.builder));
}
