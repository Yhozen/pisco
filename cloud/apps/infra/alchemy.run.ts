// SPDX-License-Identifier: GPL-2.0-or-later
import { providers, R2, state, Worker } from "@alchemy.run/cloudflare";
import { Stack } from "alchemy";
import { Effect } from "effect";
import { deployment } from "../debug/src/resources.ts";
import DebugLive, { Debug } from "../debug/src/worker.ts";
import { compatibilityDate } from "../site/src/compatibility.ts";

export const productionDomain = "pisco.rccpr.tech";

const site = (relative: string) => new URL(`../site/${relative}`, import.meta.url).pathname;

export default Stack(
  "Pisco",
  {
    providers: providers(),
    state: state({ workerName: "alchemy-state-store-pisco" }),
  },
  Effect.gen(function* () {
    const { prefix, production } = yield* deployment;

    const files = yield* R2.Bucket("Files", { name: `${prefix}-files` });

    const worker = yield* Worker("Site", {
      name: `${prefix}-site`,
      main: site("src/worker.ts"),
      compatibility: { date: compatibilityDate },
      assets: { directory: site("public"), runWorkerFirst: true },
      env: { BUCKET: files },
      observability: { enabled: true },
      ...(production ? { domain: productionDomain, workersDev: false } : { workersDev: true }),
    });

    // Debug runs (README.md): its Worker, its bucket and its list of testers. The site has no part in them.
    yield* Debug.pipe(Effect.provide(DebugLive));

    return { url: worker.url, bucket: files.bucketName };
  }),
);
