// SPDX-License-Identifier: GPL-2.0-or-later
import { providers, R2, RateLimit, state, Worker } from "@alchemy.run/cloudflare";
import { RemovalPolicy, Stack } from "alchemy";
import { Effect } from "effect";
import { keys } from "../debug/src/keys.ts";
import { compatibilityDate } from "../site/src/compatibility.ts";

export const productionStage = "prod";
export const productionDomain = "pisco.rccpr.tech";
export const debugDomain = "pisco-debug.rccpr.tech";

const site = (relative: string) => new URL(`../site/${relative}`, import.meta.url).pathname;
const debug = (relative: string) => new URL(`../debug/${relative}`, import.meta.url).pathname;

const ninetyDays = 90 * 24 * 60 * 60;

export default Stack(
  "Pisco",
  {
    providers: providers(),
    state: state({ workerName: "alchemy-state-store-pisco" }),
  },
  Effect.gen(function* () {
    const { stage } = yield* Stack;
    const production = stage === productionStage;
    const prefix = production ? "pisco" : `pisco-${stage}`;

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

    // Debug runs (README.md): a Worker that only adds, and a bucket only it writes to. The site's Worker has no part in it.
    const runs = yield* R2.Bucket("DebugRuns", {
      name: `${prefix}-debug-runs`,
      lifecycleRules: [
        { id: "ninety-days", deleteObjectsTransition: { condition: { type: "Age", maxAge: ninetyDays } } },
      ],
    }).pipe(RemovalPolicy.protect(production));

    yield* Worker("Debug", {
      name: `${prefix}-debug`,
      main: debug("src/worker.ts"),
      compatibility: { date: compatibilityDate },
      env: {
        RUNS: runs,
        KEYS: keys,
        SAMPLES: RateLimit("SAMPLES", { namespaceId: 7201, simple: { limit: 120, period: 60 } }),
        FILES: RateLimit("FILES", { namespaceId: 7202, simple: { limit: 10, period: 60 } }),
      },
      observability: { enabled: true },
      ...(production ? { domain: debugDomain, workersDev: false } : { workersDev: true }),
    });

    return { url: worker.url, bucket: files.bucketName };
  }),
);
