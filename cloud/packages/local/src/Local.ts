// SPDX-License-Identifier: GPL-2.0-or-later
// PISCO on this computer, as a page of its own origin speaks to it: the local API of docs/spec/local.md. What changes
// something carries the server's token, asked for once.
import { Context, Effect, Layer, Option, Schema, Stream } from "effect";
import { Ndjson } from "effect/encoding";
import type { HttpClientError, HttpClientResponse } from "effect/http";
import { HttpClient, HttpClientRequest } from "effect/http";
import { InstallEvent, JobState } from "./events.ts";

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
  // Whether this PISCO builds apps. One for Windows only plays them; one that does not say it builds.
  builds: Schema.optionalKey(Schema.Boolean),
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
  // Whether PISCO here plays it on its native host, in a window of its own (`run`), rather than in a page.
  window: Schema.optionalKey(Schema.Boolean),
  // Other ways its page can start it, beside the usual one (docs/spec/recipe.md#starts): `&start=<id>` on `play`.
  starts: Schema.optionalKey(Schema.Array(Schema.Struct({ id: Schema.String, title: Schema.String }))),
  // The player's address for it.
  play: Schema.optionalKey(Schema.NullOr(Schema.String)),
  // Its entry in the catalogue, as the catalogue has it (null: none): a page decodes it with its own schema.
  catalogue: Schema.optionalKey(Schema.NullOr(Schema.Unknown)),
});

export type InstalledApp = typeof InstalledApp.Type;

const Apps = Schema.Struct({ apps: Schema.Array(InstalledApp) });

// An app whose input Steam ships, and where Steam has it on this computer (null: not there).
export const SteamApp = Schema.Struct({
  app: Schema.String,
  input: Schema.String,
  found: Schema.NullOr(Schema.Struct({ path: Schema.String })),
  install: Schema.optionalKey(Schema.NullOr(Schema.String)),
  // The line that has Steam's console download the input, where Steam does not install it by itself.
  depot_line: Schema.optionalKey(Schema.NullOr(Schema.String)),
  // Steam has the game here, without this input: installed for another system, or in part.
  other: Schema.optionalKey(Schema.NullOr(Schema.Struct({ path: Schema.String }))),
});

export type SteamApp = typeof SteamApp.Type;

export const Steam = Schema.Struct({ libraries: Schema.Array(Schema.Unknown), apps: Schema.Array(SteamApp) });

export type Steam = typeof Steam.Type;

// What PISCO keeps on this computer, in bytes, and the one folder it is all in (GET /v1/space).
export const Space = Schema.Struct({
  apps: Schema.Number,
  compiler: Schema.Number,
  cache: Schema.Number,
  inputs: Schema.Number,
  saves: Schema.Number,
  home: Schema.String,
});

export type Space = typeof Space.Type;

// An install the server has run or is running (GET /v1/jobs).
export const Job = Schema.Struct({
  id: Schema.String,
  app: Schema.String,
  state: JobState,
  seconds: Schema.optionalKey(Schema.NullOr(Schema.Number)),
});

export type Job = typeof Job.Type;

const Jobs = Schema.Struct({ jobs: Schema.Array(Job) });

// A file a person dropped, as PISCO kept it: by its sha256, and the apps whose recipes name it (none: not kept).
export const Kept = Schema.Struct({
  sha256: Schema.String,
  size: Schema.Number,
  kept: Schema.Boolean,
  apps: Schema.Array(Schema.Struct({ app: Schema.String, input: Schema.String })),
});

export type Kept = typeof Kept.Type;

// An app in a window of its own, as POST /v1/apps/<name>/run tells it: that it runs, then how it ended. `line`: what it
// said last, when it did not end well.
export const RunEvent = Schema.Struct({
  event: Schema.Literal("run"),
  app: Schema.String,
  state: Schema.Literals(["running", "ended"]),
  code: Schema.optionalKey(Schema.NullOr(Schema.Number)),
  seconds: Schema.optionalKey(Schema.Number),
  line: Schema.optionalKey(Schema.NullOr(Schema.String)),
});

export type RunEvent = typeof RunEvent.Type;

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

// A stream's events, one per line as PISCO writes them; a line `schema` does not know is skipped.
const linesOf = <S extends Schema.Decoder<unknown>>(
  response: Effect.Effect<HttpClientResponse.HttpClientResponse, LocalError>,
  schema: S,
) =>
  response.pipe(
    Effect.map((answer) =>
      answer.stream.pipe(
        Stream.pipeThroughChannel(Ndjson.decode({ ignoreEmptyLines: true })),
        Stream.mapError((error) => new LocalUnreachable({ message: error.message })),
      ),
    ),
    Stream.unwrap,
    Stream.flatMap((line) => Stream.fromIterable(Option.toArray(Schema.decodeUnknownOption(schema)(line)))),
  );

const eventsOf = (response: Effect.Effect<HttpClientResponse.HttpClientResponse, LocalError>) =>
  linesOf(response, InstallEvent);

const decoded =
  <S extends Schema.Top>(schema: S) =>
  (response: HttpClientResponse.HttpClientResponse) =>
    Effect.mapError(response.json, unreachable).pipe(
      Effect.flatMap((json) => Effect.mapError(Schema.decodeUnknownEffect(schema)(json), unreachable)),
    );

const installRequest = (install: Install, path: string) =>
  HttpClientRequest.bodyJsonUnsafe(HttpClientRequest.post(path), {
    app: install.app,
    inputs: install.inputs ?? {},
    fetch: install.fetch,
  });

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
    // The same install, queued, answered with its job at once: a page that goes to another follows it there.
    readonly start: (install: Install) => Effect.Effect<Job, LocalError>;
    // A job's events from its first, then as they come, until it ends: a page opened again follows the same build.
    readonly follow: (job: string) => Stream.Stream<InstallEvent, LocalError>;
    readonly jobs: Effect.Effect<ReadonlyArray<Job>, LocalError>;
    readonly space: Effect.Effect<Space, LocalError>;
    // A file the person dropped, its bytes kept by PISCO if a recipe names it.
    readonly keep: (bytes: Uint8Array) => Effect.Effect<Kept, LocalError>;
    readonly cancel: (job: string) => Effect.Effect<void, LocalError>;
    // The app started in a window of its own, on this computer; the stream lasts as long as it runs.
    readonly run: (name: string) => Stream.Stream<RunEvent, LocalError>;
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

        const install = (install: Install) => eventsOf(withToken(installRequest(install, "/v1/install")));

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
          start: (install) =>
            withToken(installRequest(install, "/v1/install?stream=0")).pipe(Effect.flatMap(decoded(Job))),
          follow: (job) => eventsOf(send(HttpClientRequest.get(`/v1/jobs/${encodeURIComponent(job)}/events`))),
          jobs: Effect.map(read("/v1/jobs", Jobs), ({ jobs }) => jobs),
          space: read("/v1/space", Space),
          keep: (bytes) =>
            withToken(
              HttpClientRequest.bodyUint8Array(HttpClientRequest.put("/v1/inputs"), bytes, "application/octet-stream"),
            ).pipe(Effect.flatMap(decoded(Kept))),
          cancel: (job) =>
            Effect.asVoid(withToken(HttpClientRequest.post(`/v1/jobs/${encodeURIComponent(job)}/cancel`))),
          run: (name) =>
            linesOf(withToken(HttpClientRequest.post(`/v1/apps/${encodeURIComponent(name)}/run`)), RunEvent),
          remove: (name) => Effect.asVoid(withToken(HttpClientRequest.delete(`/v1/apps/${encodeURIComponent(name)}`))),
        });
      }),
    );
}
