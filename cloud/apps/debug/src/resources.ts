// SPDX-License-Identifier: GPL-2.0-or-later
import { D1, R2 } from "@alchemy.run/cloudflare";
import { RemovalPolicy } from "alchemy";
import { Effect } from "effect";
import { deployment } from "../../infra/deployment.ts";

const ninetyDays = 90 * 24 * 60 * 60;

export const DebugRuns = Effect.gen(function* () {
  const { prefix, production } = yield* deployment;

  return yield* R2.Bucket("DebugRuns", {
    name: `${prefix}-debug-runs`,
    lifecycleRules: [
      { id: "ninety-days", deleteObjectsTransition: { condition: { type: "Age", maxAge: ninetyDays } } },
    ],
  }).pipe(RemovalPolicy.protect(production));
});

export const DebugTesters = Effect.gen(function* () {
  const { prefix, production } = yield* deployment;

  return yield* D1.Database("DebugTesters", {
    name: `${prefix}-debug-testers`,
    // (from apps/infra, where the stack runs)
    migrations: "../debug/migrations",
  }).pipe(RemovalPolicy.protect(production));
});
