// SPDX-License-Identifier: GPL-2.0-or-later
import { assert, describe, it } from "@effect/vitest";
import { DateTime } from "effect";
import { runsOf } from "../scripts/read-runs.ts";
import { keys } from "../src/keys.ts";
import { isLabel, keyOf, placeOf, placeOfKey } from "../src/names.ts";

const run = "20261230-141502-a1b2c3";

describe("a debug file's name", () => {
  it.each([
    [`/runs/${run}/samples/000001.json.gz`, `runs/20261230/owner/${run}/samples/000001.json.gz`],
    [`/runs/${run}/files/start.json`, `runs/20261230/owner/${run}/files/start.json`],
    [`/runs/${run}/files/log.txt.gz`, `runs/20261230/owner/${run}/files/log.txt.gz`],
    [`/runs/${run}/files/shot-1.png`, `runs/20261230/owner/${run}/files/shot-1.png`],
  ])("%s is kept as %s, and read back", (address, key) => {
    const place = placeOf(address);
    assert.isNotNull(place);
    assert.strictEqual(place === null ? null : keyOf("owner", place), key);
    assert.deepStrictEqual(placeOfKey(key), place === null ? null : { ...place, label: "owner" });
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
    assert.isNull(placeOf(address));
  });

  it.each([
    `files/20261230/owner/${run}/files/a.txt`,
    `runs/20261229/owner/${run}/files/a.txt`,
    `runs/20261230/../${run}/files/a.txt`,
    `runs/20261230/owner/${run}/files/../../a.txt`,
    `runs/20261230/owner/${run}/files`,
  ])("%s in the bucket is no run's", (key) => {
    assert.isNull(placeOfKey(key));
  });
});

const now = DateTime.makeUnsafe("2026-12-30T15:00:00Z");

const kept = (key: string, at: string, size = 1000) => ({
  key: `runs/20261230/${key}`,
  size,
  at: DateTime.makeUnsafe(at),
});

describe("the list of runs", () => {
  it("says how each went: ended, going, or cut short", () => {
    const runs = runsOf(
      [
        kept("owner/20261230-140000-aaaa/files/start.json", "2026-12-30T14:00:00Z"),
        kept("owner/20261230-140000-aaaa/samples/000001.json.gz", "2026-12-30T14:00:10Z"),
        kept("owner/20261230-140000-aaaa/files/end.json", "2026-12-30T14:01:00Z"),
        kept("laptop/20261230-143000-bbbb/samples/000001.json.gz", "2026-12-30T14:30:10Z"),
        kept("laptop/20261230-143000-bbbb/samples/000002.json.gz", "2026-12-30T14:30:20Z", 500),
        kept("owner/20261230-145900-cccc/samples/000001.json.gz", "2026-12-30T14:59:50Z"),
        kept("owner/a stray file", "2026-12-30T14:59:50Z"),
      ],
      now,
    );

    assert.deepStrictEqual(runs, [
      { run: "20261230-145900-cccc", label: "owner", samples: 1, files: 0, bytes: 1000, seconds: 0, state: "going" },
      {
        run: "20261230-143000-bbbb",
        label: "laptop",
        samples: 2,
        files: 0,
        bytes: 1500,
        seconds: 10,
        state: "cut short",
      },
      { run: "20261230-140000-aaaa", label: "owner", samples: 1, files: 2, bytes: 3000, seconds: 60, state: "ended" },
    ]);
  });
});

describe("the public list of keys", () => {
  it("has a label and a sha256 each, no two alike", () => {
    for (const { label, sha256 } of keys) {
      assert.isTrue(isLabel(label), label);
      assert.match(sha256, /^[0-9a-f]{64}$/);
    }

    assert.strictEqual(new Set(keys.map(({ label }) => label)).size, keys.length);
    assert.strictEqual(new Set(keys.map(({ sha256 }) => sha256)).size, keys.length);
  });
});
