// SPDX-License-Identifier: GPL-2.0-or-later
import { assert, describe, it } from "@effect/vitest";
import { DateTime } from "effect";
import { runsOf } from "../scripts/read-runs.ts";
import { RunFile } from "../scripts/run-files.ts";
import { keyOf, placeOf, placeOfKey } from "../src/names.ts";

const run = "20261230-141502-a1b2c3";

describe("a debug file's name", () => {
  it.each([
    ["samples", "000001.json.gz"],
    ["files", "start.json"],
    ["files", "log.txt.gz"],
    ["files", "shot-1.png"],
  ] as const)("%s/%s is kept by day, label and run, and read back", (kind, name) => {
    const key = `runs/20261230/owner/${run}/${kind}/${name}`;
    assert.deepStrictEqual(placeOf(`/runs/${run}/${kind}/${name}`), { run, kind, name });
    assert.strictEqual(keyOf("owner", { run, kind, name }), key);
    assert.deepStrictEqual(placeOfKey(key), { run, kind, name, label: "owner" });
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

const kept = (key: string, at: string, size = 1000) =>
  new RunFile({ key: `runs/20261230/${key}`, size, last_modified: DateTime.makeUnsafe(at) });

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
      DateTime.makeUnsafe("2026-12-30T15:00:00Z"),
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
