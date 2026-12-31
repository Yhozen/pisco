// SPDX-License-Identifier: GPL-2.0-or-later
// The runs' bucket, read through Cloudflare's API. The Worker has no address for it.
import { Context, Effect, Layer, Option, Schedule, Schema, Stream } from "effect";
import { HttpClient, HttpClientResponse } from "effect/http";
import { Account } from "./account.ts";

export class RunFile extends Schema.Class<RunFile>("pisco-cloud/debug/RunFile")({
  key: Schema.String,
  size: Schema.Int,
  last_modified: Schema.DateTimeUtcFromString,
}) {}

export class RunFilesError extends Schema.TaggedError<RunFilesError>()("RunFilesError", {
  message: Schema.String,
  cause: Schema.Defect(),
}) {}

const Page = Schema.Struct({
  result: Schema.Array(RunFile),
  result_info: Schema.optionalKey(
    Schema.Struct({ cursor: Schema.optionalKey(Schema.String), is_truncated: Schema.optionalKey(Schema.Boolean) }),
  ),
});

export class RunFiles extends Context.Service<
  RunFiles,
  {
    readonly list: (prefix: string) => Effect.Effect<ReadonlyArray<RunFile>, RunFilesError>;
    readonly get: (key: string) => Effect.Effect<Uint8Array, RunFilesError>;
  }
>()("pisco-cloud/debug/RunFiles") {
  static readonly layerAccount = (bucket: string) =>
    Layer.effect(
      RunFiles,
      Effect.gen(function* () {
        const account = yield* Account;

        const client = HttpClient.retryTransient(account.client, {
          schedule: Schedule.exponential("500 millis"),
          times: 4,
        });

        const objects = `/r2/buckets/${encodeURIComponent(bucket)}/objects`;

        const page = Effect.fnUntraced(function* (prefix: string, cursor: Option.Option<string>) {
          const { result, result_info: info } = yield* client
            .get(objects, { urlParams: { prefix, per_page: "1000", cursor: Option.getOrUndefined(cursor) } })
            .pipe(Effect.flatMap(HttpClientResponse.schemaBodyJson(Page)));

          const next = info?.is_truncated === true ? Option.fromUndefinedOr(info.cursor) : Option.none<string>();

          return [result, Option.map(next, Option.some)] as const;
        });

        const list = Effect.fn("RunFiles.list")((prefix: string) =>
          Stream.paginate(Option.none<string>(), (cursor) => page(prefix, cursor)).pipe(
            Stream.runCollect,
            Effect.mapError((cause) => new RunFilesError({ message: `could not list ${prefix} in ${bucket}`, cause })),
          ),
        );

        const get = Effect.fn("RunFiles.get")((key: string) =>
          client.get(`${objects}/${key.split("/").map(encodeURIComponent).join("/")}`).pipe(
            Effect.flatMap((response) => response.arrayBuffer),
            Effect.map((body) => new Uint8Array(body)),
            Effect.mapError((cause) => new RunFilesError({ message: `could not get ${key} from ${bucket}`, cause })),
          ),
        );

        return RunFiles.of({ list, get });
      }),
    ).pipe(Layer.provide(Account.layer));
}
