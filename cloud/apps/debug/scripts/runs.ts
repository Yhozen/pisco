// SPDX-License-Identifier: GPL-2.0-or-later
import { NodeRuntime, NodeServices } from "@effect/platform-node";
import { Console, Effect } from "effect";
import { Argument, Command, Flag } from "effect/cli";
import { cloudflareRuns } from "./bucket.ts";
import { pullRun, recentRuns } from "./read-runs.ts";

const bucket = Flag.String("bucket").pipe(Flag.withDescription("the R2 bucket"), Flag.withDefault("pisco-debug-runs"));

const list = Command.make(
  "list",
  {
    days: Flag.Int("days").pipe(Flag.withDescription("how many days back, today included"), Flag.withDefault(7)),
    bucket,
  },
  Effect.fn(function* ({ days, bucket: name }) {
    const runs = yield* recentRuns(days).pipe(Effect.provide(cloudflareRuns(name)));

    for (const { run, label, samples, files, bytes, seconds, state } of runs) {
      yield* Console.log(
        `${run}  ${label}  ${state}  ${seconds} s, ${samples} samples, ${files} files, ${(bytes / 1e6).toFixed(1)} MB`,
      );
    }

    yield* Console.log(`${runs.length} runs in the last ${days} days`);
  }),
).pipe(Command.withDescription("The debug runs of the last days, the newest first"));

const pull = Command.make(
  "pull",
  {
    run: Argument.String("run").pipe(Argument.withDescription("a run's name, as list says it")),
    into: Flag.String("into").pipe(
      Flag.withDescription("the folder its folder is made in"),
      Flag.withDefault("../out/debug-runs"),
    ),
    bucket,
  },
  Effect.fn(function* ({ run, into, bucket: name }) {
    const { folder, files, fetched } = yield* pullRun(run, into).pipe(Effect.provide(cloudflareRuns(name)));
    yield* Console.log(`${folder}: ${files} files, ${fetched} of them fetched now`);
  }),
).pipe(Command.withDescription("Fetch a debug run's files"));

Command.make("debug:runs").pipe(
  Command.withDescription("Read the debug runs (CLOUDFLARE_API_TOKEN, CLOUDFLARE_ACCOUNT_ID)"),
  Command.withSubcommands([list, pull]),
  Command.run({ version: "0.0.0" }),
  Effect.provide(NodeServices.layer),
  NodeRuntime.runMain,
);
