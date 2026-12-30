// SPDX-License-Identifier: GPL-2.0-or-later
import { NodeServices } from "@effect/platform-node";
import { assert, describe, it } from "@effect/vitest";
import { DateTime, Effect, FileSystem, Layer, Path } from "effect";
import { TestClock } from "effect/testing";
import { pullRun, recentRuns, runsOf } from "../scripts/read-runs.ts";
import { RunFile, RunFiles, RunFilesError } from "../scripts/run-files.ts";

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

// A bucket of these files, each holding its own key; `broken` cannot be fetched.
const bucketOf = (files: ReadonlyArray<RunFile>, broken?: string) =>
  Layer.succeed(
    RunFiles,
    RunFiles.of({
      list: (prefix) => Effect.succeed(files.filter(({ key }) => key.startsWith(prefix))),
      get: (key) =>
        key === broken
          ? Effect.fail(new RunFilesError({ message: "gone", cause: "a test" }))
          : Effect.succeed(new TextEncoder().encode(key)),
    }),
  );

const onDay = (day: string) => {
  const file = `runs/${day}/owner/${day}-120000-aaaa/files/start.json`;

  return new RunFile({ key: file, size: 1, last_modified: DateTime.makeUnsafe("2026-12-30T12:00:00Z") });
};

describe("the runs of the last days", () => {
  it.effect("are those of today and the days before, by UTC, over the turn of a month", () =>
    Effect.gen(function* () {
      yield* TestClock.setTime(Date.parse("2026-12-02T00:30:00Z"));
      const runs = yield* recentRuns(3);
      assert.deepStrictEqual(
        runs.map(({ run }) => run),
        ["20261202-120000-aaaa", "20261201-120000-aaaa", "20261130-120000-aaaa"],
      );
    }).pipe(
      Effect.provide(bucketOf(["20261129", "20261130", "20261201", "20261202", "20261203"].map((day) => onDay(day)))),
    ),
  );
});

describe("a pull", () => {
  const run = "20261230-141502-aaaa";
  const log = (label: string) => `runs/20261230/${label}/${run}/files/log.txt`;

  const both = [
    kept(`mine/${run}/files/log.txt`, "2026-12-30T14:15:02Z"),
    kept(`other/${run}/files/log.txt`, "2026-12-30T14:15:02Z"),
  ];

  const temporary = Effect.gen(function* () {
    const fs = yield* FileSystem.FileSystem;

    return yield* fs.makeTempDirectoryScoped({ prefix: "pisco-pull-" });
  });

  it.effect("keeps two testers' runs of one name apart", () =>
    Effect.gen(function* () {
      const fs = yield* FileSystem.FileSystem;
      const path = yield* Path.Path;
      const into = yield* temporary;
      yield* pullRun(run, into);
      assert.strictEqual(yield* fs.readFileString(path.join(into, run, "mine", "files", "log.txt")), log("mine"));
      assert.strictEqual(yield* fs.readFileString(path.join(into, run, "other", "files", "log.txt")), log("other"));
    }).pipe(Effect.scoped, Effect.provide([bucketOf(both), NodeServices.layer])),
  );

  it.effect("that was cut short is made whole by the next", () =>
    Effect.gen(function* () {
      const fs = yield* FileSystem.FileSystem;
      const path = yield* Path.Path;
      const into = yield* temporary;
      const file = path.join(into, run, "mine", "files", "log.txt");
      yield* Effect.flip(pullRun(run, into).pipe(Effect.provide(bucketOf(both, log("mine")))));
      assert.isFalse(yield* fs.exists(file));
      // What a pull leaves that is stopped as it writes.
      yield* fs.makeDirectory(path.dirname(file), { recursive: true });
      yield* fs.writeFileString(`${file}.part`, "ru");
      yield* pullRun(run, into).pipe(Effect.provide(bucketOf(both)));
      assert.strictEqual(yield* fs.readFileString(file), log("mine"));
      assert.isFalse(yield* fs.exists(`${file}.part`));
    }).pipe(Effect.scoped, Effect.provide(NodeServices.layer)),
  );
});
