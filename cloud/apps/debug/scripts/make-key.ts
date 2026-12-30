// SPDX-License-Identifier: GPL-2.0-or-later
import { randomBytes } from "node:crypto";
import { Effect, FileSystem, Schema } from "effect";
import { sha256Hex } from "../../site/scripts/objects.ts";
import { keyPrefix } from "../src/keys.ts";
import type { Key } from "../src/keys.ts";
import { isLabel } from "../src/names.ts";

export class KeyError extends Schema.TaggedError<KeyError>()("KeyError", { message: Schema.String }) {}

/** A new key into a new file only its user can read. Returns what the public list has of it. */
export const writeKey = Effect.fn("writeKey")(function* (label: string, file: string) {
  const fs = yield* FileSystem.FileSystem;

  if (!isLabel(label)) {
    return yield* new KeyError({ message: `${label}: a label is small letters, digits and "-", 32 at most` });
  }

  const key = `${keyPrefix}${randomBytes(32).toString("base64url")}`;
  yield* fs.writeFileString(file, `${key}\n`, { flag: "wx", mode: 0o600 });

  return { label, sha256: sha256Hex(new TextEncoder().encode(key)) } satisfies Key;
});
