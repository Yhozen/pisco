// SPDX-License-Identifier: GPL-2.0-or-later
import { gunzipSync } from "node:zlib";
import { assert } from "@effect/vitest";
import { Effect, Schema } from "effect";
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

const BuilderList = Schema.fromJsonString(
  Schema.Struct({ parts: Schema.Struct({ pisco: Schema.Struct({ sha256: Schema.String }) }) }),
);

const CatalogueBuilder = Schema.fromJsonString(
  Schema.Struct({ builder: Schema.optionalKey(Schema.Struct({ pisco: Schema.String })) }),
);

// The builder in a page of a release (/play/<v>/builder.json, docs/spec/image.md): its list, and its first part,
// pisco.wasm, sent as a module (so that a browser can compile it as it arrives), both isolated.
export const builderIsServed = Effect.fn("builderIsServed")(function* (site: string, version: string) {
  const list = yield* rawGet(`${site}/play/${version}/builder.json`, { "Accept-Encoding": "identity" });
  assert.strictEqual(list.status, 200);
  assert.strictEqual(list.headers["content-type"], "application/json");
  assertIsolated(list);
  const parsed = yield* Schema.decodeUnknownEffect(BuilderList)(list.body.toString("utf8"));
  const hex = parsed.parts.pisco.sha256;
  assert.match(hex, /^[0-9a-f]{64}$/);
  const blob = yield* rawGet(`${site}/files/sha256/${hex}`, { Range: "bytes=0-7", "Accept-Encoding": "identity" });
  assert.strictEqual(blob.status, 206);
  assert.strictEqual(blob.headers["content-type"], "application/wasm");
  assert.strictEqual(blob.headers["cache-control"], "public, max-age=31536000, immutable");
  assertIsolated(blob);
  assert.deepStrictEqual([...blob.body.subarray(0, 4)], [0x00, 0x61, 0x73, 0x6d]);
  const page = yield* rawGet(`${site}/play/${version}/builder/`, { "Accept-Encoding": "identity" });
  assert.strictEqual(page.status, 200);
  assert.match(page.headers["content-type"] ?? "", /^text\/html/);
  assertIsolated(page);
});

// The version of the builder the site's catalogue names (`builder.pisco`), or null while none is published.
export const publishedBuilder = Effect.fn("publishedBuilder")(function* (site: string) {
  const response = yield* rawGet(`${site}/catalogue/index.json`, { "Accept-Encoding": "identity" });

  if (response.status !== 200) {
    return null;
  }

  const index = yield* Schema.decodeUnknownEffect(CatalogueBuilder)(response.body.toString("utf8"));

  return index.builder?.pisco ?? null;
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
