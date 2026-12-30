// SPDX-License-Identifier: GPL-2.0-or-later
import { NodeRuntime, NodeServices } from "@effect/platform-node";
import { Console, Effect } from "effect";
import { Argument, Command } from "effect/cli";
import { writeKey } from "./make-key.ts";

Command.make(
  "debug:key",
  {
    label: Argument.String("label").pipe(
      Argument.withDescription("who it is for, as the public list and the bucket will say it: no person's name"),
    ),
    file: Argument.String("file").pipe(Argument.withDescription("the new file the key is written to")),
  },
  Effect.fn(function* ({ label, file }) {
    const entry = yield* writeKey(label, file);
    yield* Console.log(`the key is in ${file}, and nowhere else. In apps/debug/src/keys.ts:`);
    yield* Console.log(`  { label: "${entry.label}", sha256: "${entry.sha256}" },`);
  }),
).pipe(
  Command.withDescription("Make a key for debug runs"),
  Command.run({ version: "0.0.0" }),
  Effect.provide(NodeServices.layer),
  NodeRuntime.runMain,
);
