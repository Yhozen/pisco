// SPDX-License-Identifier: GPL-2.0-or-later
// The Worker in miniflare with a bucket of its own, for the tests.
import { fileURLToPath } from "node:url";
import { Context, DateTime, Effect, Layer } from "effect";
import { Miniflare } from "miniflare";
import { build } from "rolldown";
import { compatibilityDate } from "../../site/src/compatibility.ts";
import type { Key } from "../src/keys.ts";
import { Runs, RunsError } from "./bucket.ts";

const here = (relative: string) => fileURLToPath(new URL(relative, import.meta.url));

type LocalBucket = Awaited<ReturnType<Miniflare["getR2Bucket"]>>;

export class LocalDebug extends Context.Service<LocalDebug, { readonly url: string; readonly bucket: LocalBucket }>()(
  "pisco-cloud/debug/LocalDebug",
) {
  static readonly with = (keys: ReadonlyArray<Key>, limits: { readonly samples: number; readonly files: number }) =>
    Layer.effect(
      LocalDebug,
      Effect.gen(function* () {
        const bundle = yield* Effect.promise(() =>
          build({ input: here("../src/worker.ts"), write: false, platform: "neutral", output: { format: "esm" } }),
        );

        const script = bundle.output[0].code;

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
                      manifest: {
                        mainModule: "worker.mjs",
                        modules: { "worker.mjs": { type: "esm", contents: script } },
                      },
                      env: {
                        RUNS: { type: "r2", name: "RUNS" },
                        KEYS: { type: "json", value: keys.map(({ label, sha256 }) => ({ label, sha256 })) },
                        SAMPLES: { type: "rate-limit", namespace: "1", simple: { limit: limits.samples, period: 60 } },
                        FILES: { type: "rate-limit", namespace: "2", simple: { limit: limits.files, period: 60 } },
                      },
                    },
                  },
                ],
              }),
          ),
          (instance) => Effect.promise(() => instance.dispose()),
        );

        const url = yield* Effect.promise(() => miniflare.ready);
        const bucket = yield* Effect.promise(() => miniflare.getR2Bucket("RUNS"));

        return LocalDebug.of({ url: url.origin, bucket });
      }),
    );
}

export const localRuns = Layer.effect(
  Runs,
  Effect.gen(function* () {
    const { bucket } = yield* LocalDebug;

    return Runs.of({
      list: (prefix) =>
        Effect.tryPromise({
          try: async () => {
            const { objects } = await bucket.list({ prefix });

            return objects.map(({ key, size, uploaded }) => ({ key, size, at: DateTime.fromDateUnsafe(uploaded) }));
          },
          catch: (cause) => new RunsError({ message: `list ${prefix}`, cause }),
        }),
      get: (key) =>
        Effect.tryPromise({
          try: async () => new Uint8Array((await (await bucket.get(key))?.arrayBuffer()) ?? new ArrayBuffer(0)),
          catch: (cause) => new RunsError({ message: `get ${key}`, cause }),
        }),
    });
  }),
);
