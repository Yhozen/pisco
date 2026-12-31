// SPDX-License-Identifier: GPL-2.0-or-later
import { fileURLToPath } from "node:url";
import { Context, Effect, Layer } from "effect";
import { Miniflare } from "miniflare";
import { build } from "rolldown";
import { Store, StoreError } from "./store.ts";
import { compatibilityDate } from "../src/compatibility.ts";

const here = (relative: string) => fileURLToPath(new URL(relative, import.meta.url));

type LocalBucket = Awaited<ReturnType<Miniflare["getR2Bucket"]>>;

export class LocalSite extends Context.Service<LocalSite, { readonly url: string; readonly bucket: LocalBucket }>()(
  "pisco-cloud/site/LocalSite",
) {
  static readonly on = (port: number) =>
    Layer.effect(
      LocalSite,
      Effect.gen(function* () {
        const bundle = yield* Effect.promise(() =>
          build({ input: here("../src/worker.ts"), write: false, platform: "neutral", output: { format: "esm" } }),
        );

        const script = bundle.output[0].code;

        const miniflare = yield* Effect.acquireRelease(
          Effect.sync(
            () =>
              new Miniflare({
                port,
                workers: [
                  {
                    config: {
                      name: "site",
                      compatibilityDate,
                      manifest: {
                        mainModule: "worker.mjs",
                        modules: { "worker.mjs": { type: "esm", contents: script } },
                      },
                      env: { BUCKET: { type: "r2", name: "BUCKET" }, ASSETS: { type: "assets" } },
                      assets: { directory: here("../public"), hasUserWorker: true, runWorkerFirst: true },
                    },
                  },
                ],
              }),
          ),
          (instance) => Effect.promise(() => instance.dispose()),
        );

        const url = yield* Effect.promise(() => miniflare.ready);
        const bucket = yield* Effect.promise(() => miniflare.getR2Bucket("BUCKET"));

        return LocalSite.of({ url: url.origin, bucket });
      }),
    );

  static readonly layer = LocalSite.on(0);
}

export const localStore = Layer.effect(
  Store,
  Effect.gen(function* () {
    const { bucket } = yield* LocalSite;

    return Store.of({
      name: "local",
      has: (key) =>
        Effect.tryPromise({
          try: async () => (await bucket.head(key)) !== null,
          catch: (cause) => new StoreError({ message: `head ${key}`, cause }),
        }),
      put: (key, body, contentType) =>
        Effect.tryPromise({
          try: () => bucket.put(key, body, { httpMetadata: { contentType } }),
          catch: (cause) => new StoreError({ message: `put ${key}`, cause }),
        }).pipe(Effect.asVoid),
    });
  }),
);
