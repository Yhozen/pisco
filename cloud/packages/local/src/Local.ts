// SPDX-License-Identifier: GPL-2.0-or-later
// PISCO on this computer, as a page of its own origin speaks to it: the local API of docs/spec/local.md. What changes
// something carries the server's token, asked for once.
import { Context, Effect, Layer, Option, Schema, Stream } from "effect";
import { Ndjson } from "effect/encoding";
import type { HttpClientError, HttpClientResponse } from "effect/http";
import { HttpClient, HttpClientRequest } from "effect/http";
import type { InstallEvent } from "./events.ts";
import { readEvent } from "./events.ts";

// Nothing answered, or what answered is not PISCO's API.
export class LocalUnreachable extends Schema.TaggedError<LocalUnreachable>()("LocalUnreachable", {
  message: Schema.String,
}) {}

// PISCO answered no: its status, and the `error` it said (what to do).
export class LocalRefused extends Schema.TaggedError<LocalRefused>()("LocalRefused", {
  status: Schema.Number,
  message: Schema.String,
}) {}

export type LocalError = LocalUnreachable | LocalRefused;

export const Version = Schema.Struct({
  pisco: Schema.String,
  abi: Schema.optionalKey(Schema.String),
  api: Schema.optionalKey(Schema.Number),
  port: Schema.optionalKey(Schema.Number),
});

export type Version = typeof Version.Type;

// An installed app, the fields a page shows; `catalogue` is its entry, as the catalogue has it (or null).
export const InstalledApp = Schema.Struct({
  name: Schema.String,
  display_name: Schema.optionalKey(Schema.NullOr(Schema.String)),
  version: Schema.optionalKey(Schema.NullOr(Schema.String)),
  platform: Schema.optionalKey(Schema.NullOr(Schema.String)),
  source: Schema.optionalKey(Schema.NullOr(Schema.String)),
  bytes: Schema.optionalKey(Schema.Number),
  own_bytes: Schema.optionalKey(Schema.Number),
  saves: Schema.optionalKey(Schema.Boolean),
  // The player's address for it.
  play: Schema.optionalKey(Schema.NullOr(Schema.String)),
});

export type InstalledApp = typeof InstalledApp.Type;

const Apps = Schema.Struct({ apps: Schema.Array(InstalledApp) });

// An app whose input Steam ships, and where Steam has it on this computer (null: not there).
export const SteamApp = Schema.Struct({
  app: Schema.String,
  input: Schema.String,
  found: Schema.NullOr(Schema.Struct({ path: Schema.String })),
  install: Schema.optionalKey(Schema.NullOr(Schema.String)),
});

export type SteamApp = typeof SteamApp.Type;

export const Steam = Schema.Struct({ libraries: Schema.Array(Schema.Unknown), apps: Schema.Array(SteamApp) });

export type Steam = typeof Steam.Type;

const noSteam: Steam = { libraries: [], apps: [] };

const Token = Schema.Struct({ token: Schema.String });

const Refusal = Schema.Struct({ error: Schema.String });

export interface Install {
  readonly app: string;
  // An input given by its path on this computer, by the input's id.
  readonly inputs?: Readonly<Record<string, string>>;
  // The person's yes to fetching an input from its publisher (the page asked them, with the URL and the size).
  readonly fetch: boolean;
}

const unreachable = (error: HttpClientError.HttpClientError | Schema.SchemaError) =>
  new LocalUnreachable({ message: error.message });

// A status other than 2xx is PISCO's no, with what it said.
const answered = (response: HttpClientResponse.HttpClientResponse) =>
  response.status >= 200 && response.status < 300
    ? Effect.succeed(response)
    : response.json.pipe(
        Effect.flatMap(Schema.decodeUnknownEffect(Refusal)),
        Effect.map(({ error }) => error),
        Effect.orElseSucceed(() => `status ${response.status}`),
        Effect.flatMap((message) => Effect.fail(new LocalRefused({ status: response.status, message }))),
      );

export class Local extends Context.Service<
  Local,
  {
    readonly version: Effect.Effect<Version, LocalError>;
    readonly token: Effect.Effect<string, LocalError>;
    readonly apps: Effect.Effect<ReadonlyArray<InstalledApp>, LocalError>;
    // The catalogue's index.json, as it is: a page reads it with its own schema.
    readonly catalogue: Effect.Effect<Schema.Json, LocalError>;
    // A PISCO without the route (older than it) has no Steam: none.
    readonly steam: Effect.Effect<Steam, LocalError>;
    // The install's events as they come; an event this page does not know is left out.
    readonly install: (install: Install) => Stream.Stream<InstallEvent, LocalError>;
    readonly cancel: (job: string) => Effect.Effect<void, LocalError>;
    readonly remove: (name: string) => Effect.Effect<void, LocalError>;
  }
>()("pisco-cloud/local/Local") {
  // Over HTTP, to `origin` (the page's own when empty: the launcher is served by PISCO).
  static readonly layerHttp = (origin = "") =>
    Layer.effect(
      Local,
      Effect.gen(function* () {
        const http = (yield* HttpClient.HttpClient).pipe(HttpClient.mapRequest(HttpClientRequest.prependUrl(origin)));

        const send = (request: HttpClientRequest.HttpClientRequest) =>
          http.execute(request).pipe(Effect.mapError(unreachable), Effect.flatMap(answered));

        const read = <S extends Schema.Top>(path: string, schema: S) =>
          send(HttpClientRequest.get(path)).pipe(
            Effect.flatMap((response) => Effect.mapError(response.json, unreachable)),
            Effect.flatMap((json) => Effect.mapError(Schema.decodeUnknownEffect(schema)(json), unreachable)),
          );

        const token = yield* read("/v1/token", Token).pipe(
          Effect.map((answer) => answer.token),
          Effect.cached,
        );

        const withToken = (request: HttpClientRequest.HttpClientRequest) =>
          Effect.flatMap(token, (t) => send(HttpClientRequest.bearerToken(request, t)));

        const install = (install: Install) =>
          withToken(
            HttpClientRequest.bodyJsonUnsafe(HttpClientRequest.post("/v1/install"), {
              app: install.app,
              inputs: install.inputs ?? {},
              fetch: install.fetch,
            }),
          ).pipe(
            Effect.map((response) =>
              response.stream.pipe(
                Stream.pipeThroughChannel(Ndjson.decode({ ignoreEmptyLines: true })),
                Stream.mapError((error) => new LocalUnreachable({ message: error.message })),
              ),
            ),
            Stream.unwrap,
            Stream.flatMap((line) => Stream.fromIterable(Option.toArray(readEvent(line)))),
          );

        return Local.of({
          version: read("/v1/version", Version),
          token,
          apps: Effect.map(read("/v1/apps", Apps), ({ apps }) => apps),
          catalogue: read("/v1/catalogue", Schema.Json),
          steam: read("/v1/steam", Steam).pipe(
            Effect.catchTag("LocalRefused", (refused) =>
              refused.status === 404 ? Effect.succeed(noSteam) : Effect.fail(refused),
            ),
          ),
          install,
          cancel: (job) =>
            Effect.asVoid(withToken(HttpClientRequest.post(`/v1/jobs/${encodeURIComponent(job)}/cancel`))),
          remove: (name) => Effect.asVoid(withToken(HttpClientRequest.delete(`/v1/apps/${encodeURIComponent(name)}`))),
        });
      }),
    );
}
