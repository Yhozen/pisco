// SPDX-License-Identifier: GPL-2.0-or-later
import { Array, DateTime, Duration, Effect, FileSystem, Path, Schema } from "effect";
import { dayOf, lastFile, placeOfKey } from "../src/names.ts";
import { RunFiles } from "./run-files.ts";
import type { RunFile } from "./run-files.ts";

export class NoSuchRun extends Schema.TaggedError<NoSuchRun>()("NoSuchRun", { run: Schema.String }) {
  override get message() {
    return `${this.run}: no such run in the bucket (pnpm debug:runs list has them)`;
  }
}

// A sample comes every 10 seconds: after two minutes without one a run is not going any more.
const silence = Duration.minutes(2);

const placed = (files: ReadonlyArray<RunFile>) =>
  files.flatMap((file) => {
    const place = placeOfKey(file.key);

    return place === null ? [] : [{ ...place, file }];
  });

type Placed = ReturnType<typeof placed>[number];

const summaryOf = (files: Array.NonEmptyReadonlyArray<Placed>, now: DateTime.Utc) => {
  const [{ run, label }] = files;
  const times = Array.map(files, ({ file }) => file.last_modified);
  const first = Array.min(times, DateTime.Order);
  const last = Array.max(times, DateTime.Order);
  const ended = files.some(({ kind, name }) => kind === "files" && name === lastFile);
  const going = Duration.isLessThan(DateTime.distance(last, now), silence);

  return {
    run,
    label,
    samples: files.filter(({ kind }) => kind === "samples").length,
    files: files.filter(({ kind }) => kind === "files").length,
    bytes: files.reduce((sum, { file }) => sum + file.size, 0),
    seconds: Math.round(Duration.toSeconds(DateTime.distance(first, last))),
    state: ended ? "ended" : going ? "going" : "cut short",
  };
};

/** The runs these files are of, the newest first. A file that is no run's is left out. */
export const runsOf = (files: ReadonlyArray<RunFile>, now: DateTime.Utc) =>
  Object.values(Array.groupBy(placed(files), ({ label, run }) => `${run} ${label}`))
    .map((of) => summaryOf(of, now))
    .sort((a, b) => b.run.localeCompare(a.run));

/** The runs that began in the last `days` days (UTC), today's among them. */
export const recentRuns = Effect.fn("recentRuns")(function* (days: number) {
  const runFiles = yield* RunFiles;
  const now = yield* DateTime.now;

  const files = yield* Effect.forEach(
    Array.makeBy(days, (back) => DateTime.formatIsoDateUtc(DateTime.subtract(now, { days: back }))),
    (day) => runFiles.list(`runs/${day.replaceAll("-", "")}/`),
    { concurrency: 4 },
  );

  return runsOf(files.flat(), now);
});

/** A run's files, into `<into>/<run>/`. A file that is there already is not fetched again. */
export const pullRun = Effect.fn("pullRun")(function* (run: string, into: string) {
  const runFiles = yield* RunFiles;
  const fs = yield* FileSystem.FileSystem;
  const path = yield* Path.Path;
  const folder = path.join(into, run);
  const files = placed(yield* runFiles.list(`runs/${dayOf(run)}/`)).filter((file) => file.run === run);

  if (files.length === 0) {
    return yield* new NoSuchRun({ run });
  }

  yield* fs.makeDirectory(path.join(folder, "samples"), { recursive: true });
  yield* fs.makeDirectory(path.join(folder, "files"), { recursive: true });

  const missing = yield* Effect.filter(files, ({ kind, name }) =>
    Effect.map(fs.exists(path.join(folder, kind, name)), (exists) => !exists),
  );

  yield* Effect.forEach(
    missing,
    ({ file, kind, name }) =>
      Effect.flatMap(runFiles.get(file.key), (body) => fs.writeFile(path.join(folder, kind, name), body)),
    { concurrency: 8, discard: true },
  );

  return { folder, files: files.length, fetched: missing.length };
});
