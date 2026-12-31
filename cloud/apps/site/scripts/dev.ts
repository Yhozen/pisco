// SPDX-License-Identifier: GPL-2.0-or-later
import { NodeRuntime, NodeServices } from "@effect/platform-node";
import { Console, Effect, Layer, Option } from "effect";
import { Argument, Command, Flag } from "effect/cli";
import { LocalSite, localStore } from "./local-site.ts";
import { putTree } from "./put-tree.ts";

const megabytes = (bytes: number) => `${(bytes / 1e6).toFixed(1)} MB`;

const dev = Command.make(
  "dev",
  {
    tree: Argument.String("tree").pipe(
      Argument.withDescription("a folder laid out as the site serves it (what tools/web-export.mjs writes)"),
      Argument.optional,
    ),
    port: Flag.Int("port").pipe(Flag.withDescription("the local port"), Flag.withDefault(8788)),
  },
  Effect.fn(function* ({ tree, port }) {
    const run = Effect.gen(function* () {
      const { url } = yield* LocalSite;

      if (Option.isSome(tree)) {
        const summary = yield* putTree(tree.value);

        yield* Console.log(
          `${summary.put} objects put (${megabytes(summary.bytes)}, ${megabytes(summary.compressedBytes)} as sent)`,
        );
      }

      yield* Console.log(`the site, as deployed, with a local bucket: ${url}/`);

      return yield* Effect.never;
    });

    return yield* run.pipe(Effect.provide(Layer.provideMerge(localStore, LocalSite.on(port))));
  }),
).pipe(Command.withDescription("Run the site's Worker locally (miniflare), with a tree put in its local bucket"));

dev.pipe(Command.run({ version: "0.0.0" }), Effect.provide(NodeServices.layer), NodeRuntime.runMain);
