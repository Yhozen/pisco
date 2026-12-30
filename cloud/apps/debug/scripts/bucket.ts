// SPDX-License-Identifier: GPL-2.0-or-later
// The runs' bucket, read through Cloudflare's API with the developer's own login. The Worker has no address for it.
import { Config, Context, Effect, Layer, Option, Redacted, Schedule, Schema, Stream } from "effect";
import type { DateTime } from "effect";
import { FetchHttpClient, HttpClient, HttpClientRequest, HttpClientResponse } from "effect/http";

export class RunsError extends Schema.TaggedError<RunsError>()("RunsError", {
  message: Schema.String,
  cause: Schema.optional(Schema.Defect()),
}) {}

export interface Kept {
  readonly key: string;
  readonly size: number;
  readonly at: DateTime.Utc;
}

export class Runs extends Context.Service<
  Runs,
  {
    readonly list: (prefix: string) => Effect.Effect<ReadonlyArray<Kept>, RunsError>;
    readonly get: (key: string) => Effect.Effect<Uint8Array, RunsError>;
  }
>()("pisco-cloud/debug/Runs") {}

const Page = Schema.Struct({
  result: Schema.Array(
    Schema.Struct({ key: Schema.String, size: Schema.Number, last_modified: Schema.DateTimeUtcFromString }),
  ),
  result_info: Schema.optional(
    Schema.Struct({ cursor: Schema.optional(Schema.String), is_truncated: Schema.optional(Schema.Boolean) }),
  ),
});

const encodeKey = (key: string) => key.split("/").map(encodeURIComponent).join("/");

export const cloudflareRuns = (bucket: string) =>
  Layer.effect(
    Runs,
    Effect.gen(function* () {
      const accountId = yield* Config.String("CLOUDFLARE_ACCOUNT_ID");
      const token = yield* Config.Redacted("CLOUDFLARE_API_TOKEN");
      const objects = `https://api.cloudflare.com/client/v4/accounts/${accountId}/r2/buckets/${encodeURIComponent(bucket)}/objects`;

      const client = (yield* HttpClient.HttpClient).pipe(
        HttpClient.mapRequest(HttpClientRequest.bearerToken(Redacted.value(token))),
        HttpClient.filterStatusOk,
        HttpClient.retryTransient({ schedule: Schedule.exponential("500 millis"), times: 4 }),
      );

      const page = Effect.fnUntraced(function* (prefix: string, cursor: string) {
        const { result, result_info: info } = yield* client
          .get(objects, { urlParams: { prefix, per_page: "1000", ...(cursor === "" ? null : { cursor }) } })
          .pipe(
            Effect.flatMap(HttpClientResponse.schemaBodyJson(Page)),
            Effect.mapError((cause) => new RunsError({ message: `could not list ${prefix} in ${bucket}`, cause })),
          );

        const kept = result.map(({ key, size, last_modified: at }) => ({ key, size, at }));

        return [kept, info?.is_truncated === true ? Option.fromNullishOr(info.cursor) : Option.none<string>()] as const;
      });

      return Runs.of({
        list: Effect.fn("Runs.list")((prefix: string) =>
          Stream.runCollect(Stream.paginate("", (cursor: string) => page(prefix, cursor))),
        ),
        get: Effect.fn("Runs.get")(function* (key: string) {
          const body = yield* client.get(`${objects}/${encodeKey(key)}`).pipe(
            Effect.flatMap((response) => response.arrayBuffer),
            Effect.mapError((cause) => new RunsError({ message: `could not get ${key} from ${bucket}`, cause })),
          );

          return new Uint8Array(body);
        }),
      });
    }),
  ).pipe(Layer.provide(FetchHttpClient.layer));
