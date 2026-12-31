// SPDX-License-Identifier: GPL-2.0-or-later
import { Stack } from "alchemy";
import { Effect } from "effect";

/** How a stage names what it owns: `pisco-…` in production, `pisco-<stage>-…` elsewhere. */
export const deployment = Effect.map(Stack, ({ stage }) => ({
  production: stage === "prod",
  prefix: stage === "prod" ? "pisco" : `pisco-${stage}`,
}));
