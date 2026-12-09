// SPDX-License-Identifier: GPL-2.0-or-later
import { NodeRuntime, NodeServices } from "@effect/platform-node";
import { Console, Effect } from "effect";
import { Argument, Command, Flag } from "effect/cli";
import { putTree } from "./put-tree.ts";
import { cloudflareStore, dryRunStore } from "./store.ts";

const megabytes = (bytes: number) => `${(bytes / 1e6).toFixed(1)} MB`;

const put = Command.make(
  "put",
  {
    tree: Argument.String("tree").pipe(
      Argument.withDescription(
        "a folder laid out as the bucket keeps it: images/, files/, play/, media/, catalogue/, measured/, store/",
      ),
    ),
    bucket: Flag.String("bucket").pipe(Flag.withDescription("the R2 bucket"), Flag.withDefault("pisco-files")),
    dryRun: Flag.Boolean("dry-run").pipe(
      Flag.withDescription("read and check the tree, say each object and its type, and put nothing (no secrets)"),
      Flag.withDefault(false),
    ),
  },
  Effect.fn(function* ({ tree, bucket, dryRun }) {
    const store = dryRun ? dryRunStore(bucket) : cloudflareStore(bucket);
    const summary = yield* putTree(tree).pipe(Effect.provide(store));
    yield* Console.log(
      `${bucket}: ${summary.put} objects ${dryRun ? "would be put (a dry run)" : "put"} (${megabytes(summary.bytes)}, ${megabytes(summary.compressedBytes)} as stored compressed), ${summary.skipped} already there`,
    );
  }),
).pipe(
  Command.withDescription("Put a tree of the site's files in its bucket; immutable objects already there are skipped"),
);

put.pipe(Command.run({ version: "0.0.0" }), Effect.provide(NodeServices.layer), NodeRuntime.runMain);
