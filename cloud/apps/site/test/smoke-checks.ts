// SPDX-License-Identifier: GPL-2.0-or-later
import { gunzipSync } from "node:zlib";
import { assert } from "@effect/vitest";
import { Effect } from "effect";
import { sha256Hex } from "../scripts/objects.ts";
import { smokeFile, smokeKey } from "../scripts/smoke-tree.ts";
import { rawGet } from "./raw-get.ts";
import type { RawResponse } from "./raw-get.ts";

const assertIsolated = (response: RawResponse) => {
  assert.strictEqual(response.headers["cross-origin-opener-policy"], "same-origin");
  assert.strictEqual(response.headers["cross-origin-embedder-policy"], "require-corp");
  assert.strictEqual(response.headers["cross-origin-resource-policy"], "same-origin");
};

export const pageIsIsolated = Effect.fn("pageIsIsolated")(function* (site: string) {
  const response = yield* rawGet(`${site}/`, { "Accept-Encoding": "identity" });
  assert.strictEqual(response.status, 200);
  assert.match(response.headers["content-type"] ?? "", /^text\/html/);
  assert.match(response.body.toString("utf8"), /<title[^>]*>[^<]*PISCO[^<]*<\/title>/);
  assertIsolated(response);
});

export const logoIsServed = Effect.fn("logoIsServed")(function* (site: string) {
  const response = yield* rawGet(`${site}/pisco.png`);

  assert.strictEqual(response.status, 200);
  assert.strictEqual(response.headers["content-type"], "image/png");
  assertIsolated(response);
});

export const fileWhole = Effect.fn("fileWhole")(function* (site: string) {
  const file = smokeFile();
  const response = yield* rawGet(`${site}/${smokeKey()}`, { "Accept-Encoding": "identity" });
  assert.strictEqual(response.status, 200);
  assertIsolated(response);
  assert.strictEqual(response.headers["cache-control"], "public, max-age=31536000, immutable");
  assert.strictEqual(response.headers["content-encoding"], undefined);
  assert.strictEqual(response.body.byteLength, file.byteLength);
  assert.strictEqual(sha256Hex(response.body), sha256Hex(file));
});

export const fileByRange = Effect.fn("fileByRange")(function* (site: string) {
  const file = smokeFile();
  const response = yield* rawGet(`${site}/${smokeKey()}`, { Range: "bytes=1000-1999", "Accept-Encoding": "gzip" });
  assert.strictEqual(response.status, 206);
  assertIsolated(response);
  assert.strictEqual(response.headers["content-range"], `bytes 1000-1999/${file.byteLength}`);
  assert.deepStrictEqual(new Uint8Array(response.body), file.slice(1000, 2000));
});

export const fileCompressed = Effect.fn("fileCompressed")(function* (site: string) {
  const file = smokeFile();
  const response = yield* rawGet(`${site}/${smokeKey()}`, { "Accept-Encoding": "gzip" });
  assert.strictEqual(response.status, 200);
  assertIsolated(response);
  assert.strictEqual(response.headers["content-encoding"], "gzip");
  assert.isBelow(response.body.byteLength, file.byteLength / 4);
  assert.strictEqual(sha256Hex(gunzipSync(response.body)), sha256Hex(file));
});
