// SPDX-License-Identifier: GPL-2.0-or-later
import { Context, Effect, Layer, Redacted, Schema } from "effect";
import type { Option } from "effect";
import { Digest } from "effect/crypto";
import { SqlClient, SqlSchema } from "effect/sql";
import type { SqlError } from "effect/sql";
import { Label } from "./names.ts";

/** A key: `pisco_` and 32 random bytes in base64url. */
export const TesterKey = Schema.String.pipe(Schema.check(Schema.isPattern(/^pisco_[A-Za-z0-9_-]{43}$/)));

/** What is kept of a key: its sha256, in hexadecimal. */
export const Fingerprint = Schema.String.pipe(
  Schema.check(Schema.isPattern(/^[0-9a-f]{64}$/, { message: "a fingerprint: 64 digits of a sha256, in hexadecimal" })),
);

export class Tester extends Schema.Class<Tester>("pisco-cloud/debug/Tester")({ label: Label }) {}

export const fingerprintOf = Effect.fnUntraced(function* (key: Redacted.Redacted) {
  const digest = yield* Digest.Digest;

  return yield* digest.digestHex(Digest.sha256, new TextEncoder().encode(Redacted.value(key)));
});

export class Testers extends Context.Service<
  Testers,
  {
    /** Whose key this is. Asked of the database each time, so that a tester taken out is out at once. */
    readonly withKey: (key: Redacted.Redacted) => Effect.Effect<Option.Option<Tester>, SqlError.SqlError>;
  }
>()("pisco-cloud/debug/Testers") {
  static readonly layer = Layer.effect(
    Testers,
    Effect.gen(function* () {
      const sql = yield* SqlClient.SqlClient;
      const digest = yield* Digest.Digest;

      const withFingerprint = SqlSchema.findOneOption({
        Request: Fingerprint,
        Result: Tester,
        execute: (fingerprint) => sql`SELECT label FROM testers WHERE key_hash = ${fingerprint}`,
      });

      const withKey = Effect.fn("Testers.withKey")(
        function* (key: Redacted.Redacted) {
          const fingerprint = yield* fingerprintOf(key);

          return yield* withFingerprint(fingerprint);
        },
        Effect.provideService(Digest.Digest, digest),
        // A row that is no tester is a broken table, not an answer.
        Effect.catchTag("SchemaError", Effect.die),
      );

      return Testers.of({ withKey });
    }),
  );
}
