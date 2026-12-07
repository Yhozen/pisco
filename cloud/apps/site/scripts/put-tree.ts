// SPDX-License-Identifier: GPL-2.0-or-later
import { Effect, Ref } from "effect";
import { compressedKey, keysOfTree, readObject, uploadOrder } from "./objects.ts";
import { Store } from "./store.ts";
import { isImmutableKey } from "../src/paths.ts";

export interface PutSummary {
  readonly put: number;
  readonly skipped: number;
  readonly bytes: number;
  readonly compressedBytes: number;
}

export const putTree = Effect.fn("putTree")(function* (root: string) {
  const store = yield* Store;
  const turns = uploadOrder(yield* keysOfTree(root));
  const summary = yield* Ref.make<PutSummary>({ put: 0, skipped: 0, bytes: 0, compressedBytes: 0 });

  const putOne = Effect.fnUntraced(function* (key: string) {
    const immutable = isImmutableKey(key);

    if (immutable && (yield* store.has(key))) {
      yield* Ref.update(summary, (s) => ({ ...s, skipped: s.skipped + 1 }));

      return;
    }

    const object = yield* readObject(root, key);
    const compressed = object.compressed ?? (immutable ? undefined : object.gzipped);

    if (compressed !== undefined) {
      yield* store.put(compressedKey(key), compressed, object.contentType);
    }

    yield* store.put(key, object.body, object.contentType);
    yield* Ref.update(summary, (s) => ({
      put: s.put + 1,
      skipped: s.skipped,
      bytes: s.bytes + object.body.byteLength,
      compressedBytes: s.compressedBytes + (compressed ?? object.body).byteLength,
    }));
  });

  for (const turn of turns) {
    yield* Effect.forEach(turn, putOne, { concurrency: 8, discard: true });
  }

  return yield* Ref.get(summary);
});
