// SPDX-License-Identifier: GPL-2.0-or-later
// The Local service against a PISCO written out from docs/spec/local.md: what it sends, and what it makes of the answers.
import { assert, describe, it } from "@effect/vitest";
import type { Schema } from "effect";
import { Effect, Layer, Predicate, Ref, Stream } from "effect";
import { HttpClient, HttpClientResponse } from "effect/http";
import { readFileSync } from "node:fs";
import { Local } from "../src/Local.ts";

const origin = "http://127.0.0.1:7472";

const recording = readFileSync(new URL("fixtures/hello32-install.ndjson", import.meta.url), "utf8");

interface Seen {
  readonly method: string;
  readonly path: string;
  readonly authorization: string | undefined;
  readonly body: string;
}

const json = (status: number, body: Schema.Json) =>
  new Response(JSON.stringify(body), { status, headers: { "Content-Type": "application/json" } });

// A PISCO that answers by route. `steam`: whether it has GET /v1/steam (a PISCO older than it does not).
const pisco = (seen: Ref.Ref<ReadonlyArray<Seen>>, options: { readonly steam: boolean }) =>
  Layer.succeed(
    HttpClient.HttpClient,
    HttpClient.make((request, url) =>
      Effect.gen(function* () {
        const body = Predicate.isTagged(request.body, "Uint8Array") ? new TextDecoder().decode(request.body.body) : "";
        const authorized = request.headers["authorization"] === "Bearer t0ken";
        yield* Ref.update(seen, (all) => [
          ...all,
          { method: request.method, path: url.pathname, authorization: request.headers["authorization"], body },
        ]);

        const route = `${request.method} ${url.pathname}`;

        const answer =
          route === "GET /v1/space"
            ? json(200, { apps: 50, compiler: 600, cache: 80, inputs: 27, saves: 0, home: "/h" })
            : route === "GET /v1/jobs"
              ? json(200, { jobs: [{ id: "j1", app: "hello32", state: "running", events: 12, seconds: 3.5 }] })
              : route === "GET /v1/jobs/j1/events"
                ? new Response(recording)
                : route === "PUT /v1/inputs" && authorized
                  ? json(200, { sha256: "ab", size: 5, kept: true, apps: [{ app: "tag", input: "setup" }] })
                  : route === "POST /v1/install" && url.search === "?stream=0" && authorized
                    ? json(202, { id: "j2", app: "tag", state: "queued", events: 1, seconds: null })
                    : route === "GET /v1/token"
                      ? json(200, { token: "t0ken" })
                      : route === "GET /v1/apps"
                        ? json(200, {
                            apps: [{ name: "doom", version: "1", play: "/play/0.3.0/?app=doom", future: 1 }],
                          })
                        : route === "GET /v1/steam" && options.steam
                          ? json(200, {
                              libraries: [],
                              apps: [
                                { app: "daggerfall", input: "game", found: { path: "/s" } },
                                {
                                  app: "temple",
                                  input: "engine",
                                  steam: 7,
                                  found: null,
                                  install: "steam://install/7",
                                  depot_line: "download_depot 7 72 5",
                                  other: { path: "/s/Temple", depots: [71] },
                                },
                              ],
                            })
                          : route === "POST /v1/apps/rays/run" && authorized
                            ? new Response(
                                `${JSON.stringify({ event: "run", app: "rays", state: "running" })}\n${JSON.stringify({ event: "wait" })}\n${JSON.stringify({ event: "run", app: "rays", state: "ended", code: 0, seconds: 61.5, line: null, log: "/h/logs/rays.log" })}\n`,
                              )
                            : route === "POST /v1/install" && request.headers["authorization"] === "Bearer t0ken"
                              ? new Response(
                                  `${JSON.stringify({ event: "job", id: "j1", app: "hello32", state: "queued" })}\n${recording}`,
                                )
                              : route === "POST /v1/install"
                                ? json(401, { error: "this changes something: it needs the token" })
                                : json(404, { error: `${route}: not a path of the API` });

        return HttpClientResponse.fromWeb(request, answer);
      }),
    ),
  );

const run = <A, E>(
  steam: boolean,
  f: (local: Local["Service"], seen: Ref.Ref<ReadonlyArray<Seen>>) => Effect.Effect<A, E>,
) =>
  Effect.gen(function* () {
    const seen = yield* Ref.make<ReadonlyArray<Seen>>([]);

    const local = yield* Effect.provide(
      Local.useSync((service) => service),
      Local.layerHttp(origin).pipe(Layer.provide(pisco(seen, { steam }))),
    );

    return yield* f(local, seen);
  });

