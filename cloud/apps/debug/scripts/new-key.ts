// SPDX-License-Identifier: GPL-2.0-or-later
import { Effect, FileSystem, Redacted } from "effect";
import { SecureRandom } from "effect/crypto";
import { Base64Url } from "effect/encoding";
import { fingerprintOf } from "../src/testers.ts";

/** A new key into a new file only its user can read. Returns its fingerprint. */
export const writeKey = Effect.fn("writeKey")(function* (file: string) {
  const fs = yield* FileSystem.FileSystem;
  const random = yield* SecureRandom.SecureRandom;
  const key = Redacted.make(`pisco_${Base64Url.encode(yield* random.randomBytes(32))}`);
  yield* fs.writeFileString(file, `${Redacted.value(key)}\n`, { flag: "wx", mode: 0o600 });

  return yield* fingerprintOf(key);
});
