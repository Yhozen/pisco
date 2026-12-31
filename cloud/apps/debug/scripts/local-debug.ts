// SPDX-License-Identifier: GPL-2.0-or-later
// The Worker as it is deployed (Alchemy's own bundle of it), in miniflare with a bucket and a database of its own, for the tests.
import { fileURLToPath } from "node:url";
import { NodeServices } from "@effect/platform-node";
import { Context, DateTime, Effect, FileSystem, Layer } from "effect";
import { Miniflare } from "miniflare";
// By its path: the package does not export its bundler, and a bundle made another way would be another Worker.
import { WorkerBundle } from "../node_modules/@alchemy.run/cloudflare/lib/Workers/Sources/Rolldown.js";
import { compatibilityDate } from "../../site/src/compatibility.ts";
import { DatabaseError, TestersDatabase } from "./enrolment.ts";
import { RunFile, RunFiles, RunFilesError } from "./run-files.ts";

const here = (relative: string) => fileURLToPath(new URL(relative, import.meta.url));

const bundled = Effect.gen(function* () {
  const bundler = yield* WorkerBundle;

  const { files } = yield* bundler.build({
    id: "Debug",
    main: here("../src/worker.ts"),
    compatibility: { date: compatibilityDate, flags: ["nodejs_compat"] },
    entry: { kind: "effect", exports: {} },
    stack: { name: "Pisco", stage: "test" },
    extraOptions: undefined,
    rules: undefined,
  });

  const modules = files.filter(({ path }) => path.endsWith(".js"));

  return {
    mainModule: files[0].path,
    modules: Object.fromEntries(
      modules.map(({ path, content }) => [path, { type: "esm" as const, contents: Buffer.from(content) }]),
    ),
  };
});

export interface Limits {
  readonly samples: number;
  readonly files: number;
}

export class LocalDebug extends Context.Service<
  LocalDebug,
  {
    readonly url: string;
    readonly bucket: Awaited<ReturnType<Miniflare["getR2Bucket"]>>;
    readonly database: Awaited<ReturnType<Miniflare["getD1Database"]>>;
  }
>()("pisco-cloud/debug/LocalDebug") {
  static readonly with = ({ samples, files }: Limits) =>
    Layer.effect(
      LocalDebug,
      Effect.gen(function* () {
        const fs = yield* FileSystem.FileSystem;
        const manifest = yield* bundled;
        const migration = yield* fs.readFileString(here("../migrations/0001_testers.sql"));

        const miniflare = yield* Effect.acquireRelease(
          Effect.sync(
            () =>
              new Miniflare({
                port: 0,
                workers: [
                  {
                    config: {
                      name: "debug",
                      compatibilityDate,
                      compatibilityFlags: ["nodejs_compat"],
                      manifest,
                      env: {
                        ALCHEMY_PHASE: { type: "text", value: "runtime" },
                        DebugRuns: { type: "r2", name: "DebugRuns" },
                        DebugTesters: { type: "d1", id: "DebugTesters" },
                        SAMPLES: { type: "rate-limit", namespace: "7201", simple: { limit: samples, period: 60 } },
                        FILES: { type: "rate-limit", namespace: "7202", simple: { limit: files, period: 60 } },
                      },
                    },
                  },
                ],
              }),
          ),
          (instance) => Effect.promise(() => instance.dispose()),
        );

        const { origin } = yield* Effect.promise(() => miniflare.ready);
        const bucket = yield* Effect.promise(() => miniflare.getR2Bucket("DebugRuns"));
        const database = yield* Effect.promise(() => miniflare.getD1Database("DebugTesters"));
        yield* Effect.promise(() => database.prepare(migration).run());

        return LocalDebug.of({ url: origin, bucket, database });
      }),
    ).pipe(Layer.provide(NodeServices.layer));
}

/** The scripts' services over the local bucket and database, in place of Cloudflare's API. */
export const localAccount = Layer.mergeAll(
  Layer.effect(
    RunFiles,
    Effect.map(LocalDebug, ({ bucket }) =>
      RunFiles.of({
        list: (prefix) =>
          Effect.tryPromise({
            try: () => bucket.list({ prefix }),
            catch: (cause) => new RunFilesError({ message: `list ${prefix}`, cause }),
          }).pipe(
            Effect.map(({ objects }) =>
              objects.map(
                ({ key, size, uploaded }) =>
                  new RunFile({ key, size, last_modified: DateTime.fromDateUnsafe(uploaded) }),
              ),
            ),
          ),
        get: (key) =>
          Effect.tryPromise({
            try: async () => new Uint8Array((await (await bucket.get(key))?.arrayBuffer()) ?? new ArrayBuffer(0)),
            catch: (cause) => new RunFilesError({ message: `get ${key}`, cause }),
          }),
      }),
    ),
  ),
  Layer.effect(
    TestersDatabase,
    Effect.map(LocalDebug, ({ database }) =>
      TestersDatabase.of({
        run: (sql, values) =>
          Effect.tryPromise({
            try: async () => {
              const { results } = await database
                .prepare(sql)
                .bind(...values)
                .all();

              return results;
            },
            catch: (cause) => new DatabaseError({ message: sql, cause }),
          }),
      }),
    ),
  ),
);
