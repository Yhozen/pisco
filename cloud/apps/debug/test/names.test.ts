// SPDX-License-Identifier: GPL-2.0-or-later
import { assert, describe, it } from "@effect/vitest";
import { Option, Schema } from "effect";
import { Address, BucketKey } from "../src/names.ts";

const fromAddress = Schema.decodeUnknownOption(Address);
const fromKey = Schema.decodeUnknownOption(BucketKey);
const toKey = Schema.encodeSync(BucketKey);

const run = "20261230-141502-a1b2c3";

describe("a debug file's name", () => {
  it.each([
    ["samples", "000001.json.gz"],
    ["files", "start.json"],
    ["files", "log.txt.gz"],
    ["files", "shot-1.png"],
  ] as const)("%s/%s is kept by day, label and run, and read back", (kind, name) => {
    const key = `runs/20261230/owner/${run}/${kind}/${name}`;
    assert.deepStrictEqual(Option.getOrNull(fromAddress(`/runs/${run}/${kind}/${name}`)), { run, kind, name });
    assert.deepStrictEqual(Option.getOrNull(fromKey(key)), { run, kind, name, label: "owner" });
  });

  it("is made into its key", () => {
    assert.strictEqual(
      toKey({ label: "owner", run, kind: "files", name: "log.txt" }),
      `runs/20261230/owner/${run}/files/log.txt`,
    );
  });

  it.each([
    "/",
    "/runs",
    `/runs/${run}`,
    `/runs/${run}/samples/1.json.gz`,
    `/runs/${run}/samples/000001.json`,
    `/runs/${run}/files/..`,
    `/runs/${run}/files/.hidden`,
    `/runs/${run}/files/a%2Fb.txt`,
    `/runs/${run}/files/A.txt`,
    `/runs/${run}/files/a/b.txt`,
    `/runs/${run}/other/a.txt`,
    "/runs/2026-12-30/files/a.txt",
    "/runs/../files/a.txt",
  ])("%s is none", (address) => {
    assert.isTrue(Option.isNone(fromAddress(address)));
  });

  it.each([
    `files/20261230/owner/${run}/files/a.txt`,
    `runs/20261229/owner/${run}/files/a.txt`,
    `runs/20261230/../${run}/files/a.txt`,
    `runs/20261230/owner/${run}/files/../../a.txt`,
    `runs/20261230/owner/${run}/files`,
  ])("%s in the bucket is no run's", (key) => {
    assert.isTrue(Option.isNone(fromKey(key)));
  });
});