describe("Local", () => {
  it.effect("an app in a window of its own: that it runs, then how it ended, with the token", () =>
    run(true, (local, seen) =>
      Effect.gen(function* () {
        const events = yield* Stream.runCollect(local.run("rays"));
        assert.deepStrictEqual(
          [...events].map((event) => [event.state, event.code]),
          [
            ["running", undefined],
            ["ended", 0],
          ],
        );
        const sent = (yield* Ref.get(seen)).find((request) => request.path === "/v1/apps/rays/run");
        assert.deepStrictEqual([sent?.method, sent?.authorization, sent?.body], ["POST", "Bearer t0ken", ""]);
      }),
    ),
  );

  it.effect(
    "the library's calls: space and jobs read; a dropped file kept and an install started, with the token",
    () =>
      run(true, (local, seen) =>
        Effect.gen(function* () {
          const space = yield* local.space;
          const jobs = yield* local.jobs;
          const kept = yield* local.keep(new TextEncoder().encode("hello"));
          const job = yield* local.start({ app: "tag", fetch: false });
          const followed = yield* Stream.runCollect(local.follow("j1"));

          assert.deepStrictEqual([space.compiler, space.home], [600, "/h"]);
          assert.deepStrictEqual(jobs, [{ id: "j1", app: "hello32", state: "running", seconds: 3.5 }]);
          assert.deepStrictEqual(kept.apps, [{ app: "tag", input: "setup" }]);
          assert.deepStrictEqual([job.id, job.state], ["j2", "queued"]);
          // The same events a stream from POST /v1/install gives: a page opened again follows the same build.
          assert.strictEqual(followed.length, 69);

          const sent = yield* Ref.get(seen);
          const put = sent.find(({ method }) => method === "PUT");
          assert.deepStrictEqual([put?.path, put?.authorization, put?.body], ["/v1/inputs", "Bearer t0ken", "hello"]);
        }),
      ),
  );

  it.effect("an install: the token asked once, sent as a bearer, the body as the spec has it, the events decoded", () =>
    run(true, (local, seen) =>
      Effect.gen(function* () {
        const events = yield* Stream.runCollect(local.install({ app: "hello32", fetch: false }));
        yield* local.cancel("j1").pipe(Effect.ignore);

        assert.strictEqual(events.length, 70);
        assert.deepStrictEqual(events[0], { event: "job", id: "j1", app: "hello32", state: "queued" });
        assert.strictEqual(events.at(-1)?.event, "done");

        const sent = yield* Ref.get(seen);
        assert.deepStrictEqual(
          sent.map(({ authorization, method, path }) => [method, path, authorization]),
          [
            ["GET", "/v1/token", undefined],
            ["POST", "/v1/install", "Bearer t0ken"],
            ["POST", "/v1/jobs/j1/cancel", "Bearer t0ken"],
          ],
        );
        assert.deepStrictEqual(JSON.parse(sent[1]?.body ?? ""), { app: "hello32", inputs: {}, fetch: false });
      }),
    ),
  );

  it.effect("PISCO's no is a LocalRefused with what it said", () =>
    run(true, (local) =>
      Effect.gen(function* () {
        const error = yield* Effect.flip(local.remove("doom"));
        assert.strictEqual(error._tag, "LocalRefused");
        assert.strictEqual(error.message, "DELETE /v1/apps/doom: not a path of the API");
      }),
    ),
  );

  it.effect("the apps installed, a field it does not know ignored", () =>
    run(true, (local) =>
      Effect.gen(function* () {
        assert.deepStrictEqual(yield* local.apps, [{ name: "doom", version: "1", play: "/play/0.3.0/?app=doom" }]);
      }),
    ),
  );

  it.effect("Steam: what it found; a PISCO without the route has none", () =>
    Effect.gen(function* () {
      const found = yield* run(true, (local) => local.steam);
      assert.deepStrictEqual(found.apps[0]?.found, { path: "/s" });
      // Not there, but the game is, without this part: the line that downloads it.
      assert.strictEqual(found.apps[1]?.depot_line, "download_depot 7 72 5");
      assert.deepStrictEqual(found.apps[1]?.other, { path: "/s/Temple" });

      const none = yield* run(false, (local) => local.steam);
      assert.deepStrictEqual(none, { libraries: [], apps: [] });
    }),
  );
});
