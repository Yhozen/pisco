// SPDX-License-Identifier: GPL-2.0-or-later
import { Config, Console, Context, Effect, Layer, Redacted, Schedule, Schema } from "effect";
import { FetchHttpClient, HttpClient, HttpClientRequest, HttpClientResponse } from "effect/http";

export class StoreError extends Schema.TaggedError<StoreError>()("StoreError", {
  message: Schema.String,
  cause: Schema.optional(Schema.Defect()),
}) {}

export class Store extends Context.Service<
  Store,
  {
    readonly name: string;
    readonly has: (key: string) => Effect.Effect<boolean, StoreError>;
    readonly put: (key: string, body: Uint8Array, contentType: string) => Effect.Effect<void, StoreError>;
  }
>()("pisco-cloud/site/Store") {}

const Listing = Schema.Struct({
  success: Schema.Boolean,
  result: Schema.Array(Schema.Struct({ key: Schema.String })),
});

const encodeKey = (key: string) => key.split("/").map(encodeURIComponent).join("/");

// A dry run (`pnpm put --dry-run`): the tree is read and checked as for a put (its paths, its content-addressed
// names, each object's type), each object is said with its type, and nothing is sent anywhere. It needs no secret,
// and holds nothing: every object counts as put.
export const dryRunStore = (bucket: string) =>
  Layer.succeed(
    Store,
    Store.of({
      name: `${bucket} (a dry run)`,
      has: () => Effect.succeed(false),
      put: (key, body, contentType) =>
        key.startsWith("gzip/") ? Effect.void : Console.log(`${key} ${contentType} ${body.byteLength}`),
    }),
  );

export const cloudflareStore = (bucket: string) =>
  Layer.effect(
    Store,
    Effect.gen(function* () {
      const accountId = yield* Config.String("CLOUDFLARE_ACCOUNT_ID");
      const token = yield* Config.Redacted("CLOUDFLARE_API_TOKEN");
      const base = `https://api.cloudflare.com/client/v4/accounts/${accountId}/r2/buckets/${encodeURIComponent(bucket)}`;

      const client = (yield* HttpClient.HttpClient).pipe(
        HttpClient.mapRequest(HttpClientRequest.bearerToken(Redacted.value(token))),
        HttpClient.filterStatusOk,
        HttpClient.retryTransient({ schedule: Schedule.exponential("500 millis"), times: 4 }),
      );

      const has = Effect.fn("Store.has")(function* (key: string) {
        const listing = yield* client.get(`${base}/objects`, { urlParams: { prefix: key, per_page: "10" } }).pipe(
          Effect.flatMap(HttpClientResponse.schemaBodyJson(Listing)),
          Effect.mapError((cause) => new StoreError({ message: `could not look for ${key} in ${bucket}`, cause })),
        );

        return listing.result.some((object) => object.key === key);
      });

      const put = Effect.fn("Store.put")(function* (key: string, body: Uint8Array, contentType: string) {
        yield* client
          .execute(
            HttpClientRequest.put(`${base}/objects/${encodeKey(key)}`).pipe(
              HttpClientRequest.bodyUint8Array(body, contentType),
            ),
          )
          .pipe(Effect.mapError((cause) => new StoreError({ message: `could not put ${key} in ${bucket}`, cause })));
      });

      return Store.of({ name: bucket, has, put });
    }),
  ).pipe(Layer.provide(FetchHttpClient.layer));
