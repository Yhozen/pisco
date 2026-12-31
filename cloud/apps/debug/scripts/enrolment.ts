// SPDX-License-Identifier: GPL-2.0-or-later
// The list of testers as its maintainer changes it. The Worker only asks it (src/testers.ts).
import { Array, Context, Effect, Layer, Schema } from "effect";
import { HttpClientRequest, HttpClientResponse } from "effect/http";
import { Tester } from "../src/testers.ts";
import { Account } from "./account.ts";

export class DatabaseError extends Schema.TaggedError<DatabaseError>()("DatabaseError", {
  message: Schema.String,
  cause: Schema.Defect(),
}) {}

export class NoSuchDatabase extends Schema.TaggedError<NoSuchDatabase>()("NoSuchDatabase", { name: Schema.String }) {
  override get message() {
    return `${this.name}: no such database in the account`;
  }
}

export class AlreadyThere extends Schema.TaggedError<AlreadyThere>()("AlreadyThere", { label: Schema.String }) {
  override get message() {
    return `the label or the fingerprint is there already, as ${this.label}`;
  }
}

export class NoSuchTester extends Schema.TaggedError<NoSuchTester>()("NoSuchTester", { label: Schema.String }) {
  override get message() {
    return `${this.label}: no such tester`;
  }
}

/** One statement on the testers' database, its values bound, and its rows. */
export class TestersDatabase extends Context.Service<
  TestersDatabase,
  { readonly run: (sql: string, values: ReadonlyArray<string>) => Effect.Effect<ReadonlyArray<unknown>, DatabaseError> }
>()("pisco-cloud/debug/TestersDatabase") {
  static readonly layerAccount = (name: string) =>
    Layer.effect(
      TestersDatabase,
      Effect.gen(function* () {
        const { client } = yield* Account;

        const { result: databases } = yield* client
          .get("/d1/database", { urlParams: { name } })
          .pipe(Effect.flatMap(HttpClientResponse.schemaBodyJson(Databases)));

        const database = yield* Effect.fromOption(
          Array.findFirst(databases, (one) => one.name === name),
          () => new NoSuchDatabase({ name }),
        );

        const run = Effect.fn("TestersDatabase.run")(
          function* (sql: string, values: ReadonlyArray<string>) {
            const { result } = yield* HttpClientRequest.post(`/d1/database/${database.uuid}/query`).pipe(
              HttpClientRequest.bodyJsonUnsafe({ sql, params: values }),
              client.execute,
              Effect.flatMap(HttpClientResponse.schemaBodyJson(Answers)),
            );

            return result.flatMap(({ results }) => results);
          },
          Effect.mapError((cause) => new DatabaseError({ message: `${name} did not take it`, cause })),
        );

        return TestersDatabase.of({ run });
      }),
    ).pipe(Layer.provide(Account.layer));
}

const Databases = Schema.Struct({ result: Schema.Array(Schema.Struct({ uuid: Schema.String, name: Schema.String })) });
const Answers = Schema.Struct({ result: Schema.Array(Schema.Struct({ results: Schema.Array(Schema.Unknown) })) });

const testersFrom = Effect.fnUntraced(function* (sql: string, values: ReadonlyArray<string>) {
  const database = yield* TestersDatabase;
  const rows = yield* database.run(sql, values);

  return yield* Schema.decodeUnknownEffect(Schema.Array(Tester))(rows);
});

export const listTesters = testersFrom("SELECT label FROM testers ORDER BY label", []);

export const addTester = Effect.fn("addTester")(function* (label: string, fingerprint: string) {
  const [there] = yield* testersFrom("SELECT label FROM testers WHERE label = ? OR key_hash = ?", [label, fingerprint]);

  if (there !== undefined) {
    return yield* new AlreadyThere({ label: there.label });
  }

  return yield* testersFrom("INSERT INTO testers (label, key_hash) VALUES (?, ?) RETURNING label", [
    label,
    fingerprint,
  ]);
});

export const revokeTester = Effect.fn("revokeTester")(function* (label: string) {
  const gone = yield* testersFrom("DELETE FROM testers WHERE label = ? RETURNING label", [label]);

  return gone.length > 0 ? undefined : yield* new NoSuchTester({ label });
});
