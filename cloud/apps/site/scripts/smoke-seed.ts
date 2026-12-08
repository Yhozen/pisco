// SPDX-License-Identifier: GPL-2.0-or-later
import { NodeRuntime, NodeServices } from "@effect/platform-node";
import { Config, Console, Effect, FileSystem } from "effect";
import { putTree } from "./put-tree.ts";
import { writeSmokeTree } from "./smoke-tree.ts";
import { cloudflareStore } from "./store.ts";

const seed = Effect.gen(function* () {
  const bucket = yield* Config.String("PISCO_BUCKET").pipe(Config.withDefault("pisco-files"));
  const fs = yield* FileSystem.FileSystem;
  const root = yield* fs.makeTempDirectoryScoped({ prefix: "pisco-smoke-" });
  const key = yield* writeSmokeTree(root);
  const summary = yield* putTree(root).pipe(Effect.provide(cloudflareStore(bucket)));
  yield* Console.log(`${bucket}: ${key} ${summary.put === 1 ? "put" : "already there"}`);
});

seed.pipe(Effect.scoped, Effect.provide(NodeServices.layer), NodeRuntime.runMain);
