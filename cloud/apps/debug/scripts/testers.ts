// SPDX-License-Identifier: GPL-2.0-or-later
import { NodeRuntime, NodeServices } from "@effect/platform-node";
import { Console, Effect, Layer } from "effect";
import { Argument, Command, Flag } from "effect/cli";
import { Digest, SecureRandom } from "effect/crypto";
import { Label } from "../src/names.ts";
import { Fingerprint } from "../src/testers.ts";
import { addTester, listTesters, revokeTester, TestersDatabase } from "./enrolment.ts";
import { writeKey } from "./new-key.ts";

const database = Flag.String("database").pipe(
  Flag.withDescription("the D1 database"),
  Flag.withDefault("pisco-debug-testers"),
);

const label = Argument.String("label").pipe(
  Argument.withDescription("what the tester is called in the bucket: no person's name"),
  Argument.withSchema(Label),
);

const key = Command.make(
  "key",
  { file: Argument.String("file").pipe(Argument.withDescription("the new file the key is written to")) },
  Effect.fn(function* ({ file }) {
    const fingerprint = yield* writeKey(file);
    yield* Console.log(`the key is in ${file}, and nowhere else. Its fingerprint, for the maintainer:\n${fingerprint}`);
  }),
).pipe(
  Command.provide(Layer.merge(Digest.layerWebCrypto, SecureRandom.layerWebCrypto)),
  Command.withDescription("A tester: make a key (no login)"),
);

const add = Command.make(
  "add",
  {
    label,
    fingerprint: Argument.String("fingerprint").pipe(
      Argument.withDescription("of the tester's key, as `key` prints it"),
      Argument.withSchema(Fingerprint),
    ),
    database,
  },
  Effect.fn(function* (tester) {
    yield* addTester(tester.label, tester.fingerprint);
    yield* Console.log(`${tester.label} may send debug runs`);
  }),
).pipe(
  Command.provide((input) => TestersDatabase.layerAccount(input.database)),
  Command.withDescription("The maintainer: let a tester in"),
);

const list = Command.make(
  "list",
  { database },
  Effect.fn(function* () {
    const testers = yield* listTesters;
    yield* Effect.forEach(testers, (tester) => Console.log(tester.label));
    yield* Console.log(`${testers.length} testers`);
  }),
).pipe(
  Command.provide((input) => TestersDatabase.layerAccount(input.database)),
  Command.withDescription("The maintainer: who may send"),
);

const revoke = Command.make(
  "revoke",
  { label, database },
  Effect.fn(function* (tester) {
    yield* revokeTester(tester.label);
    yield* Console.log(`${tester.label} is out. What was sent stays`);
  }),
).pipe(
  Command.provide((input) => TestersDatabase.layerAccount(input.database)),
  Command.withDescription("The maintainer: take a tester out, at once"),
);

Command.make("debug:testers").pipe(
  Command.withDescription("Who may send debug runs (all but key: CLOUDFLARE_API_TOKEN, CLOUDFLARE_ACCOUNT_ID)"),
  Command.withSubcommands([key, add, list, revoke]),
  Command.run({ version: "0.0.0" }),
  Effect.provide(NodeServices.layer),
  NodeRuntime.runMain,
);
