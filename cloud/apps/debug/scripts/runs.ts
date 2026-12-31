// SPDX-License-Identifier: GPL-2.0-or-later
import { NodeRuntime, NodeServices } from "@effect/platform-node";
import { Console, Effect, Schema } from "effect";
import { Argument, Command, Flag } from "effect/cli";
import { RunName } from "../src/names.ts";
import { pullRun, recentRuns } from "./read-runs.ts";
import { RunFiles } from "./run-files.ts";

const bucket = Flag.String("bucket").pipe(Flag.withDescription("the R2 bucket"), Flag.withDefault("pisco-debug-runs"));

const list = Command.make(
  "list",
  {
    days: Flag.Int("days").pipe(
      Flag.withDescription("how many days back, today included"),
      Flag.withSchema(Schema.Int.pipe(Schema.check(Schema.isGreaterThanOrEqualTo(1)))),
      Flag.withDefault(7),
    ),
    bucket,
  },
  Effect.fn(function* ({ days }) {
    const runs = yield* recentRuns(days);

    yield* Effect.forEach(runs, ({ run, label, samples, files, bytes, seconds, state }) =>
      Console.log(
        `${run}  ${label}  ${state}  ${seconds} s, ${samples} samples, ${files} files, ${(bytes / 1e6).toFixed(1)} MB`,
      ),
    );

    yield* Console.log(`${runs.length} runs in the last ${days} days`);
  }),
).pipe(
  Command.provide(({ bucket: name }) => RunFiles.layerAccount(name)),
  Command.withDescription("The debug runs of the last days, the newest first"),
);

const pull = Command.make(
  "pull",
  {
    run: Argument.String("run").pipe(
      Argument.withDescription("a run's name, as list says it"),
      Argument.withSchema(RunName),
    ),
    into: Flag.String("into").pipe(
      Flag.withDescription("the folder its folder is made in"),
      Flag.withDefault("../out/debug-runs"),
    ),
    bucket,
  },
  Effect.fn(function* ({ run, into }) {
    const { folder, files, fetched } = yield* pullRun(run, into);
    yield* Console.log(`${folder}: ${files} files, ${fetched} of them fetched now`);
  }),
).pipe(
  Command.provide(({ bucket: name }) => RunFiles.layerAccount(name)),
  Command.withDescription("Fetch a debug run's files"),
);

Command.make("debug:runs").pipe(
  Command.withDescription("Read the debug runs (CLOUDFLARE_API_TOKEN, CLOUDFLARE_ACCOUNT_ID)"),
  Command.withSubcommands([list, pull]),
  Command.run({ version: "0.0.0" }),
  Effect.provide(NodeServices.layer),
  NodeRuntime.runMain,
);
