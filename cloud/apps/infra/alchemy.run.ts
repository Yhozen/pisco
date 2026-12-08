// SPDX-License-Identifier: GPL-2.0-or-later
import { providers, R2, state, Worker } from "@alchemy.run/cloudflare";
import { Stack } from "alchemy";
import { Effect } from "effect";
import { compatibilityDate } from "../site/src/compatibility.ts";

export const productionStage = "prod";
export const productionDomain = "pisco.rccpr.tech";

const site = (relative: string) => new URL(`../site/${relative}`, import.meta.url).pathname;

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

    return { url: worker.url, bucket: files.bucketName };
  }),
);
